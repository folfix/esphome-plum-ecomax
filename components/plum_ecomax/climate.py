"""Heating circuits as thermostats: their water, its target, and whether they are on."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import climate

from . import ENTITY_SCHEMA, bind, hub_model, plum_ecomax_ns
from .sensor import CONF_CIRCUIT

DEPENDENCIES = ["plum_ecomax"]
CONF_HEAT_MODE = "heat_mode"

CircuitClimate = plum_ecomax_ns.class_("CircuitClimate", climate.Climate)

# There is no default for what a circuit heats. For radiators ("heating") the controller drops the
# highest temperature that protects a floor, so the choice has to be made by somebody who knows.
CONFIG_SCHEMA = (
    climate.climate_schema(CircuitClimate)
    .extend(ENTITY_SCHEMA)
    .extend(
        {
            cv.Required(CONF_CIRCUIT): cv.int_range(min=1, max=8),
            cv.Required(CONF_HEAT_MODE): cv.one_of(
                "heated_floor", "heating", "pump_only", lower=True
            ),
        }
    )
)


async def to_code(config):
    """Generate one circuit."""
    model = hub_model(config)
    number = config[CONF_CIRCUIT]
    if number > len(model.circuits):
        raise cv.Invalid(f"{model.name} has {len(model.circuits)} circuits")
    circuit = model.circuits[number - 1]
    var = await climate.new_climate(config)
    cg.add(var.set_circuit(number - 1))
    cg.add(
        var.set_settings(model.settings[circuit.target].index, model.settings[circuit.mode].index)
    )
    cg.add(var.set_modes(model.circuit_modes["off"], model.circuit_modes[config[CONF_HEAT_MODE]]))
    hub = await bind(config, var, parented=True)
    cg.add(hub.add_entity(var))
