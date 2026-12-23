from dataclasses import dataclass, field

from esphome import automation
import esphome.codegen as cg
from esphome.components import ble_client, time
from esphome.components.const import CONF_SLOT
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_TIME_ID, CONF_TIMEOUT
from esphome.core import CORE, ID
import esphome.final_validate as fv
from esphome.helpers import fnv1_hash
from esphome.types import ConfigType

CODEOWNERS = ["@syssi"]
DEPENDENCIES = ["ble_client", "time"]
AUTO_LOAD = ["sensor", "text_sensor"]
DOMAIN = "qingping_clock"
MULTI_CONF = True

CONF_QINGPING_CLOCK_ID = "qingping_clock_id"
CONF_TOKEN = "token"
CONF_LOG_TOKEN = "log_token"
CONF_SET_TIME = "set_time"
CONF_MAX_RETRIES = "max_retries"

CONF_ALARM_SLOTS = "alarm_slots"

ICON_ALARM = "mdi:alarm"

TOKEN_SIZE = 16
# Like repeat_count of the LVGL animimg widget
RETRIES_FOREVER = ("forever", "infinite")
ALARM_SLOTS = 16

qingping_clock_ns = cg.esphome_ns.namespace("qingping_clock")
QingpingClock = qingping_clock_ns.class_(
    "QingpingClock", cg.PollingComponent, ble_client.BLEClientNode
)
SyncAction = qingping_clock_ns.class_("SyncAction", automation.Action)
PairAction = qingping_clock_ns.class_("PairAction", automation.Action)


def validate_token(value):
    value = cv.string_strict(value).replace(":", "").replace(" ", "").lower()
    if len(value) != TOKEN_SIZE * 2:
        raise cv.Invalid(
            f"The token must be {TOKEN_SIZE} bytes ({TOKEN_SIZE * 2} hex characters)"
        )
    try:
        token = bytes.fromhex(value)
    except ValueError as err:
        raise cv.Invalid("The token must be hexadecimal") from err
    if not any(token):
        raise cv.Invalid("The token must not be all zeros")
    return value


def alarm_slots_schema(schema):
    """A list of alarm slots, each with the entities of schema"""

    def validate_unique(slots):
        seen = [slot[CONF_SLOT] for slot in slots]
        if len(seen) != len(set(seen)):
            raise cv.Invalid("Each alarm slot can be configured once per platform")
        return slots

    return cv.All(
        cv.ensure_list(
            cv.Schema(
                {cv.Required(CONF_SLOT): cv.int_range(min=0, max=ALARM_SLOTS - 1)}
            ).extend(schema)
        ),
        validate_unique,
    )


def validate_auto_connect(config) -> None:
    """The component connects for a sync only and disconnects afterwards: the BLE client must not keep the
    connection open. auto_connect defaults to true, so it has to be set to false explicitly."""
    client_id = config[ble_client.CONF_BLE_CLIENT_ID]
    client = fv.get_declaring_config(client_id)
    if client.get(ble_client.CONF_AUTO_CONNECT, True):
        raise cv.Invalid(
            f"The ble_client '{client_id}' of the clock must be configured with 'auto_connect: false', "
            "the clock is connected for a sync only",
            path=[ble_client.CONF_BLE_CLIENT_ID],
        )


FINAL_VALIDATE_SCHEMA = validate_auto_connect


def validate_max_retries(value):
    """A number of retries, or "forever"/"infinite", which is passed on as -1"""
    if isinstance(value, str) and value.strip().lower() in RETRIES_FOREVER:
        return -1
    try:
        return cv.int_range(min=0, max=1000)(value)
    except cv.Invalid as err:
        raise cv.Invalid(
            "max_retries must be a number from 0 to 1000, 'forever' or 'infinite'"
        ) from err


# The code generation helpers below came with ESPHome 2026.12.0. With an older ESPHome the module is still imported,
# so that require_esphome_version() reports the version instead of an import error.
class _MissingHubFunction:
    """Stands in for cg.HubFunction on an ESPHome older than 2026.12.0, whose validation fails anyway"""

    def __init__(self, *args, **kwargs) -> None:
        pass

    def param(self, name: str) -> str:
        return name


_HubFunction = getattr(cg, "HubFunction", _MissingHubFunction)

