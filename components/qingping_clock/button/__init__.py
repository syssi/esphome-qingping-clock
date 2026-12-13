import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_SYNC, ENTITY_CATEGORY_CONFIG

from .. import (
    CONF_QINGPING_CLOCK_ID,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
    qingping_clock_ns,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_PAIR = "pair"
CONF_PREVIEW_RINGTONE = "preview_ringtone"

ICON_SYNC = "mdi:clock-edit-outline"
ICON_PAIR = "mdi:bluetooth-connect"
ICON_PREVIEW_RINGTONE = "mdi:play-circle-outline"

QingpingClockButton = qingping_clock_ns.class_(
    "QingpingClockButton", button.Button, cg.Component
)
QingpingClockButtonType = qingping_clock_ns.enum("QingpingClockButtonType", True)

BUTTONS = {
    CONF_SYNC: QingpingClockButtonType.SYNC,
    CONF_PAIR: QingpingClockButtonType.PAIR,
    CONF_PREVIEW_RINGTONE: QingpingClockButtonType.PREVIEW_RINGTONE,
}

CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(CONF_SYNC): button.button_schema(
            QingpingClockButton, icon=ICON_SYNC
        ).extend(cv.COMPONENT_SCHEMA),
        cv.Optional(CONF_PAIR): button.button_schema(
            QingpingClockButton,
            icon=ICON_PAIR,
            entity_category=ENTITY_CATEGORY_CONFIG,
        ).extend(cv.COMPONENT_SCHEMA),
        cv.Optional(CONF_PREVIEW_RINGTONE): button.button_schema(
            QingpingClockButton,
            icon=ICON_PREVIEW_RINGTONE,
            entity_category=ENTITY_CATEGORY_CONFIG,
        ).extend(cv.COMPONENT_SCHEMA),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    for key, button_type in BUTTONS.items():
        if key in config:
            conf = config[key]
            var = cg.new_Pvariable(conf[CONF_ID])
            await cg.register_component(var, conf)
            await button.register_button(var, conf)
            cg.add(var.set_parent(hub))
            cg.add(var.set_type(button_type))
