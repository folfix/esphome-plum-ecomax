# Development

## Layers

| Files | What they know |
|---|---|
| `protocol.*` | frames in a stream of bytes |
| `messages.*` | what is in the payloads |
| `controller.*` | the conversation: when to talk, which settings are out of date, whether a change has arrived |
| `plum_ecomax.*` | ESPHome: the UART, the loop, the network |
| `entities.*` | ESPHome: one class for each kind of entity |
| `models.py` | the names and numbers of the settings of each model |
| other `*.py` | the configuration |

The first three do not include anything from ESPHome, so they are tested on a PC. Decisions belong there. The other layers only pass things on.

Rules worth keeping:

- Everything that is sent goes through `Controller`, which sends only when the floor is free, one request at a time, and nothing at all in the mode `listen`.
- `receive()` is told how old the bytes may be. After bytes that may be older than 40 ms nothing is sent, not even the answer to a poll, because nobody knows who talks now.
- An answer is the next frame of the controller, or it is none. Never match an acknowledgement by time alone: the panel's changes are acknowledged with the same frame.
- A state shown in Home Assistant is one that was read from the controller, never one that was only asked for.
- A change needs a setting that has been read, and a value within the controller's limits.
- Fixtures hold no network addresses, serial numbers or passwords. The end of a regulator data message repeats the module's network addresses, so it is cut off.

## Tests

```sh
sh tests/host/run.sh
```

It needs a C++17 compiler, or for example `CXX="zig c++"`. The fixtures are messages of a real controller, and the expected readings are what PyPlumIO makes of the same bytes.

To compile the example with the component of a working copy, set its `source` to the path of `components` and run `esphome compile`. The checks on GitHub do that too.

### With Home Assistant

```sh
sh tests/ha/run.sh
```

This builds the gateway as a program for Linux, from [tests/ha/gateway.yaml](../tests/ha/gateway.yaml), and puts it between two things:

- [fake_ecomax.py](../tests/ha/fake_ecomax.py), a controller and its panel on a pseudo terminal. It keeps the timetable of the real bus, answers like the real controller, and counts every frame of the gateway that comes while the floor is somebody else's.
- a real Home Assistant, started with an empty configuration. The tests add the gateway to it as the Add integration dialog does, and then read states and call actions over its web interface.

So they see what a user sees: which entities appear, with which units and classes, what they show, whether a change made in Home Assistant arrives at the controller, and whether Home Assistant goes on answering when the controller falls silent or the gateway dies in the middle of a frame. No new version should go on a board that sits in front of a real Home Assistant before these pass.

It needs Linux, also inside WSL, with Python 3.13 or newer for ESPHome and 3.14 for Home Assistant; `ESPHOME_PYTHON` and `HA_PYTHON` may name them. The first run takes several minutes, because Home Assistant installs what its ESPHome integration needs. The versions are in `tests/ha/requirements-*.txt`: keep the one of Home Assistant at what the real one runs. The logs of both programs are in `build/ha/logs`, and the checks on GitHub keep them with each run.

Formatting: `clang-format` 20 for C++ and `ruff format` for Python.

## Beside another gateway

`PlumEcomax::feed()` takes bytes that something else has read. Without a `uart_id`, and in the mode `listen`, the component can therefore run on a board that still works as a raw bridge, and its readings can be compared before switching over:

```yaml
uart:
  id: bus
  # ...
  debug:
    direction: RX
    after: {bytes: 256, timeout: 5ms}
    sequence:
      - lambda: id(boiler).feed(bytes);

plum_ecomax:
  id: boiler
  model: ecomax_810p_l_touch
  mode: listen
```
