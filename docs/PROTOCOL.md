# Qingping CGD1 – BLE protocol to set time and timezone

Verified on a CGD1 of the Mi Home flavor (`cgllc.clock.dove`) with an ESP32 running ESPHome 2026.11 (ESP-IDF),
December 2026.

Most of this was verified on firmware `1.0.1_0130`. A second CGD1 on the older firmware `1.0.1_0067` behaves
differently in two places, noted at the commands below: it stores a token without the pairing mode and accepts reads
and writes of the settings and alarms before the authentication. The firmware version is read with `01 0d` (see below).
After an update to `1.0.1_0130` the second clock behaves like the first one.

Markers:
- ✔ **verified:** tested on the device.
- ◐ **adopted:** taken from other projects (see [Sources](#sources)), not verified on the device.

## Overview

The CGD1 is a Bluetooth alarm clock with a temperature and humidity sensor. It has two independent Bluetooth
features:

| Purpose | Mechanism | Key |
|---|---|---|
| Broadcast measurements (temperature, humidity, battery) | MiBeacon advertisements (service data `FE95`), passive | **Bindkey** from Mi Home (ESPHome `xiaomi_cgd1`) |
| Set and configure the clock | GATT connection, Qingping protocol | **Self-chosen 16 byte token** (Qingping bond) |

The Mi Home bindkey does **not** help to set the clock. ✔

## Device identification

- ✔ MiBeacon advertisement (service data UUID `0xFE95`) with the product id `0x0576` in bytes 2-3 (little endian). ESPHome's `xiaomi_cgd1` sensor recognizes the test clock by it.
- ✔ MAC prefix of the test device: `58:2D:34` (Qingping).

## GATT layout ✔

| Service | Handles |
|---|---|
| `0x1800` Generic Access | 0x01-0x07 |
| `0x1801` Generic Attribute | 0x08-0x0B |
| `0x180A` Device Information | 0x0C-0x0E |
| `0x180F` Battery | 0x0F-0x12 |
| `00010203-0405-0607-0809-0a0b0c0d1912` (Telink OTA) | 0x13-0x16 |
| `00010203-0405-0607-0809-0a0b0c0d2b20` | 0x17-0x1A |
| `0xFE95` Xiaomi | 0x1B-0x31 |
| **`22210000-554a-4546-5542-46534450464d` Qingping** | 0x38-0x54 |

Characteristics of the Qingping service. A 16 bit UUID stands for `0000XXXX-0000-1000-8000-00805f9b34fb`.

| Characteristic | Handle | Properties | Purpose |
|---|---|---|---|
| `0x0001` | 0x3A | write | Commands: authentication, time |
| `0x0002` | 0x3D | notify | Acknowledgements of the commands written to `0x0001` |
| `0x000B` | 0x41 | write | Settings: read request and write |
| `0x000C` | 0x44 | notify | Settings, acknowledgement of a settings write |
| `0x0100` | 0x48 | notify | ✔ live sensor data |
| `0x000D` | 0x4C | read | unknown, reads `03 00 00 00` before and after the authentication |
| `0x0021` | 0x4F | write | ◐ audio, unused: the upload works via `0x000B` |
| `0x0022` | 0x52 | notify | ◐ audio, unused: see `0x0021` |

All writes are done with response (`ESP_GATT_WRITE_TYPE_RSP`). ✔ The negotiated MTU was 141.

## Acknowledgements ✔

Notification on `0x0002` (and on `0x000C` for a settings write):

```
04 ff <cmd> 00 <status>
```

Byte 3 (`00`) is a fixed separator, the status is byte 4.

| Status | Meaning | |
|---|---|---|
| `00` | OK | ✔ |
| `01` | Token mismatch (`11 02`) | ✔ |
| `02` | Unknown command (`01 7f`, on both characteristics) | ✔ `1.0.1_0067` |
| `04` | Parameter error. Could not be provoked | ◐ |
| `05` | Wrong length: token of 15 or 17 bytes (`11 01`), alarm without the entry (`02 05 00`) | ✔ `1.0.1_0067` |
| `06` | Pairing mode required (`11 01`) | ✔ |
| `07` | Not allowed in this state: audio block without a started upload (`81 08`), `01 0d` before the authentication | ✔ `1.0.1_0067` |
| `07` | Flash write error | ◐ |
| `08` | No token stored (`11 02`) | ✔ |
| `08` | Alarm slot out of range (`07 05 10 ...`) | ✔ `1.0.1_0067` |
| `09` | Busy (audio only). Not seen on `1.0.1_0067`: `08 10` was answered with `00`, also right after connecting and when repeated | ◐ |
| `ff` | `01 09` without a timestamp | ✔ `1.0.1_0067` |

## Commands

The first byte of every command and answer is the number of bytes which follow it: `11 01 <16 bytes>` (17),
`05 09 <4 bytes>` (5), `13 01 <18 bytes>` (19), `01 02` (1), `02 04 <volume>` (2).

✔ A frame whose first byte does not match its length is dropped without an acknowledgement (firmware `1.0.1_0067`,
e.g. `13 01` or `07 05 00` without the remaining bytes).

### Pairing: store the token `11 01` ✔

```
→ 0x0001:  11 01 <token, 16 bytes>
← 0x0002:  04 ff 01 00 <status>
```

- The token is chosen by the client, e.g. 16 random bytes. It is not tied to the device, its MAC address or Mi Home.
- The clock stores it in flash.
- **Accepted only in pairing mode (firmware `1.0.1_0130`):** press and hold the top button of the clock until the
  Bluetooth icon blinks. The clock accepted the token within seconds while the icon was blinking. Outside of the
  pairing mode (or after a short press) the clock answers `06`. ✔
- ✔ **The older firmware `1.0.1_0067` stores the token without the pairing mode:** `11 01` is answered `00` right
  away, no button press needed. The pairing mode and the `06` answer were added in a later firmware. A component
  which pairs should still enter the pairing mode and retry on `06`, which works on both.
- A clock which was only paired with Mi Home had no token stored (`08` on `11 02`).
- ✔ `11 02` with the same token follows immediately, on the same connection.
- ✔ `11 01` replaces an existing token (both firmware versions, `1.0.1_0130` in pairing mode only): afterwards the
  previous token is answered with `01` (firmware `1.0.1_0067`).
- ✔ **`11 01` resets some settings** (firmware `1.0.1_0067`), even if the token is the one already stored: the language
  to Chinese (byte 5: `01` → `00`) and the UTC offset to +08:00 (byte 6: `50`). Bytes 14-15 read `ff ff` afterwards,
  the other settings were kept. Write the settings again after the pairing. Firmware `1.0.1_0130` kept all settings when
  the same token was stored again.
- ✔ Entering the pairing mode closes an open connection (firmware `1.0.1_0130`): connect again and repeat `11 01`. The
  MiBeacon advertisement then starts with `30 5a` instead of `30 58` and ends with `28 01 00` instead of `08`.
- After the update from `1.0.1_0067` to `1.0.1_0130` with the app the clock answered the previous token with `01`, it had
  to be paired again.

### Authentication `11 02` ✔

```
→ 0x0001:  11 02 <token, 16 bytes>
← 0x0002:  04 ff 02 00 <status>      00: OK, 08: no token stored, 01: wrong token
```

Required on every connection before any other command. Without a valid authentication the clock acknowledges the
writes on GATT level (`ESP_GATTC_WRITE_CHAR_EVT`) but **silently drops the commands**: `01 02` is not answered and
`05 09` does not change the time. ✔ (firmware `1.0.1_0130`)

✔ The other read requests (`01 06`, `01 0d`) are not answered either and no live sensor data is pushed. Only plain GATT
reads work without the authentication: the device name, the battery level and `0x000D`.

✔ The older firmware `1.0.1_0067` is more lax: before the authentication it already reads and **writes** the settings
(`01 02`, `13 01`) and the alarms (`01 06`, `07 05`); the writes were confirmed by reading them back. The firmware
version `01 0d` is refused with `07`. This component always authenticates first, which works on both.

### Set time and date `05 09` ✔

```
→ 0x0001:  05 09 <u32 Unix timestamp, little endian>
← 0x0002:  04 ff 09 00 00
```

- The timestamp is **UTC** (epoch seconds). The clock adds the UTC offset of its settings for the display.
- The date is part of the timestamp, there is no separate command.
- Example: `1797159600` (2026-12-13 11:00:00 UTC) with a UTC offset of +60 minutes is displayed as 12:00.

### Read the settings `01 02` ✔

```
→ 0x000B:  01 02
← 0x000C:  13 02 <18 bytes>          (20 bytes in total)
```

Captured example:

```
13 02 01 58 02 01 0a 0a 1a 00 00 00 01 01 00 ff 6e 70 b6 59
```

| Byte | Example | Meaning |
|---|---|---|
| 0-1 | `13 02` | Header (read) |
| 2 | `01` | ✔ Volume (1-5) of the alarm and of the test tone |
| 3-4 | `58 02` | ✔ Alarm duration in seconds, u16 little endian (1-5999, `58 02`: 600 s). An alarm with 15 s stopped ringing after about 15 s |
| 5 | `01` | Flags. ✔ Bit 0: language of the weekday (0: Chinese, e.g. 星期日, 1: English, e.g. `SUN`). ✔ Bit 1: 12 hour format when set (18:20 is shown as `06:20`, without AM/PM). ✔ Bit 2: °F when set. ✔ Bit 4: all alarms off when set (the alarm icon disappears) |
| 6 | `0a` | ✔ **UTC offset magnitude in 6 minute steps** (`0a`: 60 min, `14`: 120 min) |
| 7 | `0a` | ✔ Backlight duration in seconds after a tap (3, 10 and 30 s verified). Other projects allow 1-30 or 0-60 |
| 8 | `1a` | Brightness of the backlight in 10 % steps. ✔ High nibble: day ÷ 10 (0: the backlight stays off). ✔ Low nibble: night ÷ 10, used within the night window (bytes 9-12) |
| 9-10 | `00 00` | ✔ Start of the night window (hour, minute), inclusive |
| 11-12 | `00 01` | ✔ End of the night window (hour, minute). ✔ A window of one minute (`00:00`-`00:01`) is how the apps turn the night mode off; the night brightness applies within the window only. ✔ The same start and end means the whole day (`00:00`-`00:00` and `06:00`-`06:00` tested at noon, firmware `1.0.1_0067`) |
| 13 | `01` | ✔ **Sign of the UTC offset** (1: plus, 0: minus) |
| 14 | `00` | ◐ Night mode flag, the sources disagree on its meaning (ov1d1u: 1 = on, clOwOck: 1 = off). `00` on the test clock with the night mode off; the firmware applies the window regardless, so this component keeps the byte unchanged |
| 15 | `ff` | reserved |
| 16-19 | `6e 70 b6 59` | ✔ Signature of the ringtone stored in the clock (`6e 70 b6 59`: Lively Piano). The clock stores a single ringtone, which the apps download and upload (see below). ✔ Writing the signature of another ringtone is acknowledged with `04 ff 01 00 00` but not taken over (tested with all 8 other ringtones of the apps) |

### Write the settings `13 01` ✔

```
→ 0x000B:  13 01 <18 bytes, same layout as above>
← 0x000C:  04 ff 01 00 00
```

1. Read the settings with `01 02`.
2. Set byte 1 to `01` and keep all other bytes.
3. Change the fields, e.g. byte 6 = `abs(offset_minutes) / 6` and byte 13 = `offset_minutes >= 0`.
4. Write the 20 bytes, wait for the acknowledgement, read the settings again to verify.

An invalid alarm duration (`ff ff`) and ringtone (`ff ff ff ff`) are ignored: the clock kept `58 02` and `6e 70 b6 59`
when the first version of this component wrote `ff` to these bytes. ✔ **The UTC offset applies immediately:** the display jumped one hour ahead when changing from +60 to
+120 minutes and back when changing to +60 again.

Offsets which are not a multiple of 6 minutes (e.g. +05:45) cannot be represented: byte 6 counts 6 minute steps.

### Upload a ringtone `08 10`, `81 08` ✔

The audio is 8 bit unsigned PCM, 8000 Hz, mono, at most 96 KiB (12.3 s). It is followed by one
`00` (end marker) and padded with `ff` to a multiple of 512 bytes, both count for the size. The clock stores a single ringtone, the upload replaces it.

```
→ 0x000B:  08 10 <size, u24 little endian> <signature, 4 bytes>
← 0x000C:  04 ff 10 00 <status>      ◐ 09: slow link, the upload is started nevertheless
→ 0x000B:  81 08 <128 bytes>         4 times
← 0x000C:  04 ff 08 00 <status>      after every 4th packet (512 bytes)
```

Afterwards the ringtone is selected by writing its signature to the settings (bytes 16-19, `13 01`). The packets
require an MTU of at least 133. There is no known command to read the audio back.
✔ The new audio is played as well if it is uploaded with the signature which is already selected.

The ringtones of the apps are listed at <https://qingplus.cleargrass.com/raw/rings>: signature, name and the links of
the audio as WAV and as PCM in the format of the clock. `tools/ringtone.py` implements the upload.

### Firmware version `01 0d` ✔

```
→ 0x0001:  01 0d
← 0x0002:  0b 0d <ASCII>
```

The first byte counts the bytes which follow it. Captured answer of the test device (firmware `1.0.1_0130`):

```
0b 0d 31 2e 30 2e 31 5f 30 31 33 30
```

Works only after the authentication.

### Preview the display brightness `02 03` ✔

```
→ 0x000B:  02 03 <level 0-10>
← 0x000C:  04 ff 03 00 00
```

Sets the display brightness live, in 10 % steps (`00`: off, `0a`: 100 %). It does **not** change the stored settings
(bytes 8 brightness, the night window): a following `01 02` returns the brightness bytes unchanged. The previewed
brightness lasts only until the stored brightness is applied again: ✔ a tap on the clock (which wakes the backlight)
brings it on at the stored brightness, not at the previewed one, and the clock's own day/night schedule overrides it
too. ✔ Levels `00` to `0a` and even `0b`-`ff` are all acknowledged with `04 ff 03 00 00`. The apps use it for the
brightness slider.

### Play the test tone `02 04` ✔

```
→ 0x000B:  02 04 <volume 1-5>
```

Plays a short scale at the volume given, to test the volume. It is not the ringtone of the alarm. Acknowledged on
`0x000C` with `04 ff 04 00 00`. There is no command to stop it. clOwOck sends `01 04` (without volume) to older
firmware, ✔ `1.0.1_0067` acknowledges both variants with `00`.

### Read the alarms `01 06` ✔

```
→ 0x000B:  01 06
← 0x000C:  11 06 <first slot> <3 entries of 5 bytes>     (6 packets: first slot 00, 03, 06, 09, 0c, 0f)
```

16 slots, the entries of the last packet beyond slot 15 are padding. An entry is
`<enabled> <hour> <minute> <days> <snooze>`:

| Byte | Meaning |
|---|---|
| 0 | ✔ 1: on, 0: off, `ff`: empty slot |
| 1-2 | ✔ Hour and minute (`ff ff`: empty slot) |
| 3 | ✔ Days: bit 0 Monday ... bit 6 Sunday (`40`: Sunday verified). ✔ 0: once, the clock turns the alarm off after it rang |
| 4 | ✔ Snooze: 1 on, 0 off (see below) |

Captured with all slots empty: `11 06 00 ff ff ...`, with alarm 0 at Sunday 20:09 and off:
`11 06 00 00 14 09 40 00 ff ff ff ff ff ff ff ff ff ff`.

✔ Snooze (firmware `1.0.1_0067`): while an alarm with snooze rings, the display is split below the time. Pressing the
left side of the top button snoozes for 10 minutes, the right side stops the alarm, also during the snooze. The snooze
can be repeated. Without snooze the display is not split and both sides stop the alarm. An alarm which rings once stays
on (byte 0) with its original time during the snooze, the clock turns it off when it is stopped.

### Set an alarm `07 05` ✔

```
→ 0x000B:  07 05 <slot> <enabled> <hour> <minute> <days> <snooze>
← 0x000C:  04 ff 05 00 00
```

✔ `07 05 00 01 14 09 40 00` (slot 0, on, 20:09, Sunday) rang on Sunday 20:09 and showed the alarm icon.
✔ Delete: `07 05 <slot> ff ff ff ff ff`. The alarm icon disappears when all alarms are turned off with bit 4 of the
flags (byte 5 of the settings) ✔.

### Live sensor data `0x0100` ✔

```
← 0x0100:  00 <temperature int16 LE> <humidity uint16 LE>     (both ÷ 100)
```

Pushed by the clock, there is no request: once the notifications of `0x0100` are enabled, the first value arrives
about one second after the authentication, then one value every second for as long as the connection is open
(61 values in a test connection of 60 seconds; the clock keeps an authenticated connection open). Captured:
`00 20 08 d4 17` = 20.80 °C, 61.00 %.

## Sequences

### Pairing (once) ✔

1. Connect, enable the notifications of `0x0002` and `0x000C`.
2. Write `11 01 <token>` while the clock is in **pairing mode** (top button held until the Bluetooth icon blinks).
   Expected: `04 ff 01 00 00`. On `06` repeat every second until the pairing mode is entered.
3. Write `11 02 <token>`. Expected: `04 ff 02 00 00`.
4. Keep the token.

### Sync ✔

1. Connect (service discovery takes 3-5 s), enable the notifications of `0x0002` and `0x000C`.
2. `11 02 <token>` → `04 ff 02 00 00`
3. `05 09 <UTC timestamp>` → `04 ff 09 00 00`
4. `01 02` → `13 02 ...`
5. Only if byte 6 or 13 differs from the current UTC offset or a setting was changed: `13 01 ...` → `04 ff 01 00 00`,
   then `01 02` again to verify. Only the changed bits are replaced, all other bytes are written back as read.
6. Disconnect.

A sync takes 8-10 s including the connection.

## Other devices

The Qingping BT Clock Lite (CGC1) uses the same service and the same `05 09` time command, but according to
`bluetooth-clocks` without authentication and with the local time instead of UTC. It is not supported by this
component (yet).

## Sources

- [ov1d1u/qingping_alarm_clock](https://github.com/ov1d1u/qingping_alarm_clock): Home Assistant integration, settings layout
- [MrBoombastic/clOwOck](https://github.com/MrBoombastic/clOwOck): Android app, status codes, pairing button
- [koenvervloesem/bluetooth-clocks#23](https://github.com/koenvervloesem/bluetooth-clocks/issues/23): token handshake
- [bluetooth-clocks, Qingping module](https://bluetooth-clocks.readthedocs.io/en/latest/_modules/bluetooth_clocks/devices/qingping.html): CGC1
