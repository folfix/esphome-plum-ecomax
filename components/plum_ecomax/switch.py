"""Settings of the controller that are on or off."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch

from . import CONF_SETTING, ENTITY_SCHEMA, bind, plum_ecomax_ns, setting_index, setting_key

DEPENDENCIES = ["plum_ecomax"]
CONF_ON_VALUE = "on_value"
CONF_OFF_VALUE = "off_value"

SettingSwitch = plum_ecomax_ns.class_("SettingSwitch", switch.Switch)

# The controller remembers its settings, so nothing is restored after a restart of the board.
CONFIG_SCHEMA = (
    switch.switch_schema(SettingSwitch, default_restore_mode="DISABLED")
    .extend(ENTITY_SCHEMA)
    .extend(
        {
            cv.Required(CONF_SETTING): setting_key,
            cv.Optional(CONF_ON_VALUE, default=1): cv.int_range(min=0, max=254),
            cv.Optional(CONF_OFF_VALUE, default=0): cv.int_range(min=0, max=254),
        }
    )
)


async def to_code(config):
    """Generate one switch."""
    var = await switch.new_switch(config)
    cg.add(var.set_setting(setting_index(config)))
    cg.add(var.set_values(config[CONF_ON_VALUE], config[CONF_OFF_VALUE]))
    hub = await bind(config, var, parented=True)
    cg.add(hub.add_entity(var))
