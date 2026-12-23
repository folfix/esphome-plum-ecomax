"""A controller at the other end of the wire, for tests of the gateway as a whole.

It keeps the timetable of a real ecoMAX 810P-L TOUCH, only faster: one frame in every slot, a
broadcast or the poll of one device, and the answer to a request in the place of the next frame.
It plays the control panel as well, and it keeps score: a frame of the gateway that arrives while
the floor belongs to somebody else is a violation.
"""

from __future__ import annotations

import math
import os
import pathlib
import pty
import re
import select
import struct
import threading
import time
import tty

ALL = 0x00
CONTROLLER = 0x45
PANEL = 0x50
ROOM_PANEL = 0x51
ECONET = 0x56

REGULATOR_DATA = 0x08
PANEL_POLL = 0x0A
START_MASTER = 0x19
CHECK_DEVICE = 0x30
SENSOR_DATA = 0x35
PROGRAM_VERSION = 0x40
GET_SETTINGS = 0x61
SET_SETTING = 0x70
PANEL_TIME = 0x89
ANSWER = 0x80

FUEL_SETTING = 143
FUEL_FULL = 3

# Whose turn a slot is.
BROADCAST = "nobody's, after a broadcast"
MODULE = "the module's"
OTHERS = "somebody else's"

FIXTURES = pathlib.Path(__file__).resolve().parents[1] / "host" / "fixtures.h"


def fixture(name: str) -> bytes:
    """Return a payload recorded on a real bus, from the fixtures of the core's tests."""
    text = FIXTURES.read_text(encoding="utf-8")
    found = re.search(rf"\*{name} =((?:\s*\"[0-9A-F]+\")+);", text)
    if found is None:
        raise KeyError(name)
    return bytes.fromhex("".join(re.findall(r'"([0-9A-F]+)"', found[1])))


def encode(recipient: int, sender: int, frame_type: int, payload: bytes = b"") -> bytes:
    """Return the bytes of a frame."""
    size = len(payload) + 10
    frame = bytes([0x68, size & 0xFF, size >> 8, recipient, sender, 0x30, 0x05, frame_type])
    frame += bytes(payload)
    checksum = 0
    for byte in frame:
        checksum ^= byte
    return frame + bytes([checksum, 0x16])


class Parser:
    """Finds frames in a stream of bytes."""

    def __init__(self) -> None:
        self.buffer = bytearray()

    def feed(self, data: bytes) -> list[tuple[int, int, int, bytes]]:
        """Take bytes, and return the frames now complete as (recipient, sender, type, payload)."""
        self.buffer += data
        frames = []
        while True:
            start = self.buffer.find(0x68)
            if start < 0:
                self.buffer.clear()
                break
            del self.buffer[:start]
            if len(self.buffer) < 3:
                break
            size = self.buffer[1] | self.buffer[2] << 8
            if size < 10 or size > 1024:
                del self.buffer[:1]
                continue
            if len(self.buffer) < size:
                break
            frame = bytes(self.buffer[:size])
            checksum = 0
            for byte in frame[:-2]:
                checksum ^= byte
            if frame[-1] != 0x16 or checksum != frame[-2]:
                del self.buffer[:1]
                continue
            frames.append((frame[3], frame[4], frame[7], frame[8:-2]))
            del self.buffer[:size]
        return frames


