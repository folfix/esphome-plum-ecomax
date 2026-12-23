"""Readings of the controller as numbers."""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor
from esphome.const import (
    CONF_TYPE,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_TEMPERATURE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_CELSIUS,
    UNIT_KILOWATT,
    UNIT_PERCENT,
)

from . import CONF_SETTING, ENTITY_SCHEMA, bind, plum_ecomax_ns, setting_index, setting_key

DEPENDENCIES = ["plum_ecomax"]
CONF_CIRCUIT = "circuit"

ReadingSensor = plum_ecomax_ns.class_("ReadingSensor", sensor.Sensor)
Reading = plum_ecomax_ns.enum("Reading", is_class=True)

# The temperatures by their number in the sensor data message.
TEMPERATURES = (
    "boiler_temperature",
    "feeder_temperature",
    "hot_water_temperature",
    "outdoor_temperature",
    "return_temperature",
    "exhaust_temperature",
    "flame_temperature",
    "buffer_top_temperature",
    "buffer_bottom_temperature",
    "solar_top_temperature",
    "solar_bottom_temperature",
    "fireplace_temperature",
    None,  # the total gain of the solar panels, not a temperature
    "hydraulic_coupler_temperature",
    "exchanger_temperature",
    "air_in_temperature",
    "air_out_temperature",
)


def _schema(**options):
    options.setdefault("state_class", STATE_CLASS_MEASUREMENT)
    return sensor.sensor_schema(ReadingSensor, **options).extend(ENTITY_SCHEMA)


def _temperature(accuracy_decimals=1):
    return _schema(
        unit_of_measurement=UNIT_CELSIUS,
        device_class=DEVICE_CLASS_TEMPERATURE,
        accuracy_decimals=accuracy_decimals,
    )


def _percent():
    return _schema(unit_of_measurement=UNIT_PERCENT, accuracy_decimals=0)


def _counter():
    return _schema(
        accuracy_decimals=0,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    )


_CIRCUIT = {cv.Required(CONF_CIRCUIT): cv.int_range(min=1, max=8)}

READINGS = {
    "circuit_temperature": (Reading.CIRCUIT_TEMPERATURE, _temperature().extend(_CIRCUIT)),
    "circuit_target": (Reading.CIRCUIT_TARGET, _temperature(0).extend(_CIRCUIT)),
    "boiler_target": (Reading.BOILER_TARGET, _temperature(0)),
    "hot_water_target": (Reading.HOT_WATER_TARGET, _temperature(0)),
    "fuel_level": (Reading.FUEL_LEVEL, _percent()),
    "fan_power": (Reading.FAN_POWER, _percent()),
    "boiler_load": (Reading.BOILER_LOAD, _percent()),
    "boiler_power": (
        Reading.BOILER_POWER,
        _schema(
            unit_of_measurement=UNIT_KILOWATT,
            device_class=DEVICE_CLASS_POWER,
            accuracy_decimals=1,
        ),
    ),
    "fuel_consumption": (
        Reading.FUEL_CONSUMPTION,
        _schema(unit_of_measurement="kg/h", accuracy_decimals=2),
    ),
    "oxygen": (Reading.OXYGEN, _schema(unit_of_measurement=UNIT_PERCENT, accuracy_decimals=1)),
    "setting": (
        Reading.SETTING,
        _schema(accuracy_decimals=0).extend({cv.Required(CONF_SETTING): setting_key}),
    ),
    "frame_errors": (Reading.FRAME_ERRORS, _counter()),
    "failed_changes": (Reading.FAILED_CHANGES, _counter()),
    "repeated_changes": (Reading.REPEATED_CHANGES, _counter()),
    "unanswered_requests": (Reading.UNANSWERED, _counter()),
    "late_turns": (Reading.LATE_TURNS, _counter()),
}

CONFIG_SCHEMA = cv.typed_schema(
    {
        **{name: _temperature() for name in TEMPERATURES if name is not None},
        **{name: schema for name, (_, schema) in READINGS.items()},
    },
    lower=True,
)


async def to_code(config):
    """Generate one sensor."""
    var = await sensor.new_sensor(config)
    kind = config[CONF_TYPE]
    index = 0
    if kind in TEMPERATURES:
        reading, index = Reading.TEMPERATURE, TEMPERATURES.index(kind)
    else:
        reading = READINGS[kind][0]
    if CONF_CIRCUIT in config:
        index = config[CONF_CIRCUIT] - 1
    if CONF_SETTING in config:
        index = setting_index(config)
    cg.add(var.set_reading(reading, index))
    hub = await bind(config, var)
    cg.add(hub.add_entity(var))
