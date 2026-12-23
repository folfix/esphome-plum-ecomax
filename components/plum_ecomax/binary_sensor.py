"""Outputs, pumps and the connection of the controller."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import (
    CONF_TYPE,
    DEVICE_CLASS_CONNECTIVITY,
    DEVICE_CLASS_PROBLEM,
    DEVICE_CLASS_RUNNING,
    ENTITY_CATEGORY_DIAGNOSTIC,
)

from . import ENTITY_SCHEMA, bind, plum_ecomax_ns
from .sensor import CONF_CIRCUIT

DEPENDENCIES = ["plum_ecomax"]

FlagSensor = plum_ecomax_ns.class_("FlagSensor", binary_sensor.BinarySensor)
Flag = plum_ecomax_ns.enum("Flag", is_class=True)

# The outputs by their bit in the sensor data message.
OUTPUTS = (
    "fan",
    "feeder",
    "boiler_pump",
    "hot_water_pump",
    "circulation_pump",
    "lighter",
    "alarm_output",
    "reserve_boiler_output",
    "exhaust_fan",
    "feeder_2",
    "outer_feeder",
    "solar_pump",
    "fireplace_pump",
    "gcz_contact",
    "blow_fan_1",
    "blow_fan_2",
)


def _schema(**options):
    return binary_sensor.binary_sensor_schema(FlagSensor, **options).extend(ENTITY_SCHEMA)


# Relays that say something about the wiring rather than about something running.
_CONTACTS = ("alarm_output", "reserve_boiler_output", "gcz_contact")

CONFIG_SCHEMA = cv.typed_schema(
    {
        **{
            name: _schema() if name in _CONTACTS else _schema(device_class=DEVICE_CLASS_RUNNING)
            for name in OUTPUTS
        },
        "circuit_pump": _schema(device_class=DEVICE_CLASS_RUNNING).extend(
            {cv.Required(CONF_CIRCUIT): cv.int_range(min=1, max=8)}
        ),
        "alert": _schema(device_class=DEVICE_CLASS_PROBLEM),
        "connected": _schema(
            device_class=DEVICE_CLASS_CONNECTIVITY, entity_category=ENTITY_CATEGORY_DIAGNOSTIC
        ),
    },
    lower=True,
)


async def to_code(config):
    """Generate one binary sensor."""
    var = await binary_sensor.new_binary_sensor(config)
    kind = config[CONF_TYPE]
    if kind in OUTPUTS:
        flag, index = Flag.OUTPUT, OUTPUTS.index(kind)
    elif kind == "circuit_pump":
        flag, index = Flag.CIRCUIT_PUMP, config[CONF_CIRCUIT] - 1
    else:
        flag, index = {"alert": Flag.ALERT, "connected": Flag.CONNECTED}[kind], 0
    cg.add(var.set_flag(flag, index))
    hub = await bind(config, var)
    cg.add(hub.add_entity(var))
