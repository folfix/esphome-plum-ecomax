"""Settings of the controller that are choices."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select
from esphome.const import CONF_OPTIONS

from . import (
    CONF_SETTING,
    ENTITY_SCHEMA,
    bind,
    find_setting,
    plum_ecomax_ns,
    setting_index,
    setting_key,
)

DEPENDENCIES = ["plum_ecomax"]

SettingSelect = plum_ecomax_ns.class_("SettingSelect", select.Select)


def _options(value):
    """Validate the label of each value."""
    value = cv.Schema({cv.int_range(min=0, max=254): cv.string_strict})(value)
    if not value:
        raise cv.Invalid("at least one option is required")
    if len(set(value.values())) != len(value):
        raise cv.Invalid("option labels must be unique")
    return value


CONFIG_SCHEMA = (
    select.select_schema(SettingSelect)
    .extend(ENTITY_SCHEMA)
    .extend(
        {
            cv.Required(CONF_SETTING): setting_key,
            cv.Optional(CONF_OPTIONS): _options,
        }
    )
)


async def to_code(config):
    """Generate one select. Without options of its own it gets those of the model."""
    setting = find_setting(config)
    options = config.get(CONF_OPTIONS)
    if options is None:
        if setting is None or setting.options is None:
            raise cv.Invalid(f"'options' are required for setting '{config[CONF_SETTING]}'")
        options = setting.options
    var = await select.new_select(config, options=list(options.values()))
    cg.add(var.set_setting(setting_index(config)))
    cg.add(var.set_values(list(options)))
    hub = await bind(config, var, parented=True)
    cg.add(hub.add_entity(var))
