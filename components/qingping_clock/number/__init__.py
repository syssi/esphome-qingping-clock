import esphome.codegen as cg
from esphome.components import number
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG, UNIT_PERCENT, UNIT_SECOND

from .. import (
    CONF_QINGPING_CLOCK_ID,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
    qingping_clock_ns,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_BRIGHTNESS_DAY = "brightness_day"
CONF_BRIGHTNESS_NIGHT = "brightness_night"
CONF_BACKLIGHT_DURATION = "backlight_duration"
CONF_ALARM_DURATION = "alarm_duration"

QingpingClockNumber = qingping_clock_ns.class_(
    "QingpingClockNumber", number.Number, cg.Component
)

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
            QingpingClockNumber,
            icon=icon,
            entity_category=ENTITY_CATEGORY_CONFIG,
            unit_of_measurement=unit,
        ).extend(cv.COMPONENT_SCHEMA)
        for key, (_, _, _, _, _, _, unit, icon) in NUMBERS.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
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
        if key in config:
            conf = config[key]
            var = await number.new_number(
                conf, min_value=min_value, max_value=max_value, step=step
            )
            await cg.register_component(var, conf)
            cg.add(var.set_parent(hub))
            cg.add(var.set_field(index, mask, mask_shift(mask), multiplier))
            if key in WIDTHS:
                cg.add(var.set_width(WIDTHS[key]))
