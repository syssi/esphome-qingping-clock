"""Schema tests for the qingping_clock ESPHome component."""

from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).parent.parent))

import esphome.config_validation as cv  # noqa: E402
from esphome.core import ID  # noqa: E402
import esphome.final_validate as fv  # noqa: E402

from components import qingping_clock  # noqa: E402
import components.qingping_clock.button as qingping_clock_button  # noqa: E402
import components.qingping_clock.datetime as qingping_clock_datetime  # noqa: E402
import components.qingping_clock.number as qingping_clock_number  # noqa: E402
import components.qingping_clock.select as qingping_clock_select  # noqa: E402
import components.qingping_clock.sensor as qingping_clock_sensor  # noqa: E402
import components.qingping_clock.switch as qingping_clock_switch  # noqa: E402
import components.qingping_clock.text_sensor as qingping_clock_text_sensor  # noqa: E402


class TestConstants:
    def test_hub_id(self):
        assert qingping_clock.CONF_QINGPING_CLOCK_ID == "qingping_clock_id"

    def test_buttons(self):
        assert set(qingping_clock_button.BUTTONS) == {
            "sync",
            "pair",
            "test_volume",
        }

    def test_selects(self):
        assert set(qingping_clock_select.FLAG_SELECTS) == {
            "time_format",
            "temperature_unit",
            "language",
        }

    def test_byte_selects(self):
        assert set(qingping_clock_select.BYTE_SELECTS) == {"volume"}
        for (
            index,
            first_value,
            options,
            _,
        ) in qingping_clock_select.BYTE_SELECTS.values():
            assert 2 <= index < 20
            assert first_value + len(options) <= 256

    def test_brightness_preview_options(self):
        options = qingping_clock_select.BRIGHTNESS_PREVIEW_OPTIONS
        # 10 entries, 10 % to 100 %; option i sends 02 03 <i + 1>, so 100 % maps to level 10 (the firmware maximum)
        assert options == [
            "10%",
            "20%",
            "30%",
            "40%",
            "50%",
            "60%",
            "70%",
            "80%",
            "90%",
            "100%",
        ]
        assert len(options) == 10
        assert qingping_clock_select.CONF_BRIGHTNESS_PREVIEW == "brightness_preview"

    def test_flag_selects_have_two_options(self):
        flags = [flag for flag, _, _ in qingping_clock_select.FLAG_SELECTS.values()]
        assert len(set(flags)) == len(flags)
        for _, options, _ in qingping_clock_select.FLAG_SELECTS.values():
            assert len(options) == 2

    def test_numbers(self):
        assert set(qingping_clock_number.NUMBERS) == {
            "brightness_day",
            "brightness_night",
            "backlight_duration",
            "alarm_duration",
        }

    def test_number_ranges_fit_into_their_bit_field(self):
        for key, number in qingping_clock_number.NUMBERS.items():
            index, mask, multiplier, min_value, max_value, step, _, _ = number
            width = qingping_clock_number.WIDTHS.get(key, 1)
            assert index >= 2
            assert index + width <= 20
            if width == 1:
                field_max = mask >> qingping_clock_number.mask_shift(mask)
            else:
                field_max = (1 << (8 * width)) - 1
            assert 0 <= min_value <= max_value
            assert max_value // multiplier <= field_max
            assert step % multiplier == 0

    def test_mask_shift(self):
        assert qingping_clock_number.mask_shift(0xF0) == 4
        assert qingping_clock_number.mask_shift(0x0F) == 0
        assert qingping_clock_number.mask_shift(0xFF) == 0

    def test_switches(self):
        assert qingping_clock_switch.SWITCHES == ["night_mode", "alarms"]

    def test_alarm_switches(self):
        switches = qingping_clock_switch.ALARM_SWITCHES
        assert switches["enabled"][:3] == (0, 0xFF, 1)
        assert switches["snooze"][:3] == (4, 0xFF, 1)
        assert switches["monday"][:3] == (3, 0x01, 0x01)
        assert switches["sunday"][:3] == (3, 0x40, 0x40)
        assert len(switches) == 9

    def test_times(self):
        assert {
            key: index for key, (index, _) in qingping_clock_datetime.TIMES.items()
        } == {
            "night_start": 9,
            "night_end": 11,
        }

    def test_sensors(self):
        assert qingping_clock_sensor.SENSORS == [
            "temperature",
            "humidity",
            "battery_level",
        ]

    def test_text_sensors(self):
        assert qingping_clock_text_sensor.TEXT_SENSORS == [
            "status",
            "firmware_version",
            "ringtone",
        ]


