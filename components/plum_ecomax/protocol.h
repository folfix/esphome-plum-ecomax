#pragma once
/// The frames of the Plum ecoMAX bus: finding them in a stream of bytes, and building them.
/// This file and the ones it includes know nothing about ESPHome, so that they run in tests on a PC.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecomax {

/// Devices on the bus. The controller polls each of the others in turn.
namespace address {
constexpr uint8_t ALL = 0x00;
constexpr uint8_t CONTROLLER = 0x45;
constexpr uint8_t PANEL = 0x50;
constexpr uint8_t ECONET = 0x56;  // the Internet module, whose place this gateway takes
}  // namespace address

/// Frame types. An answer has the type of its request with the highest bit set.
namespace frame_type {
constexpr uint8_t REGULATOR_DATA = 0x08;  // broadcast about every second, with the counters of the settings
constexpr uint8_t START_MASTER = 0x19;
constexpr uint8_t CHECK_DEVICE = 0x30;
constexpr uint8_t SENSOR_DATA = 0x35;  // broadcast about every second
constexpr uint8_t PROGRAM_VERSION = 0x40;
constexpr uint8_t GET_SETTINGS = 0x61;
constexpr uint8_t SET_SETTING = 0x70;
constexpr uint8_t ANSWER = 0x80;
constexpr uint8_t SETTINGS = GET_SETTINGS | ANSWER;
constexpr uint8_t SETTING_ACCEPTED = SET_SETTING | ANSWER;
}  // namespace frame_type

using Bytes = std::vector<uint8_t>;

struct Frame {
  uint8_t recipient{0};
  uint8_t sender{0};
  uint8_t type{0};
  Bytes payload;
};

/// Return the bytes of a frame, ready to send.
Bytes encode(const Frame &frame);

/// Finds frames in the bytes of the bus. Bytes that belong to no valid frame are skipped and counted.
class FrameParser {
 public:
  void feed(const uint8_t *data, size_t size);
  void feed(const Bytes &data) { this->feed(data.data(), data.size()); }

  /// Take the next complete frame. Returns false when there is none yet.
  bool next(Frame &frame);

  /// Whether bytes are left that may be the beginning of another frame, so somebody is still talking.
  bool pending() const { return this->start_ < this->buffer_.size(); }

  uint32_t frames() const { return this->frames_; }
  /// Frames that began properly and then failed their checksum: noise or a collision.
  uint32_t errors() const { return this->errors_; }

 protected:
  void compact_();

  Bytes buffer_;
  size_t start_{0};
  uint32_t frames_{0};
  uint32_t errors_{0};
};

}  // namespace ecomax
