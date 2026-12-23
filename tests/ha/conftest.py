"""What the tests put together: a simulated controller, the gateway as a program, a Home Assistant.

The Home Assistant is a real one, started as a process of its own with an empty configuration. The
tests talk to it the way a browser does, so nothing of its insides is touched.
"""

from __future__ import annotations

import dataclasses
import json
import os
import pathlib
import secrets
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

import pytest

REPOSITORY = pathlib.Path(__file__).resolve().parents[2]
WORK = pathlib.Path(os.environ.get("ECOMAX_TEST_DIR", REPOSITORY / "build" / "ha"))
LOGS = WORK / "logs"
BUS = "/tmp/ecomax-bus"  # what `uart: port:` in gateway.yaml names
HA_PORT = 8123
GATEWAY_PORT = 6053

CONFIGURATION = f"""
homeassistant:
  name: Test
http:
  server_host: 127.0.0.1
  server_port: {HA_PORT}
api:
config:
onboarding:
recorder:
logger:
  default: info
"""

# The gateway is built for Linux, and the controller sits behind a pseudo terminal.
if sys.platform != "linux":
    collect_ignore_glob = ["test_*.py"]


def wait_for(what: str, check, timeout: float = 30.0, step: float = 0.25):
    """Wait until `check` returns something true, and return that."""
    deadline = time.monotonic() + timeout
    seen = None
    while True:
        try:
            seen = check()
        except OSError as error:  # Home Assistant does not answer, or not as hoped
            seen = error
        else:
            if seen:
                return seen
        if time.monotonic() > deadline:
            raise AssertionError(f"{what}: not within {timeout:.0f} s, last seen {seen!r}")
        time.sleep(step)


class Gateway:
    """The gateway as a process."""

    def __init__(self) -> None:
        self.binary = self._find()
        self.process: subprocess.Popen | None = None
        self._log = (LOGS / "gateway.log").open("ab")

    @staticmethod
    def _find() -> pathlib.Path:
        data = WORK / "esphome-data"
        storage = data / "storage" / "gateway.yaml.json"
        if storage.exists():
            path = json.loads(storage.read_text(encoding="utf-8")).get("firmware_bin_path")
            if path and pathlib.Path(path).exists():
                return pathlib.Path(path)
        found = sorted(data.glob("build/**/program"))
        if not found:
            raise FileNotFoundError(f"no gateway program under {data}: run tests/ha/run.sh")
        return found[0]

    def start(self) -> None:
        self.process = subprocess.Popen(
            [str(self.binary)], stdout=self._log, stderr=subprocess.STDOUT, cwd=WORK
        )

    def kill(self) -> None:
        """End it at once, as a restart or a power cut ends a board."""
        if self.process is not None:
            self.process.kill()
            self.process.wait()

    def stop(self) -> None:
        self.kill()
        self._log.close()


