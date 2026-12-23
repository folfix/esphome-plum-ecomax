#include "entities.h"

#include <cmath>

#include "esphome/core/log.h"

namespace esphome::plum_ecomax {

static const char *const TAG = "plum_ecomax.entity";

namespace {
// The controller's states by their number, under the names PyPlumIO gives them.
const char *const STATES[] = {"off",     "stabilization", "kindling", "working", "supervision", "paused",
                              "standby", "burning_off",   "alert",    "manual",  "unsealing",   "other"};
constexpr uint8_t STATE_ALERT = 8;

bool same(float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); }

/// Round to the decimals that are shown, so that a change nobody would see is not sent.
float rounded(float value, int8_t decimals) {
  if (std::isnan(value) || decimals < 0 || decimals > 6)
    return value;
  const float scale = std::pow(10.0f, static_cast<float>(decimals));
  return std::round(value * scale) / scale;
}
}  // namespace

float ReadingSensor::read_(const Controller &controller) const {
  switch (this->reading_) {
    case Reading::FRAME_ERRORS:
      return controller.frame_errors();
    case Reading::FAILED_CHANGES:
      return controller.failed_changes();
    case Reading::REPEATED_CHANGES:
      return controller.repeated_changes();
    case Reading::UNANSWERED:
      return controller.unanswered();
    case Reading::LATE_TURNS:
      return controller.late_turns();
    case Reading::SETTING: {
      const Setting *setting = controller.setting(this->index_);
      return setting == nullptr ? NAN : setting->value;
    }
    default:
      break;
  }
  if (!controller.has_data())
    return NAN;
  const SensorData &data = controller.data();
  switch (this->reading_) {
    case Reading::TEMPERATURE:
      return data.temperature(static_cast<Temperature>(this->index_));
    case Reading::CIRCUIT_TEMPERATURE:
      return data.circuits[this->index_].temperature;
    case Reading::CIRCUIT_TARGET:
      return data.circuits[this->index_].target;
    case Reading::BOILER_TARGET:
      return data.boiler_target;
    case Reading::HOT_WATER_TARGET:
      return data.hot_water_target;
    case Reading::FUEL_LEVEL:
      return data.fuel_level;
    case Reading::FAN_POWER:
      return data.fan_power;
    case Reading::BOILER_LOAD:
      return data.boiler_load;
    case Reading::BOILER_POWER:
      return data.boiler_power;
    case Reading::FUEL_CONSUMPTION:
      return data.fuel_consumption;
    case Reading::OXYGEN:
      return data.oxygen;
    default:
      return NAN;
  }
}

void ReadingSensor::refresh(const Controller &controller, bool periodic) {
  const float value = rounded(this->read_(controller), this->get_accuracy_decimals());
  // Between the periods only a reading that appears or disappears is worth a message.
  if (!periodic && std::isnan(value) == std::isnan(this->shown_))
    return;
  if (this->has_state() && same(value, this->shown_))
    return;
  this->shown_ = value;
  this->publish_state(value);
}

void FlagSensor::refresh(const Controller &controller, bool periodic) {
  if (this->flag_ == Flag::CONNECTED) {
    this->publish_state(controller.online());
    return;
  }
  if (!controller.has_data()) {
    this->invalidate_state();
    return;
  }
  const SensorData &data = controller.data();
  switch (this->flag_) {
    case Flag::OUTPUT:
      this->publish_state(data.output(static_cast<Output>(this->index_)));
      break;
    case Flag::CIRCUIT_PUMP:
      this->publish_state(data.circuits[this->index_].pump);
      break;
    case Flag::ALERT:
      this->publish_state(data.alerts > 0 || data.state == STATE_ALERT);
      break;
    default:
      break;
  }
}

