"""Settings of the controller that are numbers."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import (
    CONF_DEVICE_CLASS,
    CONF_MAX_VALUE,
    CONF_MIN_VALUE,
    CONF_STEP,
    CONF_UNIT_OF_MEASUREMENT,
    DEVICE_CLASS_TEMPERATURE,
)

from . import (
    CONF_SETTING,
    ENTITY_SCHEMA,
    bind,
    find_setting,
    plum_ecomax_ns,
    setting_index,
    setting_key,
)
from .models import CELSIUS

DEPENDENCIES = ["plum_ecomax"]

SettingNumber = plum_ecomax_ns.class_("SettingNumber", number.Number)


def _limits(config):
    if config[CONF_MIN_VALUE] >= config[CONF_MAX_VALUE]:
        raise cv.Invalid("'min_value' must be below 'max_value'", path=[CONF_MIN_VALUE])
    return config


# The limits here are what Home Assistant offers. The controller's own limits always apply as well.
CONFIG_SCHEMA = cv.All(
    number.number_schema(SettingNumber)
    .extend(ENTITY_SCHEMA)
    .extend(
        {
            cv.Required(CONF_SETTING): setting_key,
            cv.Required(CONF_MIN_VALUE): cv.int_range(min=0, max=254),
            cv.Required(CONF_MAX_VALUE): cv.int_range(min=0, max=254),
            cv.Optional(CONF_STEP, default=1): cv.int_range(min=1, max=100),
        }
    ),
    _limits,
)


async def to_code(config):
    """Generate one number."""
    setting = find_setting(config)
    if setting is not None and setting.unit is not None:
        config.setdefault(CONF_UNIT_OF_MEASUREMENT, setting.unit)
        if setting.unit == CELSIUS:
            config.setdefault(CONF_DEVICE_CLASS, DEVICE_CLASS_TEMPERATURE)
    var = await number.new_number(
        config,
        min_value=config[CONF_MIN_VALUE],
        max_value=config[CONF_MAX_VALUE],
        step=config[CONF_STEP],
    )
    cg.add(var.set_setting(setting_index(config)))
    hub = await bind(config, var, parented=True)
    cg.add(hub.add_entity(var))
