"""The hot water tank: its temperature, the temperature asked of it, and how it is heated."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import water_heater

from . import ENTITY_SCHEMA, bind, hub_model, plum_ecomax_ns

DEPENDENCIES = ["plum_ecomax"]

HotWater = plum_ecomax_ns.class_("HotWater", water_heater.WaterHeater)

CONFIG_SCHEMA = water_heater.water_heater_schema(HotWater).extend(ENTITY_SCHEMA)


async def to_code(config):
    """Generate the hot water tank."""
    model = hub_model(config)
    if model.hot_water is None:
        raise cv.Invalid(f"the hot water settings of {model.name} are not known")
    target = model.settings[model.hot_water.target]
    mode = model.settings[model.hot_water.mode]
    values = {name: value for value, name in mode.options.items()}
    var = await water_heater.new_water_heater(config)
    cg.add(var.set_settings(target.index, mode.index))
    cg.add(var.set_modes(values["off"], values["priority"], values["no_priority"]))
    hub = await bind(config, var, parented=True)
    cg.add(hub.add_entity(var))
