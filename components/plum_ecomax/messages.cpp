#include "messages.h"

#include <cstring>

namespace ecomax {

namespace {
constexpr uint8_t NOTHING = 0xFF;     // a byte the controller has no value for
constexpr uint8_t FUEL_OFFSET = 101;  // some models count the fuel level from here

/// Reads a payload from the front. Reading past its end gives zeros and is remembered.
class Reader {
 public:
  explicit Reader(const Bytes &data, size_t at = 0) : data_(data), at_(at) {}

  bool ok() const { return this->ok_; }
  void skip(size_t count) { this->take_(count); }
  uint8_t peek() const { return this->at_ < this->data_.size() ? this->data_[this->at_] : 0; }

  uint8_t u8() {
    const size_t at = this->take_(1);
    return this->ok_ ? this->data_[at] : 0;
  }
  uint16_t u16() {
    const uint8_t low = this->u8();
    return low | (this->u8() << 8);
  }
  uint32_t u32() {
    const uint32_t low = this->u16();
    return low | (static_cast<uint32_t>(this->u16()) << 16);
  }
  float f32() {
    const uint32_t bits = this->u32();
    float value;
    static_assert(sizeof(value) == sizeof(bits), "a float has 32 bits");
    std::memcpy(&value, &bits, sizeof(value));
    return this->ok_ ? value : NAN;
  }

 protected:
  size_t take_(size_t count) {
    const size_t at = this->at_;
    if (count > this->data_.size() - at) {
      this->ok_ = false;
      return at;
    }
    this->at_ += count;
    return at;
  }

  const Bytes &data_;
  size_t at_;
  bool ok_{true};
};

float percent(uint8_t value) { return value == NOTHING ? NAN : value; }

Versions read_versions(Reader &reader) {
  Versions versions;
  const uint8_t count = reader.u8();
  for (uint8_t i = 0; i < count && reader.ok(); i++) {
    const uint8_t type = reader.u8();
    versions[type] = reader.u16();
  }
  return versions;
}

std::string read_module(Reader &reader, bool vendor) {
  if (reader.peek() == NOTHING) {
    reader.skip(1);
    return "";
  }
  std::string text;
  for (int part = 0; part < 3; part++) {
    if (part != 0)
      text += '.';
    text += std::to_string(reader.u8());
  }
  if (vendor) {
    text += '.';
    text += static_cast<char>(reader.u8());
    text += std::to_string(reader.u8());
  }
  return text;
}

void append(Bytes &out, const std::array<uint8_t, 4> &address) {
  out.insert(out.end(), address.begin(), address.end());
}
}  // namespace

bool decode_sensor_data(const Bytes &payload, SensorData &data) {
  Reader reader(payload);
  SensorData read;
  read.temperatures.fill(NAN);
  read.versions = read_versions(reader);
  read.state = reader.u8();
  read.outputs = reader.u32();
  reader.skip(4);  // which outputs are allowed to run
  const uint8_t temperatures = reader.u8();
  for (uint8_t i = 0; i < temperatures && reader.ok(); i++) {
    const uint8_t which = reader.u8();
    const float value = reader.f32();
    if (which < read.temperatures.size())
      read.temperatures[which] = value;
  }
  read.boiler_target = reader.u8();
  reader.skip(1);
  read.hot_water_target = reader.u8();
  reader.skip(1);
  read.alerts = reader.u8();
  reader.skip(read.alerts);
  const uint8_t fuel = reader.u8();
  read.fuel_level = fuel == NOTHING ? NAN : fuel < FUEL_OFFSET ? fuel : fuel - FUEL_OFFSET;
  reader.skip(1);  // the gear of the burner
  read.fan_power = reader.f32();
  read.boiler_load = percent(reader.u8());
  read.boiler_power = reader.f32();
  read.fuel_consumption = reader.f32();
  reader.skip(1);  // the room thermostat
  read.controller_version = read_module(reader, true);
  for (int module = 0; module < 4; module++)
    read_module(reader, false);  // modules B and C, the lambda module and the room panel
  read.panel_version = read_module(reader, false);
  if (reader.u8() != NOTHING) {  // the state of the lambda sensor
    reader.skip(1);
    read.oxygen = reader.u16() / 10.0f;
  }
  if (reader.u8() != NOTHING) {  // the contacts of the room thermostats
    const uint8_t thermostats = reader.u8();
    reader.skip(thermostats * 9u);
  }
  const uint8_t circuits = reader.u8();
  for (uint8_t i = 0; i < circuits && reader.ok(); i++) {
    Circuit circuit;
    circuit.temperature = reader.f32();
    circuit.target = reader.u8();
    reader.skip(1);
    circuit.pump = reader.u8() & 1;
    reader.skip(1);
    if (i < read.circuits.size())
      read.circuits[i] = circuit;
  }
  if (!reader.ok())
    return false;
  data = read;
  return true;
}

bool decode_regulator_versions(const Bytes &payload, Versions &versions) {
  // Two bytes of its own, then the version of the layout, of which only 1.0 is known.
  if (payload.size() < 5 || payload[2] != 0 || payload[3] != 1)
    return false;
  Reader reader(payload, 4);
  const Versions read = read_versions(reader);
  if (!reader.ok())
    return false;
  versions = read;
  return true;
}

bool decode_settings(const Bytes &payload, Settings &settings) {
  Reader reader(payload);
  const uint8_t count = reader.u8();
  const uint8_t first = reader.u8();
  Settings read;
  for (unsigned i = 0; i < count; i++) {
    Setting setting;
    setting.value = reader.u8();
    setting.min = reader.u8();
    setting.max = reader.u8();
    const bool used = setting.value != NOTHING || setting.min != NOTHING || setting.max != NOTHING;
    if (used && first + i <= 0xFF)
      read[first + i] = setting;
  }
  if (!reader.ok())
    return false;
  settings = read;
  return true;
}

const char *state_name(uint8_t state) {
  static const char *const NAMES[] = {"off",     "stabilization", "kindling", "working", "supervision", "paused",
                                      "standby", "burning_off",   "alert",    "manual",  "unsealing",   "other"};
  switch (state) {
    // Some controllers have a number of their own for a state that the others have as well.
    case 12:  // ecoMAX 810P-L TOUCH
    case 23:  // ecoMAX 860P3-O
      return NAMES[1];
    default:
      return state < std::size(NAMES) ? NAMES[state] : nullptr;
  }
}

Bytes encode_network_info(const NetworkInfo &info) {
  // Only the wireless part is filled in: this gateway has no cable and no server of the vendor's.
  const std::array<uint8_t, 4> none{};
  Bytes out{1};
  append(out, none);
  append(out, none);
  append(out, none);
  out.push_back(0);
  append(out, info.ip);
  append(out, info.netmask);
  append(out, info.gateway);
  out.push_back(0);  // no server
  out.push_back(1);  // no encryption, as the network's kind is nobody's business
  out.push_back(info.signal_percent);
  out.push_back(1);  // connected
  out.insert(out.end(), 4, 0);
  out.push_back(0);  // the network's name is left out as well
  return out;
}

Bytes encode_program_version() {
  // The layout's mark and version, the kind of device, and a program version of 1.0.0.
  return Bytes{0xFF, 0xFF, 5, 0x7A, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, address::ECONET};
}

}  // namespace ecomax
