#include "protocol.h"

namespace ecomax {

namespace {
constexpr uint8_t FRAME_START = 0x68;
constexpr uint8_t FRAME_END = 0x16;
// What the ecoNET module says about itself in every frame.
constexpr uint8_t ECONET_TYPE = 0x30;
constexpr uint8_t ECONET_VERSION = 0x05;
constexpr size_t HEADER = 8;     // start, length (2), recipient, sender, sender's type and version, frame type
constexpr size_t OVERHEAD = 10;  // the header, the checksum and the end
constexpr size_t MAX_FRAME = 1024;

uint8_t checksum(const uint8_t *data, size_t size) {
  uint8_t sum = 0;
  for (size_t i = 0; i < size; i++)
    sum ^= data[i];
  return sum;
}
}  // namespace

Bytes encode(const Frame &frame) {
  const size_t size = frame.payload.size() + OVERHEAD;
  Bytes out;
  out.reserve(size);
  out.push_back(FRAME_START);
  out.push_back(size & 0xFF);
  out.push_back(size >> 8);
  out.push_back(frame.recipient);
  out.push_back(frame.sender);
  out.push_back(ECONET_TYPE);
  out.push_back(ECONET_VERSION);
  out.push_back(frame.type);
  out.insert(out.end(), frame.payload.begin(), frame.payload.end());
  out.push_back(checksum(out.data(), out.size()));
  out.push_back(FRAME_END);
  return out;
}

void FrameParser::compact_() {
  if (this->start_ == 0)
    return;
  this->buffer_.erase(this->buffer_.begin(), this->buffer_.begin() + this->start_);
  this->start_ = 0;
}

void FrameParser::feed(const uint8_t *data, size_t size) {
  this->compact_();
  this->buffer_.insert(this->buffer_.end(), data, data + size);
}

bool FrameParser::next(Frame &frame) {
  while (this->start_ < this->buffer_.size()) {
    const uint8_t *data = this->buffer_.data() + this->start_;
    const size_t left = this->buffer_.size() - this->start_;
    if (data[0] != FRAME_START) {
      this->start_++;
      continue;
    }
    if (left < 3)
      return false;
    const size_t size = data[1] | (data[2] << 8);
    if (size < OVERHEAD || size > MAX_FRAME) {
      this->start_++;
      continue;
    }
    if (left < size)
      return false;
    if (data[size - 1] != FRAME_END || checksum(data, size - 2) != data[size - 2]) {
      // The start byte may also be ordinary data, so the search goes on right behind it.
      this->errors_++;
      this->start_++;
      continue;
    }
    frame.recipient = data[3];
    frame.sender = data[4];
    frame.type = data[7];
    frame.payload.assign(data + HEADER, data + size - 2);
    this->start_ += size;
    this->frames_++;
    return true;
  }
  return false;
}

}  // namespace ecomax
