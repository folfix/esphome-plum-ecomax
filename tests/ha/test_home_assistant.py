"""The gateway as a whole, between a simulated controller and a real Home Assistant.

Checked here is what Home Assistant makes of the gateway: which entities it gets and what they
show, that a change asked for in Home Assistant arrives at the controller, and that Home Assistant
goes on working when the controller or the gateway goes away. The tests run in the order they are
written in, on one Home Assistant.
"""

from __future__ import annotations

import time

from conftest import House, wait_for

TEMPERATURE = {"unit_of_measurement": "°C", "device_class": "temperature"}
MEASURED = {**TEMPERATURE, "state_class": "measurement"}


def test_readings_arrive(house: House) -> None:
    house.expect("sensor.test_boiler_boiler_temperature", 65.5, timeout=180, **MEASURED)
    house.expect("sensor.test_boiler_hot_water_temperature", 55.0, **MEASURED)
    house.expect("sensor.test_boiler_circuit_2_temperature", 30.1, **MEASURED)
    house.expect("sensor.test_boiler_circuit_2_target_now", 30, **MEASURED)
    house.expect("sensor.test_boiler_boiler_target_now", 75, **MEASURED)
    house.expect("sensor.test_boiler_fuel", 100, unit_of_measurement="%")
    house.expect("sensor.test_boiler_fan_power", 90, unit_of_measurement="%")
    house.expect("sensor.test_boiler_setting_13", 10)
    # The controller has no outdoor sensor, and Home Assistant does not make up a value for it.
    house.expect("sensor.test_boiler_outdoor_temperature", "unknown")
    house.expect("sensor.test_boiler_state", "working")
    house.expect("sensor.test_boiler_controller_version", "10.40.186.R5")
    house.expect("binary_sensor.test_boiler_controller", "on", device_class="connectivity")
    house.expect("binary_sensor.test_boiler_alert", "off", device_class="problem")
    house.expect("binary_sensor.test_boiler_fan", "on", device_class="running")
    house.expect("binary_sensor.test_boiler_hot_water_pump", "off", device_class="running")
    house.expect("binary_sensor.test_boiler_circuit_2_pump", "on", device_class="running")


def test_settings_are_shown(house: House) -> None:
    house.expect("number.test_boiler_boiler_target", 75, min=65, max=88, step=1, **TEMPERATURE)
    house.expect("number.test_boiler_circuit_4_target", 30, min=20, max=50, **TEMPERATURE)
    house.expect("number.test_boiler_low_fuel_alarm", 15, unit_of_measurement="%")
    source = house.expect("select.test_boiler_heat_source", "Pellet burner")
    assert source["attributes"]["options"] == ["Pellet burner", "Reserve boiler"]
    mode = house.expect("select.test_boiler_circuit_2_mode", "heated_floor")
    assert mode["attributes"]["options"] == ["off", "heating", "heated_floor", "pump_only"]
    house.expect("select.test_boiler_season", "Winter")
    house.expect("switch.test_boiler_buffer", "on")
    assert house.assistant.entity("button.test_boiler_hopper_filled_up") is not None


def test_a_circuit_is_a_thermostat(house: House) -> None:
    circuit = house.expect(
        "climate.test_boiler_circuit_1",
        "heat",
        current_temperature=29.0,
        temperature=28,
        hvac_action="heating",
        min_temp=20,
        max_temp=50,
    )
    assert sorted(circuit["attributes"]["hvac_modes"]) == ["heat", "off"]
    house.assistant.call("climate.set_temperature", "climate.test_boiler_circuit_1", temperature=31)
    wait_for("circuit 1 at 31", lambda: house.controller.value(66) == 31)
    house.expect("climate.test_boiler_circuit_1", "heat", temperature=31)
    house.assistant.call("climate.set_hvac_mode", "climate.test_boiler_circuit_1", hvac_mode="off")
    wait_for("circuit 1 off", lambda: house.controller.value(90) == 0)
    house.expect("climate.test_boiler_circuit_1", "off", hvac_action="off")
    house.assistant.call("climate.set_hvac_mode", "climate.test_boiler_circuit_1", hvac_mode="heat")
    # It comes back as a floor, never as radiators.
    wait_for("circuit 1 on", lambda: house.controller.value(90) == 2)
    house.expect("climate.test_boiler_circuit_1", "heat")


