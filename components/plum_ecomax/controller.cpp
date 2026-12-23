#include "controller.h"

#include <iterator>
#include <utility>

namespace ecomax {

namespace {
constexpr uint8_t ALL_SETTINGS = 0xFF;
}  // namespace

const Setting *Controller::setting(uint8_t which) const {
  const auto found = this->settings_.find(which);
  return found == this->settings_.end() ? nullptr : &found->second;
}

void Controller::receive(const uint8_t *data, size_t size, uint32_t now, uint32_t age) {
  this->parser_.feed(data, size);
  Frame frame;
  Turn turn = Turn::NONE;
  while (this->parser_.next(frame))
    turn = this->handle_(frame, now);
  // Only the last thing said gives the floor, and only when it was heard in time and nobody has begun
  // to talk since. Otherwise the moment has passed, and the next one is less than a second away.
  if (turn == Turn::NONE || this->parser_.pending())
    return;
  if (age > this->timing_.late_ms) {
    this->late_++;
    return;
  }
  switch (turn) {
    case Turn::CHECK_DEVICE:
      this->send_(address::CONTROLLER, frame_type::CHECK_DEVICE | frame_type::ANSWER,
                  encode_network_info(this->network_));
      break;
    case Turn::PROGRAM_VERSION:
      this->send_(address::CONTROLLER, frame_type::PROGRAM_VERSION | frame_type::ANSWER, encode_program_version());
      break;
    default:
      this->talk_(now);
      break;
  }
}

void Controller::tick(uint32_t now) {
  if (this->online_ && now - this->heard_ > this->timing_.offline_ms) {
    this->go_offline_();
  } else if (this->has_data_ && now - this->data_heard_ > this->timing_.readings_ms) {
    // The controller still talks, but no longer about its readings: the last ones are not the truth.
    this->has_data_ = false;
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

void Controller::go_offline_() {
  this->online_ = this->has_data_ = false;
  this->introduced_ = false;
  this->awaiting_ = Awaiting::NOTHING;
  this->settings_stale_ = true;
  this->settings_asked_ = false;
  this->counter_known_ = false;
  this->settings_.clear();
  this->revision_++;
}

Controller::Turn Controller::handle_(const Frame &frame, uint32_t now) {
  if (frame.sender == address::PANEL && frame.recipient == address::CONTROLLER) {
    if (frame.type == frame_type::SET_SETTING && frame.payload.size() >= 3) {
      this->panel_change_ = std::to_string(frame.payload[1]) + "=" + std::to_string(frame.payload[2]);
      this->revision_++;
    }
    return Turn::NONE;
  }
  if (frame.sender != address::CONTROLLER)
    return Turn::NONE;
  if (!this->online_) {
    this->online_ = true;
    this->revision_++;
  }
  this->heard_ = now;
  if (this->awaiting_ != Awaiting::NOTHING) {
    // The controller answers before it says anything else. So this frame is the answer, or there is none.
    const uint8_t answer = this->awaiting_ == Awaiting::SETTINGS ? frame_type::SETTINGS : frame_type::SETTING_ACCEPTED;
    if (frame.type != answer || now - this->asked_ > this->timing_.answer_ms)
      this->missed_();
  }
  // Some models send the readings to the module alone, and not to everybody.
  const bool mine = frame.recipient == address::ECONET;
  if (!mine && frame.recipient != address::ALL)
    return Turn::NONE;
  switch (frame.type) {
    case frame_type::CHECK_DEVICE:
      return mine ? Turn::CHECK_DEVICE : Turn::NONE;
    case frame_type::PROGRAM_VERSION:
      return mine ? Turn::PROGRAM_VERSION : Turn::NONE;
    case frame_type::REGULATOR_DATA: {
      Versions versions;
      if (decode_regulator_versions(frame.payload, versions))
        this->handle_counters_(versions);
      return Turn::FREE;
    }
    case frame_type::SENSOR_DATA:
      if (decode_sensor_data(frame.payload, this->data_)) {
        this->has_data_ = true;
        this->data_heard_ = now;
        this->revision_++;
        this->handle_counters_(this->data_.versions);
      }
      return Turn::FREE;
    case frame_type::SETTINGS:
      // Also when the panel has asked: the answer is for everybody.
      this->handle_settings_(frame);
      return Turn::NONE;
    case frame_type::SETTING_ACCEPTED:
      this->handle_accepted_();
      return Turn::NONE;
    default:
      return Turn::NONE;
  }
}

void Controller::handle_counters_(const Versions &versions) {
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
  if (this->awaiting_ == Awaiting::SETTINGS)
    this->awaiting_ = Awaiting::NOTHING;
  const unsigned count = frame.payload[0];
  const unsigned first = frame.payload[1];
  // The whole table, and not a part of it that somebody has asked for.
  const bool whole = first == 0 && count > 1 && (this->settings_.empty() || count > this->settings_.rbegin()->first);
  if (whole) {
    this->settings_stale_ = false;
    for (auto known = this->settings_.begin(); known != this->settings_.end();)
      known = read.count(known->first) != 0 ? std::next(known) : this->settings_.erase(known);
  }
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

void Controller::handle_accepted_() {
  // The panel's changes are acknowledged the same way. This one is the gateway's only when it is the
  // answer the gateway is waiting for, which `handle_` has made sure of.
  if (this->awaiting_ != Awaiting::ACCEPTED)
    return;
  this->awaiting_ = Awaiting::NOTHING;
  const auto job = this->jobs_.find(this->awaited_setting_);
  if (job != this->jobs_.end() && job->second.sent && job->second.is_command)
    this->finish_(job, true);
}

void Controller::missed_() {
  const Awaiting what = this->awaiting_;
  this->awaiting_ = Awaiting::NOTHING;
  this->unanswered_++;
  if (what != Awaiting::ACCEPTED)
    return;
  // A change is read back in any case. A command cannot be, so it is sent again.
  const auto job = this->jobs_.find(this->awaited_setting_);
  if (job == this->jobs_.end() || !job->second.sent || !job->second.is_command)
    return;
  if (job->second.attempts >= this->timing_.attempts) {
    this->finish_(job, false);
  } else {
    job->second.sent = false;
    this->repeated_++;
  }
}

void Controller::talk_(uint32_t now) {
  if (this->mode_ == Mode::LISTEN)
    return;
  // The ecoNET module says this first, and so do the programs that take its place. It is said again
  // while the readings stay away, in case the controller has forgotten the module.
  if (!this->introduced_ || (!this->has_data_ && now - this->introduced_at_ > this->timing_.readings_ms)) {
    this->introduced_ = true;
    this->introduced_at_ = now;
    this->send_(address::CONTROLLER, frame_type::START_MASTER, {});
    return;
  }
  for (auto &entry : this->jobs_) {
    Job &job = entry.second;
    if (job.sent)
      continue;
    job.sent = true;
    job.attempts++;
    this->awaited_setting_ = entry.first;
    this->ask_(frame_type::SET_SETTING, {1, entry.first, job.value}, Awaiting::ACCEPTED, now);
    return;
  }
  for (const auto &entry : this->jobs_) {
    if (entry.second.is_command)
      continue;
    this->ask_(frame_type::GET_SETTINGS, {1, entry.first}, Awaiting::SETTINGS, now);
    return;
  }
  const uint32_t since = now - this->settings_asked_at_;
  const bool due = this->settings_stale_ ? since > this->timing_.retry_ms
                                         : !this->counter_known_ && since > this->timing_.unannounced_ms;
  if (!this->settings_asked_ || due) {
    this->settings_asked_ = true;
    this->settings_asked_at_ = now;
    this->ask_(frame_type::GET_SETTINGS, {ALL_SETTINGS, 0}, Awaiting::SETTINGS, now);
  }
}

void Controller::ask_(uint8_t type, Bytes payload, Awaiting answer, uint32_t now) {
  this->awaiting_ = answer;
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
