import esphome.codegen as cg
from esphome.components import datetime
import esphome.config_validation as cv
from esphome.const import CONF_ENTITY_CATEGORY, CONF_ICON, ENTITY_CATEGORY_CONFIG

from .. import (
    CONF_QINGPING_CLOCK_ID,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
    qingping_clock_ns,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_NIGHT_START = "night_start"
CONF_NIGHT_END = "night_end"

QingpingClockTime = qingping_clock_ns.class_(
    "QingpingClockTime", datetime.TimeEntity, cg.Component
)

# Byte of the hour, the minute follows
TIMES = {
    CONF_NIGHT_START: (9, "mdi:weather-sunset-down"),
    CONF_NIGHT_END: (11, "mdi:weather-sunset-up"),
}


def time_schema(icon):
    return (
        datetime.time_schema(QingpingClockTime)
        .extend(
            {
                cv.Optional(CONF_ICON, default=icon): cv.icon,
                cv.Optional(
                    CONF_ENTITY_CATEGORY, default=ENTITY_CATEGORY_CONFIG
                ): cv.entity_category,
            }
        )
        .extend(cv.COMPONENT_SCHEMA)
    )


CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {cv.Optional(key): time_schema(icon) for key, (_, icon) in TIMES.items()}
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    for key, (index, _) in TIMES.items():
        if key in config:
            conf = config[key]
            var = await datetime.new_datetime(conf)
            await cg.register_component(var, conf)
            cg.add(var.set_parent(hub))
            cg.add(var.set_index(index))