def test_hot_water_is_a_water_heater(house: House) -> None:
    tank = house.expect(
        "water_heater.test_boiler_hot_water",
        "eco",
        current_temperature=55.0,
        temperature=56,
        min_temp=35,
        max_temp=70,
    )
    assert sorted(tank["attributes"]["operation_list"]) == ["eco", "off", "performance"]
    tank_id = "water_heater.test_boiler_hot_water"
    house.assistant.call("water_heater.set_temperature", tank_id, temperature=50)
    wait_for("hot water at 50", lambda: house.controller.value(51) == 50)
    house.expect(tank_id, "eco", temperature=50)
    house.assistant.call("water_heater.set_operation_mode", tank_id, operation_mode="performance")
    wait_for("hot water first", lambda: house.controller.value(54) == 1)
    house.expect(tank_id, "performance")
    house.assistant.call("water_heater.set_operation_mode", tank_id, operation_mode="off")
    wait_for("hot water off", lambda: house.controller.value(54) == 0)
    house.expect(tank_id, "off")


def test_a_switch_is_on_for_every_value_but_its_off_value(house: House) -> None:
    tank_id = "water_heater.test_boiler_hot_water"
    switch_id = "switch.test_boiler_hot_water_heating"
    house.assistant.call("water_heater.set_operation_mode", tank_id, operation_mode="off")
    wait_for("hot water off", lambda: house.controller.value(54) == 0)
    house.expect(switch_id, "off")
    house.assistant.call("water_heater.set_operation_mode", tank_id, operation_mode="performance")
    wait_for("hot water first", lambda: house.controller.value(54) == 1)
    house.expect(switch_id, "on")
    house.assistant.call("switch.turn_off", switch_id)
    wait_for("hot water off again", lambda: house.controller.value(54) == 0)
    house.expect(switch_id, "off")
    house.expect(tank_id, "off")
    house.assistant.call("switch.turn_on", switch_id)
    wait_for("hot water beside the heating", lambda: house.controller.value(54) == 2)
    house.expect(switch_id, "on")
    house.expect(tank_id, "eco")


def test_a_change_reaches_the_controller(house: House) -> None:
    house.assistant.call("number.set_value", "number.test_boiler_boiler_target", value=76)
    wait_for("the boiler target at 76", lambda: house.controller.value(48) == 76)
    house.expect("number.test_boiler_boiler_target", 76)
    option = "Reserve boiler"
    house.assistant.call("select.select_option", "select.test_boiler_heat_source", option=option)
    wait_for("the reserve boiler", lambda: house.controller.value(179) == 1)
    house.expect("select.test_boiler_heat_source", option)
    house.assistant.call("switch.turn_off", "switch.test_boiler_buffer")
    wait_for("the buffer off", lambda: house.controller.value(139) == 0)
    house.expect("switch.test_boiler_buffer", "off")
    house.assistant.call("switch.turn_on", "switch.test_boiler_buffer")
    wait_for("the buffer on", lambda: house.controller.value(139) == 1)
    house.expect("switch.test_boiler_buffer", "on")


def test_what_the_controller_would_refuse_is_not_sent(house: House) -> None:
    # Home Assistant is offered up to 50 here, and the controller allows 38.
    writes = len(house.controller.writes)
    house.assistant.call("number.set_value", "number.test_boiler_circuit_4_target", value=45)
    time.sleep(3)
    assert house.controller.value(69) == 30
    assert len(house.controller.writes) == writes
    house.expect("number.test_boiler_circuit_4_target", 30)


def test_the_hopper_is_full(house: House) -> None:
    house.controller.fuel_level = 60
    house.expect("sensor.test_boiler_fuel", 60)
    house.assistant.call("button.press", "button.test_boiler_hopper_filled_up")
    wait_for("the fuel level at 100", lambda: house.controller.fuel_level == 100)
    house.expect("sensor.test_boiler_fuel", 100)
    # The command is not a value of the setting, which reads as before.
    assert (143, 3) in house.controller.writes
    assert house.controller.value(143) == 2


def test_a_change_on_the_panel_shows(house: House) -> None:
    house.controller.panel_change(142, 20)
    house.expect("number.test_boiler_low_fuel_alarm", 20)
    house.expect("sensor.test_boiler_last_change_on_the_panel", "142=20")


