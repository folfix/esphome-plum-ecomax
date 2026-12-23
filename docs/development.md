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
- A state shown in Home Assistant is one that was read from the controller, never one that was only asked for.
- A change needs a setting that has been read, and a value within the controller's limits.
- Fixtures hold no network addresses, serial numbers or passwords. The end of a regulator data message repeats the module's network addresses, so it is cut off.

## Tests

```sh
sh tests/host/run.sh
```

It needs a C++17 compiler, or for example `CXX="zig c++"`. The fixtures are messages of a real controller, and the expected readings are what PyPlumIO makes of the same bytes.

To compile the example with the component of a working copy, set its `source` to the path of `components` and run `esphome compile`. The checks on GitHub do that too.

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
