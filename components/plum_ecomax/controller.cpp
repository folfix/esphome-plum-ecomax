#include "controller.h"

#include <utility>

namespace ecomax {

namespace {
constexpr uint8_t ALL_SETTINGS = 0xFF;
}  // namespace

const Setting *Controller::setting(uint8_t which) const {
  const auto found = this->settings_.find(which);
  return found == this->settings_.end() ? nullptr : &found->second;
}

void Controller::receive(const uint8_t *data, size_t size, uint32_t now) {
  this->parser_.feed(data, size);
  Frame frame;
  bool quiet = false;
  while (this->parser_.next(frame)) {
    this->handle_(frame, now);
    quiet = frame.sender == address::CONTROLLER && frame.recipient == address::ALL &&
            (frame.type == frame_type::REGULATOR_DATA || frame.type == frame_type::SENSOR_DATA);
  }
  // The floor is free only if the broadcast was the last thing said. Otherwise the moment has passed,
  // because the bytes were read late, and the next broadcast is a second away.
  if (quiet && !this->parser_.pending())
    this->talk_(now);
}

void Controller::tick(uint32_t now) {
  if (this->online_ && now - this->heard_ > this->timing_.offline_ms) {
    this->online_ = this->has_data_ = false;
    this->introduced_ = this->waiting_ = false;
    this->settings_stale_ = true;
    this->settings_.clear();
    this->revision_++;
  }
  for (auto job = this->jobs_.begin(); job != this->jobs_.end();) {
    if (now - job->second.since > this->timing_.change_ms) {
      job = this->finish_(job, false);
    } else {
      ++job;
    }
  }
}

void Controller::handle_(const Frame &frame, uint32_t now) {
  if (frame.sender == address::PANEL && frame.recipient == address::CONTROLLER) {
    if (frame.type == frame_type::SET_SETTING && frame.payload.size() >= 3) {
      this->panel_change_ = std::to_string(frame.payload[1]) + "=" + std::to_string(frame.payload[2]);
      this->revision_++;
    }
    return;
  }
  if (frame.sender != address::CONTROLLER)
    return;
  if (!this->online_) {
    this->online_ = true;
    this->revision_++;
  }
  this->heard_ = now;
  if (frame.recipient == address::ECONET && this->mode_ != Mode::LISTEN) {
    if (frame.type == frame_type::CHECK_DEVICE)
      this->send_(address::CONTROLLER, frame.type | frame_type::ANSWER, encode_network_info(this->network_));
    if (frame.type == frame_type::PROGRAM_VERSION)
      this->send_(address::CONTROLLER, frame.type | frame_type::ANSWER, encode_program_version());
    return;
  }
  if (frame.recipient != address::ALL)
    return;
  switch (frame.type) {
    case frame_type::REGULATOR_DATA:
    case frame_type::SENSOR_DATA:
      this->handle_broadcast_(frame);
      break;
    case frame_type::SETTINGS:
      // Also when the panel has asked: the answer is for everybody.
      this->handle_settings_(frame);
      break;
    case frame_type::SETTING_ACCEPTED:
      this->handle_accepted_(now);
      break;
    default:
      break;
  }
}

void Controller::handle_broadcast_(const Frame &frame) {
  if (frame.type == frame_type::SENSOR_DATA) {
    if (decode_sensor_data(frame.payload, this->data_)) {
      this->has_data_ = true;
      this->revision_++;
    }
    return;
  }
  Versions versions;
  if (!decode_regulator_versions(frame.payload, versions))
    return;
  const auto counter = versions.find(frame_type::GET_SETTINGS);
  if (counter == versions.end())
    return;
  if (!this->counter_known_ || this->counter_ != counter->second)
    this->settings_stale_ = true;
  this->counter_known_ = true;
  this->counter_ = counter->second;
}

void Controller::handle_settings_(const Frame &frame) {
  Settings read;
  if (!decode_settings(frame.payload, read))
    return;
  this->waiting_ = false;
  if (frame.payload[1] == 0 && read.size() > 1)
    this->settings_stale_ = false;
  for (const auto &entry : read) {
    const bool known_before = this->settings_.count(entry.first) != 0;
    Setting &known = this->settings_[entry.first];
    const bool changed = known_before && known.value != entry.second.value;
    const uint8_t before = known.value;
    known = entry.second;
    if (changed && this->changed_)
      this->changed_(entry.first, before, known.value);
    const auto job = this->jobs_.find(entry.first);
    if (job == this->jobs_.end() || job->second.is_command || !job->second.sent)
      continue;
    if (entry.second.value == job->second.value) {
      this->finish_(job, true);
    } else if (job->second.attempts >= this->timing_.attempts) {
      this->finish_(job, false);
    } else {
      job->second.sent = false;
      this->repeated_++;
    }
  }
  this->revision_++;
}

void Controller::handle_accepted_(uint32_t now) {
  // The panel's changes are acknowledged the same way, so only an answer in time is taken for ours.
  if (!this->waiting_ || now - this->asked_ > this->timing_.answer_ms)
    return;
  this->waiting_ = false;
  if (this->commanded_ < 0)
    return;
  const auto job = this->jobs_.find(this->commanded_);
  this->commanded_ = -1;
  if (job != this->jobs_.end() && job->second.is_command)
    this->finish_(job, true);
}

void Controller::talk_(uint32_t now) {
  if (this->mode_ == Mode::LISTEN)
    return;
  if (this->waiting_ && now - this->asked_ <= this->timing_.answer_ms)
    return;
  this->waiting_ = false;
  this->commanded_ = -1;
  if (!this->introduced_) {
    // The ecoNET module says this first, and so do the programs that take its place.
    this->introduced_ = true;
    this->send_(address::CONTROLLER, frame_type::START_MASTER, {});
    return;
  }
  for (auto job = this->jobs_.begin(); job != this->jobs_.end(); ++job) {
    if (!job->second.sent || !job->second.is_command)
      continue;
    // A command without an acknowledgement.
    if (job->second.attempts >= this->timing_.attempts) {
      this->finish_(job, false);
      return;
    }
    job->second.sent = false;
    this->repeated_++;
    break;
  }
  for (auto &entry : this->jobs_) {
    Job &job = entry.second;
    if (job.sent)
      continue;
    job.sent = true;
    job.attempts++;
    if (job.is_command)
      this->commanded_ = entry.first;
    this->ask_(frame_type::SET_SETTING, {1, entry.first, job.value}, now);
    return;
  }
  for (const auto &entry : this->jobs_) {
    if (entry.second.is_command)
      continue;
    this->read_settings_(1, entry.first, now);
    return;
  }
  const bool due = !this->counter_known_ && now - this->settings_read_ > this->timing_.unannounced_ms;
  if (this->settings_stale_ || due)
    this->read_settings_(ALL_SETTINGS, 0, now);
}

void Controller::read_settings_(uint8_t count, uint8_t first, uint32_t now) {
  if (count == ALL_SETTINGS)
    this->settings_read_ = now;
  this->ask_(frame_type::GET_SETTINGS, {count, first}, now);
}

void Controller::ask_(uint8_t type, Bytes payload, uint32_t now) {
  this->waiting_ = true;
  this->asked_ = now;
  this->send_(address::CONTROLLER, type, std::move(payload));
}

void Controller::send_(uint8_t recipient, uint8_t type, Bytes payload) {
  if (this->mode_ == Mode::LISTEN || !this->send_callback_)
    return;
  this->send_callback_(encode(Frame{recipient, address::ECONET, type, std::move(payload)}));
}

Refusal Controller::accept_job_(uint8_t setting, uint32_t now, Job job) {
  if (this->mode_ != Mode::READ_WRITE)
    return Refusal::MODE;
  if (!this->online_)
    return Refusal::OFFLINE;
  job.since = now;
  this->jobs_[setting] = job;
  return Refusal::NONE;
}

Refusal Controller::change(uint8_t setting, uint8_t value, uint32_t now) {
  if (this->mode_ == Mode::READ_WRITE && this->online_) {
    const Setting *known = this->setting(setting);
    if (known == nullptr)
      return Refusal::NOT_READ;
    if (!known->allows(value))
      return Refusal::OUT_OF_RANGE;
  }
  Job job;
  job.value = value;
  return this->accept_job_(setting, now, job);
}

Refusal Controller::command(uint8_t setting, uint8_t value, uint32_t now) {
  Job job;
  job.value = value;
  job.is_command = true;
  return this->accept_job_(setting, now, job);
}

std::map<uint8_t, Controller::Job>::iterator Controller::finish_(std::map<uint8_t, Job>::iterator job, bool success) {
  const uint8_t setting = job->first;
  const uint8_t value = job->second.value;
  const auto next = this->jobs_.erase(job);
  if (!success)
    this->failed_++;
  this->revision_++;
  if (this->finished_)
    this->finished_(setting, value, success);
  return next;
}

}  // namespace ecomax
