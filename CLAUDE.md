# esphome-plum-ecomax

An ESPHome external component that takes the place of the ecoNET module on the bus of a Plum ecoMAX controller. Read [docs/protocol.md](docs/protocol.md) and [docs/development.md](docs/development.md) before changing the design.

- English only in the repository. Public repository: no network addresses, device identifiers, serial numbers or passwords, in fixtures either.
- `protocol`, `messages` and `controller` stay free of ESPHome. Behaviour is decided and tested there.
- Never write to a setting whose meaning was not seen on a panel, and never send values to setting 143 other than 3.
- Never ask the controller for its service password (type `3A`), and never log an answer to it.
- Tests: `sh tests/host/run.sh` for the core, and `sh tests/ha/run.sh` (Linux) for the gateway between a simulated controller and a real Home Assistant. Formatting: `clang-format` 20 and `ruff format`.
- No version goes on a board in front of a real Home Assistant before both pass, here or in the checks on GitHub. A board names the commit it runs after `@` in its `source`, and never just `main`.
