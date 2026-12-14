import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv
from esphome.const import CONF_SYNC, ENTITY_CATEGORY_CONFIG

from .. import CONF_QINGPING_CLOCK_ID, QINGPING_CLOCK_COMPONENT_SCHEMA

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_PAIR = "pair"
CONF_TEST_VOLUME = "test_volume"

ICON_SYNC = "mdi:clock-edit-outline"
ICON_PAIR = "mdi:bluetooth-connect"
ICON_TEST_VOLUME = "mdi:volume-high"

# The method of the hub each button calls
BUTTONS = {
    CONF_SYNC: "sync()",
    CONF_PAIR: "pair()",
    CONF_TEST_VOLUME: "test_volume()",
}

CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(CONF_SYNC): button.button_schema(
            button.ApplyButton, icon=ICON_SYNC
        ),
        cv.Optional(CONF_PAIR): button.button_schema(
            button.ApplyButton,
            icon=ICON_PAIR,
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
        cv.Optional(CONF_TEST_VOLUME): button.button_schema(
            button.ApplyButton,
            icon=ICON_TEST_VOLUME,
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    buttons = button.sub_buttons(config, parent=hub)
    for key, apply in BUTTONS.items():
        await buttons(key, None, apply=apply)