class FakeEcomax(threading.Thread):
    """A controller and its panel on a pseudo terminal, which the gateway opens as its UART.

    Attributes:
        settings: The table of settings, each one as [value, minimum, maximum].
        counter: The counter of the settings, as the regulator data announces it.
        state: The number of the controller's state.
        outputs: The outputs as bits.
        temperatures: The temperatures by their number in the sensor data.
        fuel_level: The fuel level in percent.
        circuits: For each circuit its temperature, its target and whether its pump runs.
        silent: Set it to say nothing at all, like a controller without power.
        readings: Clear it to stop the sensor data, while everything else goes on.
        lose: How many of the gateway's next requests get lost on the way.
        requests: Every frame of the gateway, as (turn, type, payload).
        writes: Every change the gateway has asked for, as (setting, value).
        violations: What the gateway said while it was not its turn.
        introductions: How often the gateway has said that it is there.
        polls_answered: How often the gateway has answered its poll.
    """

    def __init__(self, link: str, slot: float = 0.1) -> None:
        super().__init__(daemon=True)
        self.slot = slot
        self.lock = threading.Lock()
        table = fixture("SETTINGS")
        self.settings = [list(table[2 + 3 * i : 5 + 3 * i]) for i in range(table[0])]
        self.counter = 42
        self.state = 3
        self.outputs = 0x87  # the fan, the feeder, the boiler pump and the reserve boiler
        self.temperatures = {0: 65.53, 1: 22.34, 2: 55.01, 5: 142.02, 7: 36.33, 8: 29.76}
        self.boiler_target = 75
        self.hot_water_target = 56
        self.fuel_level = 100
        self.fan_power = 90.0
        self.boiler_load = 100
        self.circuits = [[28.97, 28, True], [30.11, 30, True], [30.02, 33, True], [29.38, 30, True]]
        self.silent = False
        self.readings = True
        self.lose = 0
        self.requests: list[tuple[str, int, bytes]] = []
        self.writes: list[tuple[int, int]] = []
        self.violations: list[str] = []
        self.introductions = 0
        self.polls_answered = 0
        self._panel: list[tuple[int, int]] = []
        self._panel_reads = False
        self._answer: bytes | None = None
        self._rounds = 0
        self._parser = Parser()
        self._halt = threading.Event()
        self._master, self._slave = pty.openpty()
        tty.setraw(self._slave)
        os.set_blocking(self._master, False)
        self._link = pathlib.Path(link)
        self._link.unlink(missing_ok=True)
        self._link.symlink_to(os.ttyname(self._slave))

    def value(self, setting: int) -> int:
        """Return the value of a setting."""
        with self.lock:
            return self.settings[setting][0]

    def panel_change(self, setting: int, value: int) -> None:
        """Let somebody change a setting on the panel, at the panel's next turn."""
        with self.lock:
            self._panel.append((setting, value))

    def stop(self) -> None:
        """End the thread and close the wire."""
        self._halt.set()
        self.join(timeout=5)
        self._link.unlink(missing_ok=True)
        os.close(self._master)
        os.close(self._slave)

    def run(self) -> None:
        """Keep the timetable until stopped."""
        steps = (
            self._regulator_data,
            self._sensor_data,
            self._poll_panel,
            self._poll_room_panel,
            self._poll_module,
            self._poll_others,
        )
        while not self._halt.is_set():
            self._rounds += 1
            for step in steps:
                if self._halt.is_set():
                    return
                if self.silent:
                    self._listen(OTHERS, count=False)
                    continue
                if self._answer is not None:
                    # An answer comes first, and what was planned moves back by one slot.
                    answer, self._answer = self._answer, None
                    self._say(answer)
                    self._listen(OTHERS)
                step()

    def _say(self, frame: bytes) -> None:
        try:
            os.write(self._master, frame)
        except BlockingIOError:
            pass  # nobody reads the wire, like a board without power

    def _listen(self, turn: str, count: bool = True) -> None:
        deadline = time.monotonic() + self.slot
        while (left := deadline - time.monotonic()) > 0:
            ready, _, _ = select.select([self._master], [], [], left)
            if not ready:
                break
            try:
                data = os.read(self._master, 4096)
            except OSError:
                break
            for _, sender, frame_type, payload in self._parser.feed(data):
                if sender == ECONET and count:
                    self._heard(turn, frame_type, payload)

    def _heard(self, turn: str, frame_type: int, payload: bytes) -> None:
        with self.lock:
            self.requests.append((turn, frame_type, bytes(payload)))
            poll_answer = frame_type in (CHECK_DEVICE | ANSWER, PROGRAM_VERSION | ANSWER)
            if turn != (MODULE if poll_answer else BROADCAST):
                # On a real bus this would have collided with whoever had the floor.
                self.violations.append(f"type {frame_type:02X} while the floor was {turn}")
                return
            if poll_answer:
                self.polls_answered += 1
            elif frame_type == START_MASTER:
                self.introductions += 1
            elif self.lose > 0:
                self.lose -= 1
            elif frame_type == GET_SETTINGS and len(payload) >= 2:
                self._answer = self._settings(payload[0], payload[1])
            elif frame_type == SET_SETTING and len(payload) >= 3:
                self._change(payload[1], payload[2])
                self.writes.append((payload[1], payload[2]))
                self._answer = encode(ALL, CONTROLLER, SET_SETTING | ANSWER)

    def _change(self, setting: int, value: int) -> None:
        if setting == FUEL_SETTING and value == FUEL_FULL:
            self.fuel_level = 100
        elif setting < len(self.settings) and self._allows(setting, value):
            self.settings[setting][0] = value
            self.counter = (self.counter + 1) & 0xFFFF

    def _allows(self, setting: int, value: int) -> bool:
        return self.settings[setting][1] <= value <= self.settings[setting][2]

    def _settings(self, count: int, first: int) -> bytes:
        rows = self.settings[first:] if count == 0xFF else self.settings[first : first + count]
        payload = bytes([len(rows), first]) + bytes(byte for row in rows for byte in row)
        return encode(ALL, CONTROLLER, GET_SETTINGS | ANSWER, payload)

    def _regulator_data(self) -> None:
        with self.lock:
            counters = [
                (0x55, 0x7C95),
                (0x54, 0xA78B),
                (GET_SETTINGS, self.counter),
                (0x3D, 0x91DA),
            ]
        payload = bytes([0x62, 0x64, 0x00, 0x01, len(counters)])
        for frame_type, counter in counters:
            payload += bytes([frame_type]) + struct.pack("<H", counter)
        self._say(encode(ALL, CONTROLLER, REGULATOR_DATA, payload + bytes(8)))
        self._listen(BROADCAST)

    def _sensor_data(self) -> None:
        if not self.readings:
            self._listen(OTHERS)
            return
        with self.lock:
            payload = self._sensor_payload()
        self._say(encode(ALL, CONTROLLER, SENSOR_DATA, payload))
        self._listen(BROADCAST)

    def _sensor_payload(self) -> bytes:
        out = bytearray()
        # On this model the counters of the sensor data have none for the settings.
        counters = [(0x55, 0x7C95), (0x54, 0xA78B), (0x56, 0xE9AC), (0x3D, 0x91DA)]
        out.append(len(counters))
        for frame_type, counter in counters:
            out += bytes([frame_type]) + struct.pack("<H", counter)
        out.append(self.state)
        out += struct.pack("<II", self.outputs, 0x04FF)
        out.append(len(self.temperatures) + 1)
        for index, temperature in self.temperatures.items():
            out += bytes([index]) + struct.pack("<f", temperature)
        out += bytes([3]) + struct.pack("<f", math.nan)  # no outdoor sensor
        out += bytes([self.boiler_target, 0, self.hot_water_target, 0])
        out.append(0)  # no alerts
        out.append(self.fuel_level)
        out.append(3)
        out += struct.pack("<f", self.fan_power)
        out.append(self.boiler_load)
        out += struct.pack("<ff", math.nan, math.nan)  # no boiler power, no fuel consumption
        out.append(1)
        out += bytes([10, 40, 186, ord("R"), 5])  # module A
        out += bytes([1, 30, 7, 1, 30, 7])  # modules B and C
        out += bytes([0xFF, 0xFF])  # no lambda module, no room panel
        out += bytes([10, 14, 51])  # the panel
        out += bytes([0xFF, 0xFF])  # no lambda sensor, no room thermostats
        out.append(len(self.circuits))
        for temperature, target, pump in self.circuits:
            out += struct.pack("<f", temperature) + bytes([target, 2, int(pump), 0x36])
        return bytes(out)

    def _poll_panel(self) -> None:
        self._say(encode(PANEL, CONTROLLER, PANEL_POLL))
        with self.lock:
            change = self._panel.pop(0) if self._panel else None
            reads, self._panel_reads = self._panel_reads and change is None, change is not None
            if change is not None:
                # The panel answers its poll with a change, and reads all settings at its next turn.
                self._change(*change)
                self._say(encode(CONTROLLER, PANEL, SET_SETTING, bytes([1, *change])))
                self._answer = encode(ALL, CONTROLLER, SET_SETTING | ANSWER)
            elif reads:
                self._say(encode(CONTROLLER, PANEL, GET_SETTINGS, bytes([0xFF, 0])))
                self._answer = self._settings(0xFF, 0)
            else:
                self._say(encode(ALL, PANEL, PANEL_TIME, bytes(26)))
        self._listen(OTHERS)

    def _poll_room_panel(self) -> None:
        self._say(encode(ROOM_PANEL, CONTROLLER, PROGRAM_VERSION))
        self._listen(OTHERS)

    def _poll_module(self) -> None:
        # Now and then the controller asks for the module's version instead.
        poll = PROGRAM_VERSION if self._rounds % 10 == 0 else CHECK_DEVICE
        self._say(encode(ECONET, CONTROLLER, poll))
        self._listen(MODULE)

    def _poll_others(self) -> None:
        self._say(encode(0x55, CONTROLLER, PANEL_POLL))
        self._listen(OTHERS)
