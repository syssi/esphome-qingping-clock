"""Schema tests for the qingping_clock ESPHome component."""

from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).parent.parent))

import esphome.config_validation as cv  # noqa: E402

from components import qingping_clock  # noqa: E402
import components.qingping_clock.button as qingping_clock_button  # noqa: E402
import components.qingping_clock.select as qingping_clock_select  # noqa: E402
import components.qingping_clock.text_sensor as qingping_clock_text_sensor  # noqa: E402


class TestConstants:
    def test_hub_id(self):
        assert qingping_clock.CONF_QINGPING_CLOCK_ID == "qingping_clock_id"

    def test_buttons(self):
        assert set(qingping_clock_button.BUTTONS) == {"sync", "pair"}

    def test_selects(self):
        assert set(qingping_clock_select.FLAG_SELECTS) == {
            "time_format",
            "temperature_unit",
            "language",
        }

    def test_flag_selects_have_two_options(self):
        flags = [flag for flag, _, _ in qingping_clock_select.FLAG_SELECTS.values()]
        assert len(set(flags)) == len(flags)
        for _, options, _ in qingping_clock_select.FLAG_SELECTS.values():
            assert len(options) == 2

    def test_text_sensors(self):
        assert qingping_clock_text_sensor.TEXT_SENSORS == ["status", "firmware_version"]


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
