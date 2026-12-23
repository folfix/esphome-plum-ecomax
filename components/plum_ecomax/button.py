"""Commands of the controller, such as telling it that the hopper is full."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button

from . import ENTITY_SCHEMA, bind, hub_model, plum_ecomax_ns
from .models import MODELS

DEPENDENCIES = ["plum_ecomax"]
CONF_COMMAND = "command"

CommandButton = plum_ecomax_ns.class_("CommandButton", button.Button)

# Only commands known by name: a wrong number here could start something on a real boiler.
CONFIG_SCHEMA = (
    button.button_schema(CommandButton)
    .extend(ENTITY_SCHEMA)
    .extend(
        {
            cv.Required(CONF_COMMAND): cv.one_of(
                *sorted({name for model in MODELS.values() for name in model.commands}), lower=True
            )
        }
    )
)


async def to_code(config):
    """Generate one button."""
    model = hub_model(config)
    if config[CONF_COMMAND] not in model.commands:
        raise cv.Invalid(f"{model.name} has no command '{config[CONF_COMMAND]}'")
    command = model.commands[config[CONF_COMMAND]]
    var = await button.new_button(config)
    cg.add(var.set_command(command.index, command.value))
    await bind(config, var, parented=True)
