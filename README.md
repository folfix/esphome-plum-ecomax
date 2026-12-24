# ESPHome gateway for Plum ecoMAX boiler controllers

An ESP32 on the RS485 bus of a [Plum](https://plum.pl) ecoMAX controller that speaks its protocol by itself. Home Assistant gets ordinary ESPHome entities: temperatures, pumps, heating circuits as thermostats, settings, the heat source, the fuel level.

The usual way is a board that passes the raw bytes of the bus to Home Assistant, where the [Plum ecoMAX integration](https://github.com/denpamusic/homeassistant-plum-ecomax) does the talking. It works, supports many models, and this project would not exist without it. The difference here is what it means to sit on the bus:

- **It talks only when it may.** The controller gives the floor to one device after another. The board hears that at once and speaks in the quiet right after a broadcast. A program at the other end of a network connection cannot, and some of its messages collide with others. When the board was busy and has read the bus late, it stays quiet until the next time.
- **Every change is checked.** After writing a setting the board reads it back, and writes it again if the controller does not have it. Home Assistant always shows the value the controller has, not the one somebody wished for.
- **Changes on the panel show up within a second or two.** The controller counts the changes of its settings, and the board watches that counter.
- **It does not need Home Assistant.** A restart, an update or a network problem changes nothing on the bus.

## Status

Early. The protocol part is tested with frames recorded from a real ecoMAX 810P-L TOUCH, including a replay of 94 minutes with changes made on the panel and from Home Assistant. The gateway as a whole is tested between a simulated controller and a real Home Assistant. On a real controller it first listened beside another gateway, where its readings and settings matched. Since 2026-12-24 it runs one ecoMAX 810P-L TOUCH by itself, with changes allowed: the targets, the hot water mode, a circuit, summer and winter and the heat source were all changed through it, and the controller did what was asked each time. That is one boiler, and not for long yet.

| Model | Readings | Settings |
|---|---|---|
| ecoMAX 810P-L TOUCH (Lazar pellet boiler) | yes | [see below](#settings-of-the-ecomax-810p-l-touch) |
| other ecoMAX P models | probably most of them | by number, see [Another model](#another-model) |

Controllers for heat pumps and the ecoMAX 360 speak another protocol (GazModem 3) and will not work.

## Safety

This is a boiler. The gateway only changes settings that the panel offers too, and the controller keeps its own limits and protections, but a wrong setting can still leave a house cold or waste fuel. Start with `mode: read_only`, compare the readings with the panel, and only then allow changes. There is no warranty of any kind.

- **One ecoNET module at a time.** The gateway takes the place of the ecoNET module. Unplug a real one, and disable the Plum ecoMAX integration in Home Assistant if it used the same bus.
- **Check the socket with a meter before connecting anything.** The sockets for the panel and the module look alike and may carry 5 V or 12 V.

## Hardware

Any ESP32 with an RS485 transceiver, connected to the controller's D+ and D- (115200 baud, 8N1). It was developed on a Waveshare ESP32-S3-RS485-CAN, whose RS485 side is isolated: A+ to D+, B- to D-, with the 120 Ω jumper off.

## Configuration

A complete file is in [examples/ecomax-810p-l-touch.yaml](examples/ecomax-810p-l-touch.yaml). It needs ESPHome 2026.12 or newer.

ESPHome keeps a copy of the component and looks for a newer one once a day at most. For a board you rely on, name a commit instead of `main` after the `@`: the board then runs exactly that version until you choose another.

```yaml
external_components:
  - source: github://folfix/esphome-plum-ecomax@main
    components: [plum_ecomax]

uart:
  id: bus
  tx_pin: GPIO17
  rx_pin: GPIO18
  flow_control_pin: GPIO21
  baud_rate: 115200
  rx_buffer_size: 4096

plum_ecomax:
  uart_id: bus
  model: ecomax_810p_l_touch
  mode: read_only
```

| Option | Meaning |
|---|---|
| `model` | The controller model, which gives the settings their names. |
| `mode` | `listen` never sends anything, `read_only` (default) also reads the settings, `read_write` allows changes. |
| `update_interval` | How often readings such as temperatures are sent to Home Assistant, 10 s by default. States, pumps and settings are sent as soon as they change. |
| `on_change_failed` | An automation for a change the controller did not take, with the number of the `setting` and the `value`. |

### Entities

Every entity is `platform: plum_ecomax`.

| Platform | Options |
|---|---|
| `climate` | `circuit` (from 1) and `heat_mode`: what "heat" means for it, `heated_floor`, `heating` (radiators) or `pump_only`. **Choose `heated_floor` for a floor:** with `heating` the controller drops the highest temperature that protects it. The temperatures are those of the circuit's water, not of a room, so a `number`, a `select` and two sensors may suit a dashboard better. Set `visual` to the limits of the controller. |
| `water_heater` | The hot water tank: its temperature, its target, and the modes off, eco (hot water beside the heating) and performance (hot water first). Set `visual` to the limits of the controller. |
| `number` | `setting`, `min_value`, `max_value`, `step` |
| `select` | `setting`, `options` (value: label). Settings with known choices have default labels. |
| `switch` | `setting`, `on_value` (1), `off_value` (0). It shows on for every value but `off_value`, so a setting with more choices, like `hot_water_mode`, is not shown as off while it is on in another way; turning it on writes `on_value`. |
| `button` | `command`: `fuel_level_full` tells the controller that the hopper is full |
| `sensor` | `type`: `boiler_temperature`, `feeder_temperature`, `hot_water_temperature`, `outdoor_temperature`, `return_temperature`, `exhaust_temperature`, `flame_temperature`, `buffer_top_temperature`, `buffer_bottom_temperature`, `solar_top_temperature`, `solar_bottom_temperature`, `fireplace_temperature`, `hydraulic_coupler_temperature`, `exchanger_temperature`, `air_in_temperature`, `air_out_temperature`, `boiler_target`, `hot_water_target`, `fuel_level`, `fan_power`, `boiler_load`, `boiler_power`, `fuel_consumption`, `oxygen`, `circuit_temperature` and `circuit_target` (with `circuit`), `setting` (with `setting`), and for diagnostics `frame_errors`, `repeated_changes`, `failed_changes`, `unanswered_requests`, `late_turns` (turns to talk that were let go because the board had read the bus too late) |
| `binary_sensor` | `type`: `connected`, `alert`, `circuit_pump` (with `circuit`), and the outputs `fan`, `feeder`, `boiler_pump`, `hot_water_pump`, `circulation_pump`, `lighter`, `alarm_output`, `reserve_boiler_output`, `exhaust_fan`, `feeder_2`, `outer_feeder`, `solar_pump`, `fireplace_pump`, `gcz_contact`, `blow_fan_1`, `blow_fan_2` |
| `text_sensor` | `type`: `state`, `panel_change`, `controller_version`, `panel_version` |

`setting` is a name from the table below, or the number of any other setting.

The text sensor `state` names the controller's state as PyPlumIO does: `off`, `stabilization`, `kindling`, `working`, `supervision`, `paused`, `standby`, `burning_off`, `alert`, `manual`, `unsealing` or `other`. A state nobody has named yet is shown with its number, as `state 13`.

While the controller is not heard, readings and numbers are unknown, `connected` is off and the text sensor `state` says `offline`. The readings also become unknown when the controller goes on talking but has sent none for ten seconds, and `state` says `unknown`. A climate, a water heater, a select and a switch keep their last state, because ESPHome cannot show them as unknown, so put `connected` on the dashboard beside them.

Readings are rounded to the decimals of their sensor, one for temperatures, and sent only when that changes.

### Settings of the ecoMAX 810P-L TOUCH

| Name | Number | How it was identified |
|---|---|---|
| `hysteresis_h2`, `hysteresis_h1` | 9, 10 | changed on the panel: how far below its target the boiler goes down to 50% and to 30% of its power |
| `boiler_hysteresis` | 11 | changed on the panel: how far the boiler cools below its target before the burner starts again |
| `boiler_target` | 48 | changed on the panel |
| `boiler_target_min`, `boiler_target_max` | 49, 50 | by their values |
| `hot_water_target` | 51 | changed on the panel |
| `hot_water_target_min`, `hot_water_target_max` | 52, 53 | by their values |
| `hot_water_mode` | 54 | changed by writing: with `priority` the pumps of the circuits stopped, with `off` the hot water pump did |
| `hot_water_hysteresis` | 55 | by its value, and its place in the order other models have |
| `hot_water_source` | 57 | changed on the panel: with `buffer` the hot water pump stopped at once, because the buffer was hardly warmer than the tank, and with `boiler` it started again |
| `season` | 58 | changed on the panel: `summer` stopped the pumps of all circuits, `winter` started them again |
| `circuit_1_target` to `circuit_4_target` | 66-69 | the fourth changed on the panel and by writing, the others by their values |
| `circuit_1_mode` to `circuit_4_mode` | 90-93 | the fourth changed by writing, the others by their values |
| `buffer` | 139 | by its value |
| `buffer_load_start`, `buffer_load_stop` | 140, 141 | changed by writing: raising the start above the buffer's temperature started the boiler pump at once and the burner three minutes later |
| `low_fuel_alarm` | 142 | changed on the panel |
| `heat_source` | 179 | changed on the panel and by writing |
| command `fuel_level_full` | 143, value 3 | used on the panel and by writing |

Setting 143 also runs the calibration of the fuel level, so it is only available as that one command.

## Another model

The controller knows its settings only by number, and the numbers differ between models. To find out what they mean:

1. Set `model` to the nearest one and `mode: listen` or `read_only`, and add the text sensor `panel_change`.
2. Change something on the panel. The sensor shows it as `number=value`, and the log has a line such as `Setting 69 has changed from 30 to 31` for every setting that reads differently than before, whoever changed it.
3. Add the model to [models.py](components/plum_ecomax/models.py), and please open a pull request.

Until then a setting can be used by its number, for example `setting: 142`. Do not guess: write only to numbers you have seen the panel write to.

## How it works

[docs/protocol.md](docs/protocol.md) describes the bus and the messages, and [docs/development.md](docs/development.md) the code and its tests.

## Thanks

To Denis Paavilainen for [PyPlumIO](https://github.com/denpamusic/PyPlumIO) and the [Plum ecoMAX integration](https://github.com/denpamusic/homeassistant-plum-ecomax) for Home Assistant. The protocol was learned from PyPlumIO, the integration ran this boiler first, and the gateway was checked against it reading by reading. Both support many more controllers than this project does: if yours is not in the table above, start there.

## License

[MIT](LICENSE). The layout of several messages follows [PyPlumIO](https://github.com/denpamusic/PyPlumIO) by Denis Paavilainen, see [NOTICE](NOTICE). This project is not affiliated with Plum.
