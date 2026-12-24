from esphome.automation import parent_ref
import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv
from esphome.const import CONF_VOLUME, ENTITY_CATEGORY_CONFIG

from .. import (
    CONF_QINGPING_CLOCK_ID,
    CONFIG,
    CONFIG_FLAGS,
    CONFIG_PUBLISHER,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_TIME_FORMAT = "time_format"
CONF_TEMPERATURE_UNIT = "temperature_unit"
CONF_LANGUAGE = "language"
CONF_BRIGHTNESS_PREVIEW = "brightness_preview"

ICON_BRIGHTNESS_PREVIEW = "mdi:brightness-6"

# Momentary action, not a stored setting: selecting an option sets the display brightness live with 02 03 <level>.
# 10 entries, 10 % to 100 %; option i (0-based) sends level i + 1 (brightness in 10 % steps, so 100 % is level 10).
BRIGHTNESS_PREVIEW_OPTIONS = [f"{percent}%" for percent in range(10, 101, 10)]

# Bit of the flags byte (byte 5 of the settings), options for the bit cleared and set
FLAG_SELECTS = {
    CONF_TIME_FORMAT: (0x02, ["24h", "12h"], "mdi:hours-24"),
    CONF_TEMPERATURE_UNIT: (0x04, ["°C", "°F"], "mdi:thermometer"),
    CONF_LANGUAGE: (0x01, ["Chinese", "English"], "mdi:translate"),
}

# Byte of the settings, value of the first option (the next options count up), options, icon
BYTE_SELECTS = {
    CONF_VOLUME: (2, 1, [str(volume) for volume in range(1, 6)], "mdi:volume-high"),
}


def _select_schema(icon):
    return select.select_schema(
        select.ApplySelect, icon=icon, entity_category=ENTITY_CATEGORY_CONFIG
    )


CONFIG_SCHEMA = QINGPING_CLOCK_COMPONENT_SCHEMA.extend(
    {
        **{
            cv.Optional(key): _select_schema(icon)
            for key, (_, _, icon) in FLAG_SELECTS.items()
        },
        **{
            cv.Optional(key): _select_schema(icon)
            for key, (_, _, _, icon) in BYTE_SELECTS.items()
        },
        cv.Optional(CONF_BRIGHTNESS_PREVIEW): _select_schema(ICON_BRIGHTNESS_PREVIEW),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    selects = select.sub_selects(config, parent=hub)
    # The state is published once the clock confirmed a change, by the settings read afterwards
    for key, (flag, options, _) in FLAG_SELECTS.items():
        var = await selects(
            key,
            None,
            options=options,
            apply=f"set_config_bits({CONFIG_FLAGS}, {flag:#04x}, index != 0 ? {flag:#04x} : 0)",
        )
        if var is not None:
            state = cg.RawExpression(
                f"static_cast<size_t>(({CONFIG}[{CONFIG_FLAGS}] & {flag:#04x}) != 0)"
            )
            CONFIG_PUBLISHER.add(hub, parent_ref(var).publish_state(state))
    for key, (index, first_value, options, _) in BYTE_SELECTS.items():
        var = await selects(
            key,
            None,
            options=options,
            apply=f"set_config_bits({index}, 0xFF, {first_value} + index)",
        )
        if var is not None:
            # A value without an option (e.g. written by a newer app) leaves the state alone
            option = f"static_cast<uint8_t>({CONFIG}[{index}] - {first_value})"
            CONFIG_PUBLISHER.add(
                hub,
                cg.RawStatement(
                    f"if ({option} < {len(options)}) "
                    f"{parent_ref(var)}->publish_state(static_cast<size_t>({option}));"
                ),
            )
    # The brightness preview is a momentary action, not a stored setting: there is nothing to read back from the
    # clock, so the select publishes the option it just sent (publish="after"). Option i sends level i + 1.
    await selects(
        CONF_BRIGHTNESS_PREVIEW,
        None,
        options=BRIGHTNESS_PREVIEW_OPTIONS,
        apply="preview_brightness(index + 1)",
        publish="after",
    )
