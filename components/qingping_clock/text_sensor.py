import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_STATUS, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_QINGPING_CLOCK_ID, QINGPING_CLOCK_COMPONENT_SCHEMA

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_FIRMWARE_VERSION = "firmware_version"
CONF_RINGTONE = "ringtone"

ICON_STATUS = "mdi:clock-check-outline"
ICON_FIRMWARE_VERSION = "mdi:chip"
ICON_RINGTONE = "mdi:music-note"

TEXT_SENSORS = [
    CONF_STATUS,
    CONF_FIRMWARE_VERSION,
    CONF_RINGTONE,
]

CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(CONF_STATUS): text_sensor.text_sensor_schema(
            icon=ICON_STATUS,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_FIRMWARE_VERSION): text_sensor.text_sensor_schema(
            icon=ICON_FIRMWARE_VERSION,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        # The ringtone stored in the clock, it can be changed by an upload only
        cv.Optional(CONF_RINGTONE): text_sensor.text_sensor_schema(
            icon=ICON_RINGTONE,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    for key in TEXT_SENSORS:
        if key in config:
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_text_sensor")(sens))
