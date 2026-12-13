from esphome.automation import parent_ref
import esphome.codegen as cg
from esphome.components import datetime
import esphome.config_validation as cv
from esphome.const import (
    CONF_ENTITY_CATEGORY,
    CONF_ICON,
    CONF_TIME,
    ENTITY_CATEGORY_CONFIG,
)

from .. import (
    CONF_ALARM_SLOTS,
    CONF_QINGPING_CLOCK_ID,
    CONF_SLOT,
    CONFIG,
    CONFIG_PUBLISHER,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
    alarm_slots_schema,
    qingping_clock_ns,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_NIGHT_START = "night_start"
CONF_NIGHT_END = "night_end"

QingpingClockTime = qingping_clock_ns.class_("QingpingClockTime", datetime.TimeEntity)
QingpingClockAlarmTime = qingping_clock_ns.class_(
    "QingpingClockAlarmTime", datetime.TimeEntity, cg.Component
)

ICON_ALARM = "mdi:alarm"

# Byte of the hour, the minute follows
TIMES = {
    CONF_NIGHT_START: (9, "mdi:weather-sunset-down"),
    CONF_NIGHT_END: (11, "mdi:weather-sunset-up"),
}


def time_schema(icon, class_=QingpingClockTime, entity_category=ENTITY_CATEGORY_CONFIG):
    schema = datetime.time_schema(class_).extend(
        {
            cv.Optional(CONF_ICON, default=icon): cv.icon,
            cv.Optional(
                CONF_ENTITY_CATEGORY, default=entity_category
            ): cv.entity_category,
        }
    )
    # The times of the settings get their state from the hub, the alarm times are still components
    if class_ is QingpingClockTime:
        return schema
    return schema.extend(cv.COMPONENT_SCHEMA)


CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {
        **{cv.Optional(key): time_schema(icon) for key, (_, icon) in TIMES.items()},
        cv.Optional(CONF_ALARM_SLOTS): alarm_slots_schema(
            {
                cv.Optional(CONF_TIME): time_schema(
                    ICON_ALARM, QingpingClockAlarmTime, ""
                )
            }
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    for key, (index, _) in TIMES.items():
        if key in config:
            conf = config[key]
            var = await datetime.new_datetime(conf)
            cg.add(var.set_parent(hub))
            cg.add(var.set_index(index))
            CONFIG_PUBLISHER.add(hub, parent_ref(var).on_config(CONFIG))
    for slot in config.get(CONF_ALARM_SLOTS, []):
        if CONF_TIME in slot:
            conf = slot[CONF_TIME]
            var = await datetime.new_datetime(conf)
            await cg.register_component(var, conf)
            cg.add(var.set_parent(hub))
            cg.add(var.set_slot(slot[CONF_SLOT]))
