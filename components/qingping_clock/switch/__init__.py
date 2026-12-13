from esphome.automation import parent_ref
import esphome.codegen as cg
from esphome.components import switch
from esphome.components.const import CONF_ENABLED
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_CONFIG

from .. import (
    ALARMS,
    ALARMS_PUBLISHER,
    CONF_ALARM_SLOTS,
    CONF_QINGPING_CLOCK_ID,
    CONF_SLOT,
    CONFIG,
    CONFIG_FLAGS,
    CONFIG_PUBLISHER,
    QINGPING_CLOCK_COMPONENT_SCHEMA,
    alarm_slots_schema,
    enable_alarms,
    qingping_clock_ns,
)

DEPENDENCIES = ["qingping_clock"]

CODEOWNERS = ["@syssi"]

CONF_NIGHT_MODE = "night_mode"
CONF_DEFAULT_START = "default_start"
CONF_DEFAULT_END = "default_end"
CONF_ALARMS = "alarms"
CONF_SNOOZE = "snooze"

ICON_NIGHT_MODE = "mdi:weather-night"
ICON_ALARMS = "mdi:alarm-multiple"
ICON_ALARM = "mdi:alarm"
ICON_SNOOZE = "mdi:alarm-snooze"
ICON_DAY = "mdi:calendar-week"

QingpingClockNightModeSwitch = qingping_clock_ns.class_(
    "QingpingClockNightModeSwitch", switch.Switch
)


SWITCHES = [CONF_NIGHT_MODE, CONF_ALARMS]

# Byte 5 of the settings, bit 4 set: all alarms off
FLAG_ALARMS_OFF = 0x10

DAYS = [
    "monday",
    "tuesday",
    "wednesday",
    "thursday",
    "friday",
    "saturday",
    "sunday",
]

# Part of an alarm entry: byte, mask, value when on
ALARM_SWITCHES = {
    CONF_ENABLED: (0, 0xFF, 1, ICON_ALARM),
    CONF_SNOOZE: (4, 0xFF, 1, ICON_SNOOZE),
    **{day: (3, 1 << bit, 1 << bit, ICON_DAY) for bit, day in enumerate(DAYS)},
}


def alarm_switch_schema(icon):
    return switch.switch_schema(
        switch.ApplySwitch,
        icon=icon,
        block_inverted=True,
        default_restore_mode="DISABLED",
    )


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
            ).extend(
                {
                    # Written when the night mode is turned on before the clock reported a window in use
                    cv.Optional(CONF_DEFAULT_START, default="22:00"): cv.time_of_day,
                    cv.Optional(CONF_DEFAULT_END, default="07:00"): cv.time_of_day,
                }
            ),
            validate_window,
        ),
        cv.Optional(CONF_ALARMS): switch.switch_schema(
            switch.ApplySwitch,
            icon=ICON_ALARMS,
            block_inverted=True,
            default_restore_mode="DISABLED",
        ),
        cv.Optional(CONF_ALARM_SLOTS): alarm_slots_schema(
            {
                cv.Optional(key): alarm_switch_schema(icon)
                for key, (_, _, _, icon) in ALARM_SWITCHES.items()
            }
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_QINGPING_CLOCK_ID])
    if CONF_NIGHT_MODE in config:
        conf = config[CONF_NIGHT_MODE]
        var = await switch.new_switch(conf)
        cg.add(var.set_parent(hub))
        CONFIG_PUBLISHER.add(hub, parent_ref(var).on_config(CONFIG))
        start = conf[CONF_DEFAULT_START]
        end = conf[CONF_DEFAULT_END]
        cg.add(
            var.set_default_window(
                start["hour"], start["minute"], end["hour"], end["minute"]
            )
        )
    # The state is published once the clock confirmed a change, by the settings read afterwards
    switches = switch.sub_switches(config, parent=hub)
    alarms = await switches(
        CONF_ALARMS,
        None,
        apply=f"set_config_bits({CONFIG_FLAGS}, {FLAG_ALARMS_OFF:#04x}, state ? 0 : {FLAG_ALARMS_OFF:#04x})",
    )
    if alarms is not None:
        # Bit 4 set: all alarms off
        on = cg.RawExpression(
            f"({CONFIG}[{CONFIG_FLAGS}] & {FLAG_ALARMS_OFF:#04x}) == 0"
        )
        CONFIG_PUBLISHER.add(hub, parent_ref(alarms).publish_state(on))
    if config.get(CONF_ALARM_SLOTS):
        enable_alarms(hub, config[CONF_QINGPING_CLOCK_ID])
    for slot_config in config.get(CONF_ALARM_SLOTS, []):
        slot = slot_config[CONF_SLOT]
        slot_switches = switch.sub_switches(slot_config, parent=hub)
        for key, (index, mask, value, _) in ALARM_SWITCHES.items():
            # On if the byte of the entry holds value within mask, off for an empty slot. The state is published
            # once the clock confirmed a change, by the alarms read afterwards.
            var = await slot_switches(
                key,
                None,
                apply=f"set_alarm_bits({slot}, {index}, {mask:#04x}, state ? {value:#04x} : 0)",
            )
            if var is not None:
                entry = f"{ALARMS}[{slot}]"
                on = cg.RawExpression(
                    f"!qingping_clock::alarm_empty({entry}) && ({entry}[{index}] & {mask:#04x}) == {value:#04x}"
                )
                ALARMS_PUBLISHER.add(hub, parent_ref(var).publish_state(on))
