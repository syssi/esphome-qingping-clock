from esphome.automation import parent_ref
import esphome.codegen as cg
from esphome.components import number
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG, UNIT_PERCENT, UNIT_SECOND

from .. import (
    CONF_QINGPING_CLOCK_ID,
    CONFIG,
    CONFIG_PUBLISHER,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_BRIGHTNESS_DAY = "brightness_day"
CONF_BRIGHTNESS_NIGHT = "brightness_night"
CONF_BACKLIGHT_DURATION = "backlight_duration"
CONF_ALARM_DURATION = "alarm_duration"

# Field of the settings: byte, mask (fields of one byte), multiplier, min, max, step, unit, icon
NUMBERS = {
    CONF_BRIGHTNESS_DAY: (8, 0xF0, 10, 0, 100, 10, UNIT_PERCENT, "mdi:brightness-7"),
    CONF_BRIGHTNESS_NIGHT: (8, 0x0F, 10, 0, 100, 10, UNIT_PERCENT, "mdi:brightness-4"),
    CONF_BACKLIGHT_DURATION: (7, 0xFF, 1, 1, 60, 1, UNIT_SECOND, "mdi:timer-outline"),
    CONF_ALARM_DURATION: (3, 0xFF, 1, 1, 5999, 1, UNIT_SECOND, "mdi:alarm"),
}

# Fields of several bytes, little endian
WIDTHS = {
    CONF_ALARM_DURATION: 2,
}


def mask_shift(mask):
    return (mask & -mask).bit_length() - 1


CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(key): number.number_schema(
            number.ApplyNumber,
            icon=icon,
            entity_category=ENTITY_CATEGORY_CONFIG,
            unit_of_measurement=unit,
        )
        for key, (_, _, _, _, _, _, unit, icon) in NUMBERS.items()
    }
)


def field_value(index, mask, multiplier, width):
    """The C++ expression of the value of a field in the settings frame"""
    if width == 2:
        field = f"({CONFIG}[{index}] | ({CONFIG}[{index + 1}] << 8))"
    else:
        field = f"(({CONFIG}[{index}] & {mask:#04x}) >> {mask_shift(mask)})"
    return cg.RawExpression(f"static_cast<float>({field} * {multiplier})")


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    numbers = number.sub_numbers(config, parent=hub)
    for key, (
        index,
        mask,
        multiplier,
        min_value,
        max_value,
        step,
        _,
        _,
    ) in NUMBERS.items():
        width = WIDTHS.get(key, 1)
        # The state is published once the clock confirmed a change, by the settings read afterwards
        var = await numbers(
            key,
            None,
            min_value=min_value,
            max_value=max_value,
            step=step,
            apply=f"set_config_number({index}, {mask:#04x}, {width}, {multiplier}, value)",
        )
        if var is not None:
            CONFIG_PUBLISHER.add(
                hub,
                parent_ref(var).publish_state(
                    field_value(index, mask, multiplier, width)
                ),
            )
