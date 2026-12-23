#include "plum_ecomax.h"

#include <algorithm>
#include <cstdio>

#include "esphome/components/network/util.h"
#include "esphome/core/defines.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif

namespace esphome::plum_ecomax {

static const char *const TAG = "plum_ecomax";

void PlumEcomax::setup() {
  this->controller_.on_send([this](const Bytes &bytes) { this->write_array(bytes); });
  this->controller_.on_changed([](uint8_t setting, uint8_t before, uint8_t after) {
    ESP_LOGI(TAG, "Setting %u has changed from %u to %u", setting, before, after);
  });
  this->controller_.on_finished([this](uint8_t setting, uint8_t value, bool success) {
    if (success) {
      ESP_LOGI(TAG, "The controller has taken %u for setting %u", value, setting);
    } else {
      ESP_LOGW(TAG, "The controller did not take %u for setting %u", value, setting);
      this->change_failed_.trigger(setting, value);
    }
    for (auto *entity : this->entities_)
      entity->settled(this->controller_, setting);
  });
  this->update_network_();
}

void PlumEcomax::loop() {
  // What is read now has arrived since the last time around. After a long time around, for example
  // while something else kept the board busy, the controller is told that the bytes may be old.
  // The very first bytes may have waited in the UART's buffer since the board started.
  const uint32_t now = millis();
  const uint32_t age = this->looping_ ? now - this->looped_ : UINT32_MAX;
  this->looped_ = now;
  this->looping_ = true;
  if (this->parent_ != nullptr) {
    const size_t available = this->available();
    if (available > 0) {
      this->buffer_.resize(available);
      if (this->read_array(this->buffer_.data(), available))
        this->controller_.receive(this->buffer_.data(), available, now, age);
    }
  }
  this->controller_.tick(now);
  this->refresh_();
}

void PlumEcomax::feed(const std::vector<uint8_t> &bytes) {
  // Whoever has read these bytes may have kept them for a while, so they are never fresh.
  this->controller_.receive(bytes.data(), bytes.size(), millis(), UINT32_MAX);
}

void PlumEcomax::refresh_() {
  const uint32_t now = millis();
  const bool periodic = now - this->updated_ >= this->update_interval_;
  if (periodic) {
    this->updated_ = now;
    this->update_network_();
  }
  if (!periodic && this->revision_ == this->controller_.revision())
    return;
  this->revision_ = this->controller_.revision();
  for (auto *entity : this->entities_)
    entity->refresh(this->controller_, periodic);
}

void PlumEcomax::update_network_() {
  NetworkInfo info;
  for (const auto &address : network::get_ip_addresses()) {
    if (!address.is_ip4())
      continue;
    // Read from its text, which every platform has. An address of zeros is one that is not set.
    char text[network::IP_ADDRESS_BUFFER_SIZE];
    address.str_to(text);
    unsigned part[4];
    if (std::sscanf(text, "%u.%u.%u.%u", &part[0], &part[1], &part[2], &part[3]) != 4 ||
        (part[0] | part[1] | part[2] | part[3]) == 0)
      continue;
    for (size_t i = 0; i < 4; i++)
      info.ip[i] = part[i];
    break;
  }
#ifdef USE_WIFI
  // -50 dBm and better is as good as it gets, and -100 dBm is nothing.
  if (wifi::global_wifi_component != nullptr)
    info.signal_percent = std::clamp(2 * (wifi::global_wifi_component->wifi_rssi() + 100), 0, 100);
#endif
  this->controller_.set_network(info);
}

void PlumEcomax::change(uint8_t setting, uint8_t value) {
  this->report_(this->controller_.change(setting, value, millis()), setting, value);
}

void PlumEcomax::command(uint8_t setting, uint8_t value) {
  this->report_(this->controller_.command(setting, value, millis()), setting, value);
}

void PlumEcomax::report_(Refusal refusal, uint8_t setting, uint8_t value) {
  const char *why = nullptr;
  switch (refusal) {
    case Refusal::NONE:
      ESP_LOGD(TAG, "Setting %u to %u", setting, value);
      return;
    case Refusal::MODE:
      why = "the gateway may only read";
      break;
    case Refusal::OFFLINE:
      why = "the controller is not heard";
      break;
    case Refusal::NOT_READ:
      why = "the setting has not been read from the controller";
      break;
    case Refusal::OUT_OF_RANGE:
      why = "the controller does not allow this value";
      break;
  }
  ESP_LOGW(TAG, "Setting %u was not changed to %u: %s", setting, value, why);
  this->change_failed_.trigger(setting, value);
  for (auto *entity : this->entities_)
    entity->settled(this->controller_, setting);
}

void PlumEcomax::dump_config() {
  static const char *const MODES[] = {"listen", "read only", "read and write"};
  ESP_LOGCONFIG(TAG,
                "Plum ecoMAX gateway:\n"
                "  Mode: %s\n"
                "  Entities: %u",
                MODES[static_cast<uint8_t>(this->controller_.mode())], static_cast<unsigned>(this->entities_.size()));
}

}  // namespace esphome::plum_ecomax
