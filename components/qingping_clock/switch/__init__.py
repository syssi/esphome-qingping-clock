import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG

from .. import (
    CONF_QINGPING_CLOCK_ID,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
    qingping_clock_ns,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_NIGHT_MODE = "night_mode"
CONF_DEFAULT_START = "default_start"
CONF_DEFAULT_END = "default_end"

ICON_NIGHT_MODE = "mdi:weather-night"

QingpingClockNightModeSwitch = qingping_clock_ns.class_(
    "QingpingClockNightModeSwitch", switch.Switch, cg.Component
)

SWITCHES = [CONF_NIGHT_MODE]


def minutes(value):
    return value["hour"] * 60 + value["minute"]


def validate_window(config):
    length = (
        minutes(config[CONF_DEFAULT_END]) - minutes(config[CONF_DEFAULT_START])
    ) % (24 * 60)
    if length == 1:
        raise cv.Invalid("A window of one minute turns the night mode off")
    return config


CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {
        cv.Optional(CONF_NIGHT_MODE): cv.All(
            switch.switch_schema(
                QingpingClockNightModeSwitch,
                icon=ICON_NIGHT_MODE,
                entity_category=ENTITY_CATEGORY_CONFIG,
                block_inverted=True,
                default_restore_mode="DISABLED",
            )
            .extend(
                {
                    # Written when the night mode is turned on before the clock reported a window in use
                    cv.Optional(CONF_DEFAULT_START, default="22:00"): cv.time_of_day,
                    cv.Optional(CONF_DEFAULT_END, default="07:00"): cv.time_of_day,
                }
            )
            .extend(cv.COMPONENT_SCHEMA),
            validate_window,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    if CONF_NIGHT_MODE in config:
        conf = config[CONF_NIGHT_MODE]
        var = await switch.new_switch(conf)
        await cg.register_component(var, conf)
        cg.add(var.set_parent(hub))
        start = conf[CONF_DEFAULT_START]
        end = conf[CONF_DEFAULT_END]
        cg.add(
            var.set_default_window(
                start["hour"], start["minute"], end["hour"], end["minute"]
            )
        )
