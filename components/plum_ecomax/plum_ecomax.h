#pragma once
/// The gateway as an ESPHome component: bytes in from the UART, states out to the entities.

#include <vector>

#include "controller.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/automation.h"
#include "esphome/core/component.h"

namespace esphome::plum_ecomax {

using namespace ::ecomax;  // the protocol core

/// Something in Home Assistant that shows, or changes, something of the controller's.
class Entity {
 public:
  virtual ~Entity() = default;
  /// Show what has changed. Readings that move all the time wait for a `periodic` call.
  virtual void refresh(const Controller &controller, bool periodic) = 0;
  /// A change of this setting has succeeded or failed: show the value the controller has.
  virtual void settled(const Controller &controller, uint8_t setting) {}
};

class PlumEcomax : public Component, public uart::UARTDevice {
 public:
  explicit PlumEcomax(Mode mode) : controller_(mode) {}

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_update_interval(uint32_t interval) { this->update_interval_ = interval; }
  void add_entity(Entity *entity) { this->entities_.push_back(entity); }
  Trigger<uint8_t, uint8_t> *get_change_failed_trigger() { return &this->change_failed_; }

  /// Take bytes that something else has read from the bus, for listening beside another gateway.
  void feed(const std::vector<uint8_t> &bytes);

  void change(uint8_t setting, uint8_t value);
  void command(uint8_t setting, uint8_t value);
  const Controller &controller() const { return this->controller_; }

 protected:
  void refresh_();
  void update_network_();
  void report_(Refusal refusal, uint8_t setting, uint8_t value);

  Controller controller_;
  std::vector<Entity *> entities_;
  std::vector<uint8_t> buffer_;
  Trigger<uint8_t, uint8_t> change_failed_;
  uint32_t update_interval_{10000};
  uint32_t updated_{0};
  uint32_t looped_{0};
  bool looping_{false};
  uint32_t revision_{0};
};

}  // namespace esphome::plum_ecomax