def test_a_state_with_a_number_of_its_own_has_its_name(house: House) -> None:
    # The ecoMAX 810P-L TOUCH stabilizes in state 12, where other controllers say 1.
    house.controller.state = 12
    house.expect("sensor.test_boiler_state", "stabilization")
    house.controller.state = 13
    house.expect("sensor.test_boiler_state", "state 13")
    house.controller.state = 3
    house.expect("sensor.test_boiler_state", "working")


def test_a_lost_request_is_made_again(house: House) -> None:
    house.controller.lose = 1
    house.assistant.call("number.set_value", "number.test_boiler_boiler_target", value=77)
    wait_for("the boiler target at 77", lambda: house.controller.value(48) == 77)
    house.expect("number.test_boiler_boiler_target", 77)

    def unanswered() -> bool:
        return float(house.assistant.entity("sensor.test_boiler_unanswered_requests")["state"]) >= 1

    wait_for("the count of unanswered requests", unanswered)


def test_readings_that_stop_are_not_shown(house: House) -> None:
    introductions = house.controller.introductions
    house.controller.readings = False
    house.expect("sensor.test_boiler_boiler_temperature", "unknown", timeout=40)
    house.expect("sensor.test_boiler_state", "unknown")
    # The controller is still there, and so are its settings.
    house.expect("binary_sensor.test_boiler_controller", "on")
    house.expect("number.test_boiler_boiler_target", 77)
    wait_for("another introduction", lambda: house.controller.introductions > introductions)
    house.controller.readings = True
    house.expect("sensor.test_boiler_boiler_temperature", 65.5)
    house.expect("sensor.test_boiler_state", "working")


def test_a_silent_controller_is_shown_as_gone(house: House) -> None:
    house.controller.silent = True
    house.expect("binary_sensor.test_boiler_controller", "off", timeout=40)
    house.expect("sensor.test_boiler_boiler_temperature", "unknown")
    house.expect("number.test_boiler_boiler_target", "unknown")
    house.expect("sensor.test_boiler_state", "offline")
    # Nothing is kept for later: a change asked for now must not arrive when the controller is back.
    writes = len(house.controller.writes)
    house.assistant.call("switch.turn_off", "switch.test_boiler_buffer")
    house.controller.silent = False
    house.expect("binary_sensor.test_boiler_controller", "on")
    house.expect("sensor.test_boiler_boiler_temperature", 65.5)
    house.expect("number.test_boiler_boiler_target", 77)
    time.sleep(3)
    assert len(house.controller.writes) == writes
    assert house.controller.value(139) == 1


# What a Home Assistant without a camera library and without ffmpeg complains about. Its ESPHome
# integration loads both, and neither has anything to do with the gateway.
NOT_OURS = ("[haffmpeg.core]", "[homeassistant.components.camera.img_util]")


def errors(log: str) -> list[str]:
    return [
        line
        for line in log.splitlines()
        if " ERROR " in line and not any(logger in line for logger in NOT_OURS)
    ]


def test_the_log_is_clean(house: House) -> None:
    log = house.assistant.log()
    warnings = [
        line
        for line in log.splitlines()
        if " WARNING " in line and ("esphome" in line.lower() or "test_boiler" in line)
    ]
    assert not errors(log) and not warnings, "\n".join((errors(log) + warnings)[:40])


def test_home_assistant_survives_the_gateway(house: House) -> None:
    # The gateway ends while frames are on their way, as a board does that is restarted. Home
    # Assistant has to answer all the time, show that the readings are gone, and take them up again.
    for _ in range(3):
        house.gateway.kill()
        for _ in range(5):
            started = time.monotonic()
            house.assistant.request("GET", "/api/", timeout=5)
            assert time.monotonic() - started < 2
            time.sleep(1)
        house.expect("sensor.test_boiler_boiler_temperature", "unavailable", timeout=120)
        house.gateway.start()
        house.expect("sensor.test_boiler_boiler_temperature", 65.5, timeout=300)
    house.expect("number.test_boiler_boiler_target", 77)


def test_the_gateway_kept_to_its_turns(house: House) -> None:
    # Whatever happened above, the gateway never talked while the floor was somebody else's.
    assert house.controller.violations == []
    assert house.controller.polls_answered > 20
    assert not errors(house.assistant.log()), "\n".join(errors(house.assistant.log())[:40])