class TestTokenValidation:
    def test_accepts_hex(self):
        assert (
            qingping_clock.validate_token("00112233445566778899AABBCCDDEEFF")
            == "00112233445566778899aabbccddeeff"
        )

    def test_accepts_separators(self):
        assert (
            qingping_clock.validate_token(
                "00:11:22:33:44:55:66:77:88:99:aa:bb:cc:dd:ee:ff"
            )
            == "00112233445566778899aabbccddeeff"
        )

    def test_rejects_wrong_length(self):
        with pytest.raises(cv.Invalid, match="16 bytes"):
            qingping_clock.validate_token("0011223344")

    def test_rejects_non_hex(self):
        with pytest.raises(cv.Invalid, match="hexadecimal"):
            qingping_clock.validate_token("zz112233445566778899aabbccddeeff")

    def test_rejects_all_zeros(self):
        with pytest.raises(cv.Invalid, match="zeros"):
            qingping_clock.validate_token("0" * 32)


class TestNightModeWindow:
    @staticmethod
    def window(start, end):
        return {
            "default_start": cv.time_of_day(start),
            "default_end": cv.time_of_day(end),
        }

    def test_accepts_a_window(self):
        qingping_clock_switch.validate_window(self.window("22:00", "07:00"))
        qingping_clock_switch.validate_window(self.window("07:00", "07:00"))

    def test_rejects_a_window_of_one_minute(self):
        with pytest.raises(cv.Invalid, match="one minute"):
            qingping_clock_switch.validate_window(self.window("23:59", "00:00"))


class TestAlarmSlots:
    schema = qingping_clock.alarm_slots_schema({})

    def test_accepts_slots(self):
        assert self.schema([{"slot": 0}, {"slot": 15}]) == [{"slot": 0}, {"slot": 15}]

    def test_rejects_a_slot_out_of_range(self):
        with pytest.raises(cv.Invalid):
            self.schema([{"slot": 16}])

    def test_rejects_a_slot_twice(self):
        with pytest.raises(cv.Invalid, match="once"):
            self.schema([{"slot": 1}, {"slot": 1}])


class TestAutoConnect:
    @staticmethod
    def validate(monkeypatch, client):
        client_id = ID("client0", is_declaration=False)
        declared = {"id": ID("client0", is_declaration=True), **client}

        def get_declaring_config(id_):
            assert id_ == client_id
            return declared

        monkeypatch.setattr(fv, "get_declaring_config", get_declaring_config)
        return qingping_clock.validate_auto_connect({"ble_client_id": client_id})

    def test_accepts_auto_connect_false(self, monkeypatch):
        self.validate(monkeypatch, {"auto_connect": False})

    def test_rejects_auto_connect_true(self, monkeypatch):
        with pytest.raises(cv.Invalid, match="auto_connect: false"):
            self.validate(monkeypatch, {"auto_connect": True})

    def test_rejects_the_default_of_auto_connect(self, monkeypatch):
        with pytest.raises(cv.Invalid, match="auto_connect: false"):
            self.validate(monkeypatch, {})


class TestMaxRetries:
    def test_accepts_a_number(self):
        assert qingping_clock.validate_max_retries(5) == 5
        assert qingping_clock.validate_max_retries(0) == 0

    def test_accepts_forever(self):
        assert qingping_clock.validate_max_retries("forever") == -1
        assert qingping_clock.validate_max_retries("infinite") == -1
        assert qingping_clock.validate_max_retries("Forever") == -1

    def test_rejects_invalid_values(self):
        for value in (-1, 1001, "never", "unlimited", "five"):
            with pytest.raises(cv.Invalid, match="forever"):
                qingping_clock.validate_max_retries(value)
