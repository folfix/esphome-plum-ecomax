"""ESPHome component for Plum ecoMAX boiler controllers, in the place of the ecoNET module.

The board speaks the controller's protocol itself, and Home Assistant only sees entities.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import automation
from esphome.components import uart
from esphome.const import (
    CONF_ID,
    CONF_MODE,
    CONF_MODEL,
    CONF_UART_ID,
    CONF_UPDATE_INTERVAL,
)
from esphome.core import CORE

from .models import MODELS

CODEOWNERS = ["@folfix"]
DEPENDENCIES = ["network"]
AUTO_LOAD = [
    "binary_sensor",
    "button",
    "climate",
    "number",
    "select",
    "sensor",
    "switch",
    "text_sensor",
    "uart",
    "water_heater",
]

DOMAIN = "plum_ecomax"
CONF_PLUM_ECOMAX_ID = "plum_ecomax_id"
CONF_ON_CHANGE_FAILED = "on_change_failed"
CONF_SETTING = "setting"

plum_ecomax_ns = cg.esphome_ns.namespace("plum_ecomax")
PlumEcomax = plum_ecomax_ns.class_("PlumEcomax", cg.Component, uart.UARTDevice)
Mode = plum_ecomax_ns.enum("Mode", is_class=True)
MODES = {"listen": Mode.LISTEN, "read_only": Mode.READ_ONLY, "read_write": Mode.READ_WRITE}


def _uart_or_listen(config):
    """Require a UART in every mode that talks."""
    if CONF_UART_ID not in config and config[CONF_MODE] != "listen":
        raise cv.Invalid("without 'uart_id' only the mode 'listen' is possible", path=[CONF_MODE])
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(PlumEcomax),
            cv.Required(CONF_MODEL): cv.one_of(*MODELS, lower=True),
            cv.Optional(CONF_UART_ID): cv.use_id(uart.UARTComponent),
            cv.Optional(CONF_MODE, default="read_only"): cv.one_of(*MODES, lower=True),
            cv.Optional(CONF_UPDATE_INTERVAL, default="10s"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_ON_CHANGE_FAILED): automation.validate_automation(single=True),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _uart_or_listen,
)


def _final_validate(config):
    """Check the UART against what the controller speaks."""
    if CONF_UART_ID not in config:
        return config
    return uart.final_validate_device_schema(
        DOMAIN,
        baud_rate=115200,
        data_bits=8,
        parity="NONE",
        stop_bits=1,
        require_rx=True,
        require_tx=config[CONF_MODE] != "listen",
    )(config)


FINAL_VALIDATE_SCHEMA = _final_validate

ENTITY_SCHEMA = cv.Schema({cv.GenerateID(CONF_PLUM_ECOMAX_ID): cv.use_id(PlumEcomax)})


def setting_key(value):
    """Validate a setting: a name known for some model, or the number of any other one."""
    if isinstance(value, int) or (isinstance(value, str) and value.isdigit()):
        return cv.int_range(min=0, max=254)(value)
    known = sorted({name for model in MODELS.values() for name in model.settings})
    return cv.one_of(*known, lower=True)(value)


def hub_model(config):
    """Return the model of the hub that an entity belongs to."""
    hubs = CORE.config[DOMAIN]
    hubs = hubs if isinstance(hubs, list) else [hubs]
    wanted = config[CONF_PLUM_ECOMAX_ID].id
    hub = next((hub for hub in hubs if hub[CONF_ID].id == wanted), hubs[0])
    return MODELS[hub[CONF_MODEL]]


def find_setting(config, key=CONF_SETTING):
    """Return the entry of the model's table for an entity's setting, or None for a bare number."""
    model = hub_model(config)
    value = config[key]
    if isinstance(value, int):
        return None
    if value not in model.settings:
        raise cv.Invalid(f"{model.name} has no setting '{value}'")
    return model.settings[value]


def setting_index(config, key=CONF_SETTING):
    """Return the number of an entity's setting."""
    setting = find_setting(config, key)
    return config[key] if setting is None else setting.index


async def bind(config, var, parented=False):
    """Connect an entity to its hub."""
    hub = await cg.get_variable(config[CONF_PLUM_ECOMAX_ID])
    if parented:
        await cg.register_parented(var, hub)
    return hub


async def to_code(config):
    """Generate the hub."""
    var = cg.new_Pvariable(config[CONF_ID], MODES[config[CONF_MODE]])
    await cg.register_component(var, config)
    if CONF_UART_ID in config:
        await uart.register_uart_device(var, config)
    cg.add(var.set_update_interval(config[CONF_UPDATE_INTERVAL]))
    if CONF_ON_CHANGE_FAILED in config:
        await automation.build_automation(
            var.get_change_failed_trigger(),
            [(cg.uint8, "setting"), (cg.uint8, "value")],
            config[CONF_ON_CHANGE_FAILED],
        )