void TextReading::refresh(const Controller &controller, bool periodic) {
  std::string value;
  if (this->text_ == Text::PANEL_CHANGE) {
    value = controller.panel_change();
  } else if (controller.has_data()) {
    const SensorData &data = controller.data();
    switch (this->text_) {
      case Text::STATE:
        value = data.state < std::size(STATES) ? STATES[data.state] : "state " + std::to_string(data.state);
        break;
      case Text::CONTROLLER_VERSION:
        value = data.controller_version;
        break;
      case Text::PANEL_VERSION:
        value = data.panel_version;
        break;
      default:
        break;
    }
  } else if (this->text_ == Text::STATE) {
    // A text sensor cannot be shown as unknown, so the state says in words what is wrong: the
    // controller is not heard at all, or it is heard but does not send its readings.
    value = controller.online() ? "unknown" : "offline";
  }
  if (!value.empty() && (!this->has_state() || value != this->get_raw_state()))
    this->publish_state(value);
}

void SettingEntity::refresh(const Controller &controller, bool periodic) {
  const Setting *setting = controller.setting(this->setting_);
  const int value = setting == nullptr ? -1 : setting->value;
  if (value == this->shown_)
    return;
  this->shown_ = value;
  this->show_(setting);
}

void SettingEntity::settled(const Controller &controller, uint8_t setting) {
  // Home Assistant shows the wish for a moment, so the truth is repeated even when it has not changed.
  if (setting == this->setting_)
    this->show_(controller.setting(setting));
}

void SettingNumber::control(float value) {
  if (std::isnan(value) || value < 0 || value > 255)
    return;
  this->parent_->change(this->setting_, static_cast<uint8_t>(std::lround(value)));
}

void SettingNumber::show_(const Setting *setting) { this->publish_state(setting == nullptr ? NAN : setting->value); }

void SettingSelect::control(size_t index) {
  if (index < this->values_.size())
    this->parent_->change(this->setting_, this->values_[index]);
}

void SettingSelect::show_(const Setting *setting) {
  if (setting == nullptr)
    return;
  for (size_t index = 0; index < this->values_.size(); index++) {
    if (this->values_[index] == setting->value) {
      this->publish_state(index);
      return;
    }
  }
  ESP_LOGW(TAG, "'%s': no option for the value %u", LOG_STR_ARG(this->get_log_name()), setting->value);
}

void SettingSwitch::write_state(bool state) { this->parent_->change(this->setting_, state ? this->on_ : this->off_); }

void SettingSwitch::show_(const Setting *setting) {
  if (setting != nullptr)
    this->publish_state(setting->value == this->on_);
}

climate::ClimateTraits CircuitClimate::traits() {
  climate::ClimateTraits traits;
  traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE | climate::CLIMATE_SUPPORTS_ACTION);
  traits.set_supported_modes({climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_HEAT});
  return traits;
}

bool CircuitClimate::read_(const Controller &controller) {
  const Setting *target = controller.setting(this->target_setting_);
  const Setting *mode = controller.setting(this->mode_setting_);
  if (target == nullptr || mode == nullptr || !controller.has_data())
    return false;
  const Circuit &circuit = controller.data().circuits[this->circuit_];
  this->current_temperature = rounded(circuit.temperature, 1);
  this->target_temperature = target->value;
  this->mode = mode->value == this->off_ ? climate::CLIMATE_MODE_OFF : climate::CLIMATE_MODE_HEAT;
  this->action = mode->value == this->off_ ? climate::CLIMATE_ACTION_OFF
                 : circuit.pump            ? climate::CLIMATE_ACTION_HEATING
                                           : climate::CLIMATE_ACTION_IDLE;
  return true;
}

void CircuitClimate::refresh(const Controller &controller, bool periodic) {
  const float target = this->target_temperature;
  const climate::ClimateMode mode = this->mode;
  const climate::ClimateAction action = this->action;
  // A climate cannot be shown as unknown, so nothing is said until everything is known.
  if (!this->read_(controller))
    return;
  const bool moved = periodic && !same(this->current_temperature, this->shown_temperature_);
  if (this->shown_ && !moved && target == this->target_temperature && mode == this->mode && action == this->action)
    return;
  this->shown_ = true;
  this->shown_temperature_ = this->current_temperature;
  this->publish_state();
}

void CircuitClimate::settled(const Controller &controller, uint8_t setting) {
  if ((setting == this->target_setting_ || setting == this->mode_setting_) && this->read_(controller))
    this->publish_state();
}

