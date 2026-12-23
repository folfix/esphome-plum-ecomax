#pragma once
/// What the frames say: the readings, the counters of the settings and the settings themselves.
/// The layout of the readings follows PyPlumIO by Denis Paavilainen (MIT license, see NOTICE).

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>

#include "protocol.h"

namespace ecomax {

/// Temperatures of the sensor data message, in the order of their numbers in it.
enum class Temperature : uint8_t {
  BOILER,
  FEEDER,
  HOT_WATER,
  OUTDOOR,
  RETURN,
  EXHAUST,
  FLAME,
  BUFFER_TOP,
  BUFFER_BOTTOM,
  SOLAR_TOP,
  SOLAR_BOTTOM,
  FIREPLACE,
  TOTAL_GAIN,
  HYDRAULIC_COUPLER,
  EXCHANGER,
  AIR_IN,
  AIR_OUT,
  COUNT,
};

/// Outputs of the controller, in the order of their bits.
enum class Output : uint8_t {
  FAN,
  FEEDER,
  BOILER_PUMP,
  HOT_WATER_PUMP,
  CIRCULATION_PUMP,
  LIGHTER,
  ALARM,
  RESERVE_BOILER,
  EXHAUST_FAN,
  FEEDER_2,
  OUTER_FEEDER,
  SOLAR_PUMP,
  FIREPLACE_PUMP,
  GCZ_CONTACT,
  BLOW_FAN_1,
  BLOW_FAN_2,
  COUNT,
};

constexpr size_t MAX_CIRCUITS = 8;

struct Circuit {
  float temperature{NAN};  // NAN while the circuit has no sensor
  uint8_t target{0};
  bool pump{false};
};

/// The counters the controller announces: when one changes, so has what the frame of that type returns.
using Versions = std::map<uint8_t, uint16_t>;

/// One sensor data message. A reading the controller does not have is NAN.
struct SensorData {
  Versions versions;
  uint8_t state{0};
  uint32_t outputs{0};
  std::array<float, static_cast<size_t>(Temperature::COUNT)> temperatures{};
  uint8_t boiler_target{0};
  uint8_t hot_water_target{0};
  uint8_t alerts{0};
  float fuel_level{NAN};
  float fan_power{NAN};
  float boiler_load{NAN};
  float boiler_power{NAN};
  float fuel_consumption{NAN};
  float oxygen{NAN};
  std::string controller_version;
  std::string panel_version;
  std::array<Circuit, MAX_CIRCUITS> circuits{};

  float temperature(Temperature which) const { return this->temperatures[static_cast<size_t>(which)]; }
  bool output(Output which) const { return (this->outputs >> static_cast<uint8_t>(which)) & 1; }
};

/// Decode a sensor data message. Returns false, and leaves `data` alone, when it is cut short.
bool decode_sensor_data(const Bytes &payload, SensorData &data);

/// The name of a state of the controller, the one PyPlumIO gives it, or nullptr for a number nobody has named yet.
const char *state_name(uint8_t state);

/// Decode the counters at the beginning of a regulator data message.
bool decode_regulator_versions(const Bytes &payload, Versions &versions);

struct Setting {
  uint8_t value{0};
  uint8_t min{0};
  uint8_t max{0};

  bool allows(uint8_t value) const { return value >= this->min && value <= this->max; }
  bool operator==(const Setting &other) const {
    return this->value == other.value && this->min == other.min && this->max == other.max;
  }
};

/// Settings by their number in the controller's table.
using Settings = std::map<uint8_t, Setting>;

/// Decode an answer with settings. Entries the controller does not use are left out.
bool decode_settings(const Bytes &payload, Settings &settings);

/// What the gateway tells the controller about its network. The panel shows it.
struct NetworkInfo {
  std::array<uint8_t, 4> ip{};
  std::array<uint8_t, 4> netmask{};
  std::array<uint8_t, 4> gateway{};
  uint8_t signal_percent{0};
};

Bytes encode_network_info(const NetworkInfo &info);
Bytes encode_program_version();

}  // namespace ecomax