# Publishes the entities of the settings from the settings frame (13 02 ...), which holds at least 15 bytes
CONFIG_PUBLISHER = _HubFunction(
    "config",
    cg.void,
    [(cg.std_span.template(cg.uint8.operator("const")), "config")],
    define="USE_QINGPING_CLOCK_CONFIG_PUBLISHER",
)
CONFIG = CONFIG_PUBLISHER.param("config")
# Publishes the alarm entities from the 16 alarm slots read from the clock
AlarmTable = qingping_clock_ns.class_("AlarmTable")
ALARMS_PUBLISHER = _HubFunction(
    "alarms",
    cg.void,
    [(AlarmTable.const_ref(), "alarms")],
    define="USE_QINGPING_CLOCK_ALARMS_PUBLISHER",
)
ALARMS = ALARMS_PUBLISHER.param("alarms")
AlarmState = qingping_clock_ns.class_("AlarmState")


@dataclass
class QingpingClockData:
    # Clocks which got the static storage of their alarms
    alarm_storage: set[str] = field(default_factory=set)


def _get_data() -> QingpingClockData:
    return CORE.data.setdefault(DOMAIN, QingpingClockData())


def enable_alarms(hub, hub_id: ID) -> None:
    """Give the clock static storage for its alarms, once; called by every alarm platform"""
    if hub_id.id in _get_data().alarm_storage:
        return
    _get_data().alarm_storage.add(hub_id.id)
    cg.add(hub.set_alarm_storage(cg.static_storage(hub_id, AlarmState, 1)))


# Byte 5 of the settings: display and alarm flags
CONFIG_FLAGS = 5


QINGPING_CLOCK_COMPONENT_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_QINGPING_CLOCK_ID): cv.use_id(QingpingClock),
    }
)

CONFIG_SCHEMA = cv.All(
    # The code generation helpers (HubFunction, HUB_PUBLISHER, static_storage) came with 2026.12.0
    cv.require_esphome_version(2026, 12, 0),
    cv.Schema(
        {
            # The token stored in flash is keyed by the id, so a generated id, which depends on the order of the
            # blocks, could hand the token of one clock to another
            cv.Required(CONF_ID): cv.declare_id(QingpingClock),
            cv.GenerateID(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
            # Without a token the pair button generates one and keeps it in flash
            cv.Optional(CONF_TOKEN): cv.sensitive(validate_token),
            # The token is a secret, so it is logged on request only
            cv.Optional(CONF_LOG_TOKEN, default=False): cv.boolean,
            cv.Optional(
                CONF_TIMEOUT, default="120s"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_SET_TIME, default=True): cv.boolean,
            # A failed sync is retried every 5 minutes up to this many times
            cv.Optional(CONF_MAX_RETRIES, default=5): validate_max_retries,
        }
    )
    .extend(cv.polling_component_schema("24h"))
    .extend(ble_client.BLE_CLIENT_SCHEMA),
)


async def to_code(config: ConfigType) -> None:
    var = await ble_client.new_ble_node_component(config)

    time_ = await cg.get_variable(config[CONF_TIME_ID])
    cg.add(var.set_time(time_))
    cg.add(var.set_preference_key(fnv1_hash(f"{DOMAIN}{config[CONF_ID].id}")))
    cg.add(var.set_pairing_timeout(config[CONF_TIMEOUT]))
    cg.add(var.set_set_time(config[CONF_SET_TIME]))
    cg.add(var.set_max_retries(config[CONF_MAX_RETRIES]))

    if CONF_TOKEN in config:
        token = bytes.fromhex(config[CONF_TOKEN])
        cg.add(var.set_token(cg.ArrayInitializer(*token)))
    if config[CONF_LOG_TOKEN]:
        cg.add(var.set_log_token(True))


QINGPING_CLOCK_ACTION_SCHEMA = automation.maybe_simple_id(
    {
        cv.GenerateID(): cv.use_id(QingpingClock),
    }
)


@automation.register_action(
    "qingping_clock.sync", SyncAction, QINGPING_CLOCK_ACTION_SCHEMA, synchronous=True
)
async def sync_to_code(config, action_id, template_arg, args):
    parent = await cg.get_variable(config[CONF_ID])
    return cg.new_Pvariable(action_id, template_arg, parent)


@automation.register_action(
    "qingping_clock.pair", PairAction, QINGPING_CLOCK_ACTION_SCHEMA, synchronous=True
)
async def pair_to_code(config, action_id, template_arg, args):
    parent = await cg.get_variable(config[CONF_ID])
    return cg.new_Pvariable(action_id, template_arg, parent)