void CircuitClimate::control(const climate::ClimateCall &call) {
  if (call.get_mode().has_value())
    this->parent_->change(this->mode_setting_, *call.get_mode() == climate::CLIMATE_MODE_OFF ? this->off_ : this->on_);
  if (call.get_target_temperature().has_value()) {
    const float target = *call.get_target_temperature();
    if (!std::isnan(target) && target >= 0 && target <= 255)
      this->parent_->change(this->target_setting_, static_cast<uint8_t>(std::lround(target)));
  }
}

water_heater::WaterHeaterTraits HotWater::traits() {
  water_heater::WaterHeaterTraits traits;
  traits.add_feature_flags(water_heater::WATER_HEATER_SUPPORTS_CURRENT_TEMPERATURE |
                           water_heater::WATER_HEATER_SUPPORTS_TARGET_TEMPERATURE |
                           water_heater::WATER_HEATER_SUPPORTS_OPERATION_MODE);
  traits.set_supported_modes({water_heater::WATER_HEATER_MODE_OFF, water_heater::WATER_HEATER_MODE_ECO,
                              water_heater::WATER_HEATER_MODE_PERFORMANCE});
  // The controller's own limits, once they are known. `visual` in the configuration replaces them.
  const Setting *target = this->parent_->controller().setting(this->target_setting_);
  traits.set_min_temperature(target == nullptr ? 0 : target->min);
  traits.set_max_temperature(target == nullptr ? 100 : target->max);
  traits.set_target_temperature_step(1);
  return traits;
}

bool HotWater::read_(const Controller &controller) {
  const Setting *target = controller.setting(this->target_setting_);
  const Setting *mode = controller.setting(this->mode_setting_);
  if (target == nullptr || mode == nullptr || !controller.has_data())
    return false;
  this->set_current_temperature(rounded(controller.data().temperature(Temperature::HOT_WATER), 1));
  this->set_target_temperature_(target->value);
  // Hot water first is what Home Assistant calls performance, and beside the heating is eco.
  if (mode->value == this->off_) {
    this->set_mode_(water_heater::WATER_HEATER_MODE_OFF);
  } else if (mode->value == this->priority_) {
    this->set_mode_(water_heater::WATER_HEATER_MODE_PERFORMANCE);
  } else if (mode->value == this->no_priority_) {
    this->set_mode_(water_heater::WATER_HEATER_MODE_ECO);
  }
  return true;
}

void HotWater::refresh(const Controller &controller, bool periodic) {
  const float target = this->get_target_temperature();
  const water_heater::WaterHeaterMode mode = this->get_mode();
  if (!this->read_(controller))
    return;
  const bool moved = periodic && !same(this->get_current_temperature(), this->shown_temperature_);
  if (this->shown_ && !moved && same(target, this->get_target_temperature()) && mode == this->get_mode())
    return;
  this->shown_ = true;
  this->shown_temperature_ = this->get_current_temperature();
  this->publish_state();
}

void HotWater::settled(const Controller &controller, uint8_t setting) {
  if ((setting == this->target_setting_ || setting == this->mode_setting_) && this->read_(controller))
    this->publish_state();
}

void HotWater::control(const water_heater::WaterHeaterCall &call) {
  if (call.get_mode().has_value()) {
    switch (*call.get_mode()) {
      case water_heater::WATER_HEATER_MODE_OFF:
        this->parent_->change(this->mode_setting_, this->off_);
        break;
      case water_heater::WATER_HEATER_MODE_PERFORMANCE:
        this->parent_->change(this->mode_setting_, this->priority_);
        break;
      case water_heater::WATER_HEATER_MODE_ECO:
        this->parent_->change(this->mode_setting_, this->no_priority_);
        break;
      default:
        break;
    }
  }
  const float target = call.get_target_temperature();
  if (!std::isnan(target) && target >= 0 && target <= 255)
    this->parent_->change(this->target_setting_, static_cast<uint8_t>(std::lround(target)));
}

}  // namespace esphome::plum_ecomax
