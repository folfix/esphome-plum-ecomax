"""The state of the controller, its versions and what was last changed on its panel."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text_sensor
from esphome.const import CONF_TYPE, ENTITY_CATEGORY_DIAGNOSTIC

from . import ENTITY_SCHEMA, bind, plum_ecomax_ns

DEPENDENCIES = ["plum_ecomax"]

TextReading = plum_ecomax_ns.class_("TextReading", text_sensor.TextSensor)
Text = plum_ecomax_ns.enum("Text", is_class=True)


def _schema(**options):
    return text_sensor.text_sensor_schema(TextReading, **options).extend(ENTITY_SCHEMA)


TYPES = {
    "state": (Text.STATE, _schema()),
    "panel_change": (
        Text.PANEL_CHANGE,
        _schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
    "controller_version": (
        Text.CONTROLLER_VERSION,
        _schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
    ),
    "panel_version": (Text.PANEL_VERSION, _schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC)),
}

CONFIG_SCHEMA = cv.typed_schema({name: schema for name, (_, schema) in TYPES.items()}, lower=True)


async def to_code(config):
    """Generate one text sensor."""
    var = await text_sensor.new_text_sensor(config)
    cg.add(var.set_text(TYPES[config[CONF_TYPE]][0]))
    hub = await bind(config, var)
    cg.add(hub.add_entity(var))
