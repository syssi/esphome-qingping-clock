import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv
from esphome.const import CONF_VOLUME, ENTITY_CATEGORY_CONFIG

from .. import (
    CONF_QINGPING_CLOCK_ID,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
    qingping_clock_ns,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_TIME_FORMAT = "time_format"
CONF_TEMPERATURE_UNIT = "temperature_unit"
CONF_LANGUAGE = "language"

QingpingClockFlagSelect = qingping_clock_ns.class_(
    "QingpingClockFlagSelect", select.Select, cg.Component
)
QingpingClockValueSelect = qingping_clock_ns.class_(
    "QingpingClockValueSelect", select.Select, cg.Component
)

# Bit of the flags byte (byte 5 of the settings), options for the bit cleared and set
FLAG_SELECTS = {
    CONF_TIME_FORMAT: (0x02, ["24h", "12h"], "mdi:hours-24"),
    CONF_TEMPERATURE_UNIT: (0x04, ["°C", "°F"], "mdi:thermometer"),
    CONF_LANGUAGE: (0x01, ["Chinese", "English"], "mdi:translate"),
}

# Field of the settings: byte, width, (option, value) pairs, icon
VALUE_SELECTS = {
    CONF_VOLUME: (
        2,
        1,
        [(str(volume), volume) for volume in range(1, 6)],
        "mdi:volume-high",
    ),
}

CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {
        **{
            cv.Optional(key): select.select_schema(
                QingpingClockFlagSelect,
                icon=icon,
                entity_category=ENTITY_CATEGORY_CONFIG,
            ).extend(cv.COMPONENT_SCHEMA)
            for key, (_, _, icon) in FLAG_SELECTS.items()
        },
        **{
            cv.Optional(key): select.select_schema(
                QingpingClockValueSelect,
                icon=icon,
                entity_category=ENTITY_CATEGORY_CONFIG,
            ).extend(cv.COMPONENT_SCHEMA)
            for key, (_, _, _, icon) in VALUE_SELECTS.items()
        },
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    for key, (flag, options, _) in FLAG_SELECTS.items():
        if key in config:
            conf = config[key]
            var = await select.new_select(conf, options=options, fixed_options=True)
            await cg.register_component(var, conf)
            cg.add(var.set_parent(hub))
            cg.add(var.set_flag(flag))
    for key, (index, width, pairs, _) in VALUE_SELECTS.items():
        if key in config:
            conf = config[key]
            var = await select.new_select(
                conf, options=[option for option, _ in pairs], fixed_options=True
            )
            await cg.register_component(var, conf)
            cg.add(var.set_parent(hub))
            cg.add(var.set_field(index, width))
            cg.add(var.set_values(cg.ArrayInitializer(*[value for _, value in pairs])))
