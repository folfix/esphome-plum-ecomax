"""What is known about each controller model: the numbers of its settings and what they mean.

The controller keeps its settings in one table and knows them only by their number, which differs
between models. This file gives them names. To add a model, add a ``Model`` here; the README says
how to find out what the numbers of a controller mean.
"""

from dataclasses import dataclass, field


@dataclass(frozen=True)
class Setting:
    """One entry of the controller's table of settings.

    Attributes:
        index: Its number in the table.
        unit: The unit of a number, or None.
        options: The meaning of each value of a choice, or None for a number.
    """

    index: int
    unit: str | None = None
    options: dict[int, str] | None = None


@dataclass(frozen=True)
class Command:
    """A value that makes the controller do something, instead of being kept.

    Attributes:
        index: The number of the setting it is written to.
        value: The value to write.
    """

    index: int
    value: int


@dataclass(frozen=True)
class Circuit:
    """The settings of one heating circuit.

    Attributes:
        target: The setting with its target temperature.
        mode: The setting that switches it off or tells what it heats.
    """

    target: str
    mode: str


@dataclass(frozen=True)
class HotWater:
    """The settings of the hot water tank.

    Attributes:
        target: The setting with its target temperature.
        mode: The setting that switches it off or tells how it is heated. Its options have to be
            ``off``, ``priority`` (hot water first) and ``no_priority`` (beside the heating).
    """

    target: str
    mode: str


@dataclass(frozen=True)
class Model:
    """One controller model.

    Attributes:
        name: The name the controller gives itself.
        settings: Its settings by name.
        commands: Its commands by name.
        circuits: Its heating circuits, the first one first.
        circuit_modes: The value of each circuit mode.
        hot_water: Its hot water tank, or None while its settings are not known.
    """

    name: str
    settings: dict[str, Setting]
    commands: dict[str, Command] = field(default_factory=dict)
    circuits: tuple[Circuit, ...] = ()
    circuit_modes: dict[str, int] = field(default_factory=dict)
    hot_water: HotWater | None = None


CELSIUS = "°C"
PERCENT = "%"

_CIRCUIT_MODES = {"off": 0, "heating": 1, "heated_floor": 2, "pump_only": 3}
_MODE_OPTIONS = {value: name for name, value in _CIRCUIT_MODES.items()}

MODELS: dict[str, Model] = {
    "ecomax_810p_l_touch": Model(
        name="ecoMAX 810P-L TOUCH",
        settings={
            # How far below its target the boiler goes down to 50% and then to 30% of its power.
            "hysteresis_h2": Setting(9, CELSIUS),
            "hysteresis_h1": Setting(10, CELSIUS),
            # How far the boiler has to cool below its target before the burner starts again.
            "boiler_hysteresis": Setting(11, CELSIUS),
            "boiler_target": Setting(48, CELSIUS),
            "boiler_target_min": Setting(49, CELSIUS),
            "boiler_target_max": Setting(50, CELSIUS),
            "hot_water_target": Setting(51, CELSIUS),
            "hot_water_target_min": Setting(52, CELSIUS),
            "hot_water_target_max": Setting(53, CELSIUS),
            "hot_water_mode": Setting(54, options={0: "off", 1: "priority", 2: "no_priority"}),
            "hot_water_hysteresis": Setting(55, CELSIUS),
            # What feeds the hot water tank. With the boiler the hot water pump runs as soon as the
            # boiler is warm, with the buffer it waits for a buffer warm enough for the tank.
            "hot_water_source": Setting(57, options={0: "boiler", 1: "buffer"}),
            # In summer the circuits stop and the boiler heats only hot water.
            "season": Setting(58, options={0: "winter", 1: "summer"}),
            "circuit_1_target": Setting(66, CELSIUS),
            "circuit_2_target": Setting(67, CELSIUS),
            "circuit_3_target": Setting(68, CELSIUS),
            "circuit_4_target": Setting(69, CELSIUS),
            "circuit_1_mode": Setting(90, options=_MODE_OPTIONS),
            "circuit_2_mode": Setting(91, options=_MODE_OPTIONS),
            "circuit_3_mode": Setting(92, options=_MODE_OPTIONS),
            "circuit_4_mode": Setting(93, options=_MODE_OPTIONS),
            "buffer": Setting(139, options={0: "off", 1: "on"}),
            "buffer_load_start": Setting(140, CELSIUS),
            "buffer_load_stop": Setting(141, CELSIUS),
            "low_fuel_alarm": Setting(142, PERCENT),
            "heat_source": Setting(179, options={0: "pellet_burner", 1: "reserve_boiler"}),
        },
        # Setting 143 also starts and ends the calibration of the fuel level (0 and 1), which is
        # why it is offered as a command with one value and not as a setting.
        commands={"fuel_level_full": Command(143, 3)},
        circuits=tuple(Circuit(f"circuit_{n}_target", f"circuit_{n}_mode") for n in range(1, 5)),
        circuit_modes=_CIRCUIT_MODES,
        hot_water=HotWater("hot_water_target", "hot_water_mode"),
    ),
}
