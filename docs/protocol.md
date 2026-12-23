# The ecoMAX bus

What is described here was recorded on an ecoMAX 810P-L TOUCH, with help from [PyPlumIO](https://github.com/denpamusic/PyPlumIO). Other models differ in details.

## Frames

RS485, 115200 baud, 8N1. Numbers of more than one byte are little-endian. Bytes, addresses and frame types are written in hexadecimal here, settings and their values in decimal, unless they are in a payload.

| Bytes | Meaning |
|---|---|
| 1 | `68` |
| 2 | length of the whole frame |
| 1 | recipient, `00` for everybody |
| 1 | sender |
| 1 | kind of the sender, `30` |
| 1 | its version, `05` |
| 1 | frame type; an answer has the type of the request with the highest bit set |
| n | payload |
| 1 | checksum: all bytes before it, combined with XOR |
| 1 | `16` |

| Address | Device |
|---|---|
| `45` | controller |
| `50` | control panel |
| `51` | room panel |
| `56` | ecoNET module, and this gateway |

## Who may talk

The controller polls the other devices in turn. A round takes about 0.9 s and looks like this, with the time since its beginning:

| ms | From | To | Type | |
|---|---|---|---|---|
| 0 | controller | everybody | `08` | regulator data |
| 165 | controller | everybody | `35` | sensor data |
| 300 | controller | panel | `0A` | the panel's turn; it answers with the time or a change |
| 430 | controller | other devices | `40` | |
| 560 | controller | ecoNET | `30` | the module's turn; it answers `B0` within a few ms |
| 690 | controller | other devices | `0A` | |

A module that wants something may also say it in the quiet after a broadcast, before the next poll. In the recording, 98 of 98 requests sent there were answered. Of 8 changes sent at any time by a program on the network, one collided with the panel and was lost, and two more lost their acknowledgement.

The controller answers a request with the next frame it sends, about 125 ms after the request, and everything it had planned moves back by one place. In the recording nothing ever came between a request and its answer. An acknowledgement `F0` does not say whose change it acknowledges, so this order is the only way to tell.

The gateway therefore answers when it is polled, and sends its own requests, one at a time, only when a broadcast is the last thing it has heard and it has heard it in time. When the controller says something else instead of the answer, the request counts as lost.

## Messages

### Regulator data, `08`

Starts with two bytes, the version of its layout (`00 01`), and a table of counters: their number, then for each one a frame type (1 byte) and its counter (2 bytes). When the counter of type `61` changes, so has a setting. It goes up by one for every accepted change, no matter who made it, and is announced 0.6 to 2 s later. That is also what the panel watches.

The sensor data message has a table like it, but on this model without type `61`. Its entry `56` is a checksum of the settings rather than a counter: it takes its old value when a setting does. The gateway looks for the counter in both messages.

### Sensor data, `35`

The table of counters, the state, the outputs as bits, the temperatures, targets, alerts, the fuel level, the fan, the burner, the versions of the modules, and the temperature, target and pump of each circuit. The exact layout is in [messages.cpp](../components/plum_ecomax/messages.cpp).

This model sends it to everybody. Others are said to send it to the module alone, once the module has said that it is there (type `19`), so the gateway takes it either way, and says so again when the readings stay away for ten seconds.

### Settings, `61` and `E1`

The request holds how many settings to read and the first one; `FF 00` reads all. The answer, to everybody, repeats both numbers, with the real count, and then has three bytes for each setting: value, minimum and maximum. This model has 180 settings, from 0 to 179.

### Changing a setting, `70` and `F0`

The payload is `01`, the number of the setting and the value. The answer `F0` is empty. The panel changes everything this way. A value outside the limits can be a command: `01 8F 03` sets the fuel level to 100%, and setting 143 reads `02` before and after.

### Poll of the module, `30` and `B0`

The answer tells the controller the module's network addresses and signal, which the panel shows. The gateway leaves out the network's name and encryption.

### Never sent

Type `3A` asks for the service password, and the controller answers it to everybody. The gateway neither asks for it nor shows it.
