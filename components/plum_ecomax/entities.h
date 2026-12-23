#pragma once
/// The entities. Each one looks at the controller's state and publishes when its own part has changed.

#include <cmath>
#include <vector>

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/button/button.h"
#include "esphome/components/climate/climate.h"
#include "esphome/components/number/number.h"
#include "esphome/components/select/select.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/water_heater/water_heater.h"
#include "esphome/core/helpers.h"
#include "plum_ecomax.h"

namespace esphome::plum_ecomax {

enum class Reading : uint8_t {
  TEMPERATURE,          // by its number
  CIRCUIT_TEMPERATURE,  // of a circuit, counted from 0
  CIRCUIT_TARGET,
  SETTING,  // by its number
  BOILER_TARGET,
  HOT_WATER_TARGET,
  FUEL_LEVEL,
  FAN_POWER,
  BOILER_LOAD,
  BOILER_POWER,
  FUEL_CONSUMPTION,
  OXYGEN,
  FRAME_ERRORS,
  FAILED_CHANGES,
  REPEATED_CHANGES,
  UNANSWERED,
  LATE_TURNS,
};

class ReadingSensor : public sensor::Sensor, public Entity {
 public:
  void set_reading(Reading reading, uint8_t index) {
    this->reading_ = reading;
    this->index_ = index;
  }
  void refresh(const Controller &controller, bool periodic) override;

 protected:
  float read_(const Controller &controller) const;

  Reading reading_{};
  uint8_t index_{0};
  float shown_{NAN};  // rounded as it is shown, and before any filters
};

enum class Flag : uint8_t {
  OUTPUT,        // by its number
  CIRCUIT_PUMP,  // of a circuit, counted from 0
  ALERT,
  CONNECTED,
};

class FlagSensor : public binary_sensor::BinarySensor, public Entity {
 public:
  void set_flag(Flag flag, uint8_t index) {
    this->flag_ = flag;
    this->index_ = index;
  }
  void refresh(const Controller &controller, bool periodic) override;

 protected:
  Flag flag_{};
  uint8_t index_{0};
};

enum class Text : uint8_t {
  STATE,
  PANEL_CHANGE,
  CONTROLLER_VERSION,
  PANEL_VERSION,
};

class TextReading : public text_sensor::TextSensor, public Entity {
 public:
  void set_text(Text text) { this->text_ = text; }
  void refresh(const Controller &controller, bool periodic) override;

 protected:
  Text text_{};
};

/// An entity that shows and changes one setting. While the setting is not known, neither is its state.
class SettingEntity : public Entity, public Parented<PlumEcomax> {
 public:
  void set_setting(uint8_t setting) { this->setting_ = setting; }
  void refresh(const Controller &controller, bool periodic) override;
  void settled(const Controller &controller, uint8_t setting) override;

 protected:
  /// Show the value, or that there is none when `setting` is nullptr.
  virtual void show_(const Setting *setting) = 0;

  uint8_t setting_{0};
  int shown_{-2};  // -1 while shown as unknown
};

class SettingNumber : public number::Number, public SettingEntity {
 protected:
  void control(float value) override;
  void show_(const Setting *setting) override;
};

class SettingSelect : public select::Select, public SettingEntity {
 public:
  void set_values(std::vector<uint8_t> values) { this->values_ = std::move(values); }

 protected:
  void control(size_t index) override;
  void show_(const Setting *setting) override;

  std::vector<uint8_t> values_;  // of the options, in their order
};

class SettingSwitch : public switch_::Switch, public SettingEntity {
 public:
  void set_values(uint8_t on, uint8_t off) {
    this->on_ = on;
    this->off_ = off;
  }

 protected:
  void write_state(bool state) override;
  void show_(const Setting *setting) override;

  uint8_t on_{1};
  uint8_t off_{0};
};

class CommandButton : public button::Button, public Parented<PlumEcomax> {
 public:
  void set_command(uint8_t setting, uint8_t value) {
    this->setting_ = setting;
    this->value_ = value;
  }

 protected:
  void press_action() override { this->parent_->command(this->setting_, this->value_); }

  uint8_t setting_{0};
  uint8_t value_{0};
};

/// A heating circuit: its water, the temperature asked of it, and whether it is on.
class CircuitClimate : public climate::Climate, public Entity, public Parented<PlumEcomax> {
 public:
  void set_circuit(uint8_t circuit) { this->circuit_ = circuit; }
  void set_settings(uint8_t target, uint8_t mode) {
    this->target_setting_ = target;
    this->mode_setting_ = mode;
  }
  void set_modes(uint8_t off, uint8_t on) {
    this->off_ = off;
    this->on_ = on;
  }
  void refresh(const Controller &controller, bool periodic) override;
  void settled(const Controller &controller, uint8_t setting) override;

 protected:
  climate::ClimateTraits traits() override;
  void control(const climate::ClimateCall &call) override;
  bool read_(const Controller &controller);

  uint8_t circuit_{0};
  uint8_t target_setting_{0};
  uint8_t mode_setting_{0};
  uint8_t off_{0};
  uint8_t on_{2};
  bool shown_{false};
  float shown_temperature_{NAN};
};

/// The hot water tank: its temperature, the temperature asked of it, and how it is heated.
class HotWater : public water_heater::WaterHeater, public Entity, public Parented<PlumEcomax> {
 public:
  void set_settings(uint8_t target, uint8_t mode) {
    this->target_setting_ = target;
    this->mode_setting_ = mode;
  }
  /// The values of the controller's setting for off, for hot water first, and for hot water beside the heating.
  void set_modes(uint8_t off, uint8_t priority, uint8_t no_priority) {
    this->off_ = off;
    this->priority_ = priority;
    this->no_priority_ = no_priority;
  }
  void refresh(const Controller &controller, bool periodic) override;
  void settled(const Controller &controller, uint8_t setting) override;
  water_heater::WaterHeaterCallInternal make_call() override { return water_heater::WaterHeaterCallInternal(this); }

 protected:
  water_heater::WaterHeaterTraits traits() override;
  void control(const water_heater::WaterHeaterCall &call) override;
  bool read_(const Controller &controller);

  uint8_t target_setting_{0};
  uint8_t mode_setting_{0};
  uint8_t off_{0};
  uint8_t priority_{1};
  uint8_t no_priority_{2};
  bool shown_{false};
  float shown_temperature_{NAN};
};

}  // namespace esphome::plum_ecomax
