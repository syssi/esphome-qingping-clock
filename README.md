# esphome-qingping-clock

![GitHub actions](https://github.com/syssi/esphome-qingping-clock/actions/workflows/ci.yaml/badge.svg)
![GitHub stars](https://img.shields.io/github/stars/syssi/esphome-qingping-clock)
![GitHub forks](https://img.shields.io/github/forks/syssi/esphome-qingping-clock)
![GitHub watchers](https://img.shields.io/github/watchers/syssi/esphome-qingping-clock)
[!["Buy Me A Coffee"](https://img.shields.io/badge/buy%20me%20a%20coffee-donate-yellow.svg)](https://www.buymeacoffee.com/syssi)

ESPHome component to set the time and the timezone of a Qingping Bluetooth alarm clock via BLE

No more opening the Mi Home or Qingping+ app twice a year: the clock follows the daylight saving time of your time
source and is corrected every day.

## Supported devices

* Qingping / ClearGrass Bluetooth Alarm Clock CGD1 (`cgllc.clock.dove`), Mi Home and Qingping+ flavor, tested with firmware `1.0.1_0130` and `1.0.1_0067`

## Features

* Sets time and date from any ESPHome time source (SNTP, Home Assistant, GPS, RTC)
* Writes the UTC offset of the clock whenever it changes (daylight saving time), the clock switches immediately
* Syncs after boot, every `update_interval` and on request (button or action)
* Pairing with a button: no app and no sniffing needed
* Firmware version of the clock
* Display settings: 12/24 hour format, temperature unit (°C/°F) and language (English/Chinese)
* Brightness at day and at night, duration of the backlight, and a live brightness preview (10 % to 100 %) which
  sets the display without changing the stored settings
* Night mode: on/off, start and end of the night brightness
* Sound: volume, alarm duration, the name of the ringtone and a button which plays a test tone at the volume
* Temperature and humidity, received while the clock is connected (with every sync)
* Battery level, read from the battery service with every sync (only if configured)
* Alarms: a switch for all alarms and, per alarm slot (0-15), on/off, time, snooze and the days of the week
* Connects only while syncing, so the battery of the clock and the BLE connection slot of the ESP32 are spared
* The temperature and humidity of this component are updated with every sync only. For frequent values combine
  it with the passive [`xiaomi_cgd1`](https://esphome.io/components/sensor/xiaomi_ble/) sensor

## Requirements

* [ESPHome 2026.12.0 or higher](https://github.com/esphome/esphome/releases).
* Generic ESP32 board

## Installation

You can install this component with [ESPHome external components feature](https://esphome.io/components/external_components.html) like this:
```yaml
external_components:
  - source: github://syssi/esphome-qingping-clock@main
```

or just use the `esp32-example.yaml` as proof of concept:

```bash
# Install esphome
pip3 install esphome

# Clone this external component
git clone https://github.com/syssi/esphome-qingping-clock.git
cd esphome-qingping-clock

# Create a secrets.yaml containing some setup specific secrets
cat > secrets.yaml <<EOF
wifi_ssid: MY_WIFI_SSID
wifi_password: MY_WIFI_PASSWORD

mqtt_host: MY_MQTT_HOST
mqtt_username: MY_MQTT_USERNAME
mqtt_password: MY_MQTT_PASSWORD

# Use the MAC address and the Mi Home bindkey of your clock
clock0_mac_address: MY_CLOCK_MAC_ADDRESS
clock0_bindkey: MY_CLOCK_BINDKEY

# Optional: the token of an already paired clock (commented out in the example)
clock0_token: MY_CLOCK_TOKEN
EOF

# Validate the configuration, create a binary, upload it, and start logs
esphome run esp32-example.yaml

```

## Pairing

The clock accepts commands only from a client which knows its token. The token is stored in the clock once:

1. Press the **pair** button in Home Assistant.
2. **Press and hold the top button of the clock** until the Bluetooth icon blinks. The clock is paired within a few
   seconds, the status reports `Synced ...`.

Firmware `1.0.1_0067` only: change the language after the pairing, storing a token resets it to Chinese. The UTC offset is
reset as well, but written again by the sync. Firmware `1.0.1_0130` keeps both.

An update of the firmware with the app may replace the token of the clock: if the status reports `Token mismatch`
afterwards, pair the clock again.

The ESP32 generates a random token and keeps it in flash. If you prefer to keep the token in your YAML (to reflash
or replace the ESP32 without pairing again), generate one with `openssl rand -hex 16` and configure it as `token`
before pairing.

To [upload a ringtone](#install-a-ringtone) or to move a generated token to your YAML, set `log_token: true`: the token
is logged every 30 seconds. It is a secret, everyone who knows it and is in range can control the clock. Remove the
option and flash the ESP32 again once you have copied the token, and do not share these logs.

The pairing via Mi Home does not store a token. The Mi Home bindkey is a different key: it is used only to decrypt the
sensor advertisements.

## Configuration

The entity names leave out the device: set `friendly_name` of the node and Home Assistant shows e.g.
`Qingping Clock Night mode`.

```yaml
esphome:
  name: qingping-clock
  friendly_name: Qingping Clock

time:
  - platform: sntp
    id: sntp_time
    timezone: Europe/Berlin

esp32_ble_tracker:

ble_client:
  - mac_address: !secret clock0_mac_address
    id: client0
    auto_connect: false

qingping_clock:
  - ble_client_id: client0
    id: clock0
    time_id: sntp_time
    update_interval: 24h
    # token: "00112233445566778899aabbccddeeff"

button:
  - platform: qingping_clock
    qingping_clock_id: clock0
    sync:
      name: "sync time"
    pair:
      name: "pair"
    test_volume:
      name: "test volume"

text_sensor:
  - platform: qingping_clock
    qingping_clock_id: clock0
    status:
      name: "status"
    firmware_version:
      name: "firmware version"
    ringtone:
      name: "ringtone"

select:
  - platform: qingping_clock
    qingping_clock_id: clock0
    time_format:
      name: "time format"
    temperature_unit:
      name: "temperature unit"
    language:
      name: "language"
    volume:
      name: "volume"
    brightness_preview:
      name: "brightness preview"

number:
  - platform: qingping_clock
    qingping_clock_id: clock0
    brightness_day:
      name: "brightness day"
    brightness_night:
      name: "brightness night"
    backlight_duration:
      name: "backlight duration"
    alarm_duration:
      name: "alarm duration"

switch:
  - platform: qingping_clock
    qingping_clock_id: clock0
    night_mode:
      name: "night mode"
    alarms:
      name: "alarms"
    alarm_slots:
      - slot: 0
        enabled:
          name: "alarm 1"
        snooze:
          name: "alarm 1 snooze"
        monday:
          name: "alarm 1 monday"
        tuesday:
          name: "alarm 1 tuesday"
        wednesday:
          name: "alarm 1 wednesday"
        thursday:
          name: "alarm 1 thursday"
        friday:
          name: "alarm 1 friday"
        saturday:
          name: "alarm 1 saturday"
        sunday:
          name: "alarm 1 sunday"
      # Written when the night mode is turned on and the clock had no window in use yet
      default_start: "22:00"
      default_end: "07:00"

sensor:
  - platform: qingping_clock
    qingping_clock_id: clock0
    temperature:
      name: "temperature"
    humidity:
      name: "humidity"
    battery_level:
      name: "battery level"

datetime:
  - platform: qingping_clock
    qingping_clock_id: clock0
    night_start:
      name: "night start"
    night_end:
      name: "night end"
    alarm_slots:
      - slot: 0
        time:
          name: "alarm 1 time"
```

The clock has no night mode switch of its own: the night brightness applies from `night_start` to `night_end`.
Like the apps, the night mode switch turns the night mode off by writing a window of one minute (00:00-00:01) and
turns it on by writing the last window in use. The same start and end applies the night brightness the whole day.

The clock has 16 alarm slots. Configure the slots you want to use under `alarm_slots`, each entity is optional.
An alarm without any day rings once. Setting the time of an empty slot creates an alarm which is off; turn it on with
`enabled`. The `alarms` switch turns all alarms off without changing them.

With `snooze` turned on, the display is split while the alarm rings: the left side of the top button snoozes for 10
minutes, the right side stops the alarm. Without it both sides stop the alarm.

The clock stores a single ringtone, which the apps download and upload. The `ringtone` text sensor shows its name;
the signature of another ringtone is rejected by the clock unless its audio was uploaded. To install another ringtone
see [below](#install-a-ringtone).

The settings are read from the clock with every sync. Changing a select or a number connects to the clock and
writes the setting right away; all other settings of the clock are kept. The entity shows the new value once the
clock confirmed it.

The `brightness_preview` select sets the display brightness live (10 % to 100 %) without changing the stored
`brightness_day` / `brightness_night` settings, like the preview sliders of the apps. It connects to the clock,
sets the brightness and disconnects, so the display changes within a few seconds (not instantly). The preview is
transient: the clock reverts to the stored brightness as soon as it is applied again, e.g. when the backlight is
woken by a tap or on the clock's own day/night schedule.

The `ble_client` of the clock must be configured with `auto_connect: false` (its default is `true`): the
component connects for a sync only and disconnects afterwards, which spares the battery of the clock and the BLE
connection slot of the ESP32. The configuration is rejected otherwise.

### Configuration variables

* **id** (**Required**, ID): The id of the clock. The token generated by the pair button is stored in flash under
  this id.
* **ble_client_id** (**Required**, ID): The BLE client of the clock.
* **time_id** (*Optional*, ID): The time source. The clock displays the timezone of this time source.
* **token** (*Optional*, string): 16 bytes as 32 hex characters. Without it the pair button generates a token.
* **log_token** (*Optional*, boolean): Logs the token every 30 seconds, also a generated one. Defaults to `false`.
* **update_interval** (*Optional*, Time): How often the clock is synced. Defaults to `24h`. Changes of the UTC
  offset are applied within 10 seconds anyway.
* **timeout** (*Optional*, Time): How long the pairing waits for the top button of the clock. Defaults to `120s`.
* **max_retries** (*Optional*, int, `forever` or `infinite`): How often a failed sync (e.g. clock out of range) is
  retried, every 5 minutes. Defaults to `5`, `0` disables the retries, `forever` (or `infinite`) never gives up.
  The next sync of the `update_interval`, a button, an action or a change of an entity starts counting anew.
* **set_time** (*Optional*, boolean): Whether the time and the timezone of the clock are set with every connection.
  Defaults to `true`. With `false` the component only reads and writes the settings (brightness, night mode, ...)
  and leaves the time of the clock alone, e.g. if the clock is set by the app.

### Actions

```yaml
on_...:
  - qingping_clock.sync: clock0
  - qingping_clock.pair: clock0
```

## Install a ringtone

`tools/ringtone.py` installs a ringtone on the clock and lets it ring once to test it. It uses the Bluetooth adapter of
your computer, not the ESP32, and requires Python 3.12 or higher.

```bash
pip3 install -r tools/requirements.txt

# The token configured in your YAML. If it was generated by the pair button, set `log_token: true` to see it in the log
export QINGPING_TOKEN=00112233445566778899aabbccddeeff

# Select a ringtone of the apps from a menu or with --ringtone
python3 tools/ringtone.py install --address 58:2D:34:00:00:00
python3 tools/ringtone.py install --address 58:2D:34:00:00:00 --ringtone "Lively Piano"

# Install an audio file of your own
python3 tools/ringtone.py install --address 58:2D:34:00:00:00 --file my.mp3 --ringtone "Custom 1"

# Let the clock ring once within two minutes, the alarm is deleted afterwards
python3 tools/ringtone.py test --address 58:2D:34:00:00:00
```

The ringtones of the apps are downloaded from the server of the manufacturer. The new ringtone replaces the one stored
in the clock, which cannot be read back.

An audio file of your own is converted with `ffmpeg` (not a Python package, install it with the package manager of your
system) and cut to 12.3 seconds. The clock does not store a name but the signature
of a ringtone, so a name of your own is not possible: select with `--ringtone` as which of the known ringtones the file
is stored. This is only a label, the clock stores a single ringtone anyway.

* Ringtones of the apps: `Beep`, `Cuckoo`, `Digital Ringtone`, `Digital Ringtone 2`, `Exotic Guitar`, `Forest Piano`,
  `Lively Piano`, `Story Piano`, `Telephone Ringtone`
* Additionally for your own files: `Custom 1`, `Custom 2`

## Example response

```
[D][qingping_clock:143]: Connecting
[D][qingping_clock:279]: Acknowledgement of command 0x02: OK
[I][qingping_clock:236]: Firmware version: 1.0.1_0130
[D][qingping_clock:338]: Setting the time to 1797172807
[D][qingping_clock:279]: Acknowledgement of command 0x09: OK
[I][qingping_clock:415]: Synced 2026-12-13 15:40 (UTC+01:00)
```

## Protocol

See [docs/PROTOCOL.md](docs/PROTOCOL.md).

## Known issues

* The Qingping BT Clock Lite (CGC1) uses a similar protocol but is not supported yet.
* UTC offsets which are not a multiple of 6 minutes (e.g. Nepal, +05:45) are rounded down by the clock.

## Debugging

If this component doesn't work out of the box for your device please update your configuration to increase the log
level to see details about the BLE communication and the frames exchanged with the clock, like the
[esp32-example-debug.yaml](esp32-example-debug.yaml) does:

```yaml
logger:
  level: VERY_VERBOSE
  logs:
    esp32_ble: DEBUG
    esp32_ble_tracker: INFO
    esp32_ble_client: DEBUG
    ble_client: DEBUG
    qingping_clock: VERY_VERBOSE
    scheduler: DEBUG
    component: DEBUG
    sensor: DEBUG
    text_sensor: DEBUG
    mqtt: INFO
    mqtt.idf: INFO
    mqtt.component: INFO
    mqtt.sensor: INFO
    mqtt.switch: INFO
    api.service: INFO
    api: INFO
```

## References

* https://github.com/ov1d1u/qingping_alarm_clock
* https://github.com/MrBoombastic/clOwOck
* https://github.com/koenvervloesem/bluetooth-clocks/issues/23