class HomeAssistant:
    """A Home Assistant of its own, reached over its web interface."""

    def __init__(self, config: pathlib.Path) -> None:
        self.url = f"http://127.0.0.1:{HA_PORT}"
        self.token: str | None = None
        self.log_path = LOGS / "home-assistant.log"
        self._log = self.log_path.open("wb")
        (config / "configuration.yaml").write_text(CONFIGURATION, encoding="utf-8")
        self.process = subprocess.Popen(
            [sys.executable, "-m", "homeassistant", "--config", str(config)],
            stdout=self._log,
            stderr=subprocess.STDOUT,
        )

    def request(self, method: str, path: str, body=None, form=None, timeout: float = 30.0):
        """Send a request, and return the answer's JSON."""
        headers = {}
        data = None
        if body is not None:
            data = json.dumps(body).encode()
            headers["Content-Type"] = "application/json"
        if form is not None:
            data = urllib.parse.urlencode(form).encode()
        if self.token is not None:
            headers["Authorization"] = f"Bearer {self.token}"
        request = urllib.request.Request(self.url + path, data=data, method=method, headers=headers)
        with urllib.request.urlopen(request, timeout=timeout) as response:
            text = response.read().decode()
        return json.loads(text) if text else None

    def _answers(self):
        if self.process.poll() is not None:
            raise AssertionError(f"Home Assistant has ended:\n{self.log()[-4000:]}")
        return self.request("GET", "/api/onboarding")

    def start(self) -> None:
        """Wait for it, and become its first user."""
        wait_for("Home Assistant to answer", self._answers, timeout=600, step=1)
        client = self.url + "/"
        user = {
            "client_id": client,
            "name": "Test",
            "username": "test",
            "password": secrets.token_urlsafe(16),
            "language": "en",
        }
        code = self.request("POST", "/api/onboarding/users", user)["auth_code"]
        grant = {"client_id": client, "grant_type": "authorization_code", "code": code}
        self.token = self.request("POST", "/auth/token", form=grant)["access_token"]

    def add_gateway(self) -> None:
        """Add the gateway as an ESPHome device, the way the Add integration dialog does."""
        # The first time, Home Assistant installs what its ESPHome integration needs: slow.
        flows = "/api/config/config_entries/flow"
        flow = self.request("POST", flows, {"handler": "esphome"}, timeout=900)
        if flow.get("type") == "form" and flow.get("step_id") == "user" and not flow.get("errors"):
            where = {"host": "127.0.0.1", "port": GATEWAY_PORT}
            flow = self.request("POST", f"{flows}/{flow['flow_id']}", where, timeout=900)
        assert flow.get("type") == "create_entry", flow

    def entity(self, entity_id: str) -> dict | None:
        """Return the state of an entity with its attributes, or None when there is none."""
        try:
            return self.request("GET", f"/api/states/{entity_id}")
        except urllib.error.HTTPError as error:
            if error.code == 404:
                return None
            raise

    def entities(self) -> list[str]:
        return sorted(state["entity_id"] for state in self.request("GET", "/api/states"))

    def call(self, service: str, entity_id: str, **data) -> None:
        """Call an action on an entity, as a dashboard does."""
        domain, name = service.split(".")
        self.request("POST", f"/api/services/{domain}/{name}", {"entity_id": entity_id, **data})

    def log(self) -> str:
        self._log.flush()
        return self.log_path.read_text(encoding="utf-8", errors="replace")

    def stop(self) -> None:
        self.process.terminate()
        try:
            self.process.wait(timeout=60)
        except subprocess.TimeoutExpired:
            self.process.kill()
        self._log.close()


@dataclasses.dataclass
class House:
    """Everything a test needs."""

    assistant: HomeAssistant
    gateway: Gateway
    controller: object  # a FakeEcomax

    def expect(self, entity_id: str, state=None, timeout: float = 30.0, **attributes) -> dict:
        """Wait until an entity shows a state and attributes, and return what it shows.

        A number is compared as a number: Home Assistant writes 75 as "75.0" in some places, and
        30.1 from an ESPHome device as "30.1000003814697", the nearest the device can hold.
        """

        def same(seen, wanted) -> bool:
            if isinstance(wanted, (int, float)) and not isinstance(wanted, bool):
                try:
                    return abs(float(seen) - float(wanted)) < 0.001
                except (TypeError, ValueError):
                    return False
            return seen == wanted

        def check():
            shown = self.assistant.entity(entity_id)
            if shown is None:
                return None
            if state is not None and not same(shown["state"], state):
                return None
            for name, wanted in attributes.items():
                if not same(shown["attributes"].get(name), wanted):
                    return None
            return shown

        try:
            return wait_for(entity_id, check, timeout=timeout)
        except AssertionError:
            shown = self.assistant.entity(entity_id)
            if shown is None:
                raise AssertionError(
                    f"{entity_id} does not exist; there are {self.assistant.entities()}"
                ) from None
            raise AssertionError(
                f"{entity_id} shows {shown['state']!r} with {shown['attributes']}, "
                f"expected {state!r} with {attributes}"
            ) from None


@pytest.fixture(scope="session")
def house(tmp_path_factory) -> House:
    """Start the controller, the gateway and Home Assistant, and connect them."""
    from fake_ecomax import FakeEcomax

    LOGS.mkdir(parents=True, exist_ok=True)
    controller = FakeEcomax(BUS)
    controller.start()
    gateway = Gateway()
    gateway.start()
    assistant = HomeAssistant(tmp_path_factory.mktemp("home-assistant"))
    try:
        assistant.start()
        assistant.add_gateway()
        yield House(assistant, gateway, controller)
    finally:
        assistant.stop()
        gateway.stop()
        controller.stop()
