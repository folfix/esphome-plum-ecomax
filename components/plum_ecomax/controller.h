#pragma once
/// The gateway's side of the conversation with the controller, in the place of the ecoNET module.
///
/// The bus has one pair of wires, and the controller gives the floor to one device after another.
/// Whoever talks out of turn risks a collision, in which both frames are lost. So there are only two
/// moments when this gateway talks: when it is asked something, and in the quiet right after one of
/// the controller's broadcasts. In between it waits, and everything it wants to say waits with it.
/// It also keeps quiet when it has heard the bytes too late to know whether the moment has passed.
///
/// The controller answers a request with the next frame it sends. So when it says something else
/// first, the request was lost, and an acknowledgement that comes later belongs to somebody else.
///
/// A change is never taken for granted. After it is sent, the setting is read back, and the change is
/// sent again until the controller has it or the attempts run out. Whoever asked sees the value the
/// controller really has, all the time.

#include <cstdint>
#include <functional>
#include <map>

#include "messages.h"
#include "protocol.h"

namespace ecomax {

enum class Mode : uint8_t {
  LISTEN,      // never talks: for a bus on which something else is the ecoNET module
  READ_ONLY,   // answers and reads the settings, but refuses every change
  READ_WRITE,  // changes settings too
};

enum class Refusal : uint8_t {
  NONE,          // the change is on its way
  MODE,          // this mode changes nothing
  OFFLINE,       // the controller is not heard
  NOT_READ,      // the setting has not been read, or the controller does not have it
  OUT_OF_RANGE,  // the controller's own limits do not allow the value
};

struct Timing {
  uint32_t answer_ms{500};         // an answer later than this will not come
  uint32_t late_ms{40};            // bytes that may be older than this came too late to talk after them
  uint32_t offline_ms{15000};      // without a frame for this long the controller is gone
  uint32_t readings_ms{10000};     // without readings for this long the last ones are out of date
  uint32_t change_ms{30000};       // a change is given up after this long
  uint32_t unannounced_ms{60000};  // how often settings are read when their counter is not announced
  uint32_t retry_ms{2000};         // how soon all settings are asked for again
  uint8_t attempts{5};             // how often a change is sent
};

class Controller {
 public:
  using Send = std::function<void(const Bytes &)>;
  using Changed = std::function<void(uint8_t setting, uint8_t before, uint8_t after)>;
  using Finished = std::function<void(uint8_t setting, uint8_t value, bool success)>;

  explicit Controller(Mode mode, Timing timing = {}) : mode_(mode), timing_(timing) {}

  void on_send(Send send) { this->send_callback_ = std::move(send); }
  /// Called when a setting reads differently than before, whoever has changed it.
  void on_changed(Changed changed) { this->changed_ = std::move(changed); }
  /// Called when a change or a command has succeeded or been given up.
  void on_finished(Finished finished) { this->finished_ = std::move(finished); }
  void set_network(const NetworkInfo &info) { this->network_ = info; }

  /// Take bytes from the bus. `age` is how long ago, at most, the last of them arrived.
  void receive(const uint8_t *data, size_t size, uint32_t now, uint32_t age = 0);
  /// Give up what has taken too long. To be called regularly.
  void tick(uint32_t now);

  /// Ask for a setting to be changed. A newer value replaces one still waiting.
  Refusal change(uint8_t setting, uint8_t value, uint32_t now);
  /// Send a command: a value outside the setting's limits that makes the controller do something.
  /// It cannot be read back, so the controller's acknowledgement has to do, and without one the
  /// command is sent again. Only for commands that do no harm when the controller gets them twice.
  Refusal command(uint8_t setting, uint8_t value, uint32_t now);

  Mode mode() const { return this->mode_; }
  bool online() const { return this->online_; }
  /// Whether the readings are recent.
  bool has_data() const { return this->has_data_; }
  const SensorData &data() const { return this->data_; }
  /// Return a setting, or nullptr while it has not been read.
  const Setting *setting(uint8_t which) const;
  size_t settings_known() const { return this->settings_.size(); }
  /// The last change made on the panel, as "setting=value", for finding out what a menu item does.
  const std::string &panel_change() const { return this->panel_change_; }

  uint32_t frames() const { return this->parser_.frames(); }
  uint32_t frame_errors() const { return this->parser_.errors(); }
  uint32_t failed_changes() const { return this->failed_; }
  uint32_t repeated_changes() const { return this->repeated_; }
  /// Requests the controller did not answer.
  uint32_t unanswered() const { return this->unanswered_; }
  /// Turns to talk that were let go, because the bytes were read too late.
  uint32_t late_turns() const { return this->late_; }

  /// Goes up whenever readings, settings or the connection may have changed.
  uint32_t revision() const { return this->revision_; }

 protected:
  struct Job {
    uint8_t value{0};
    bool is_command{false};
    bool sent{false};  // sent, and not yet known to have arrived
    uint8_t attempts{0};
    uint32_t since{0};
  };

  /// What the last frame heard allows the gateway to say.
  enum class Turn : uint8_t {
    NONE,             // nothing: it is somebody else's turn
    FREE,             // a request of its own
    CHECK_DEVICE,     // the answer to this poll
    PROGRAM_VERSION,  // the answer to this poll
  };

  enum class Awaiting : uint8_t { NOTHING, SETTINGS, ACCEPTED };

  Turn handle_(const Frame &frame, uint32_t now);
  void handle_counters_(const Versions &versions);
  void handle_settings_(const Frame &frame);
  void handle_accepted_();
  void missed_();
  void talk_(uint32_t now);
  void send_(uint8_t recipient, uint8_t type, Bytes payload);
  void ask_(uint8_t type, Bytes payload, Awaiting answer, uint32_t now);
  void go_offline_();
  Refusal accept_job_(uint8_t setting, uint32_t now, Job job);
  std::map<uint8_t, Job>::iterator finish_(std::map<uint8_t, Job>::iterator job, bool success);

  Mode mode_;
  Timing timing_;
  Send send_callback_;
  Changed changed_;
  Finished finished_;
  NetworkInfo network_;
  FrameParser parser_;

  bool online_{false};
  bool has_data_{false};
  uint32_t heard_{0};
  uint32_t data_heard_{0};
  SensorData data_;
  Settings settings_;
  std::string panel_change_;

  bool introduced_{false};
  uint32_t introduced_at_{0};
  bool settings_stale_{true};
  bool settings_asked_{false};
  uint32_t settings_asked_at_{0};
  bool counter_known_{false};
  uint16_t counter_{0};
  Awaiting awaiting_{Awaiting::NOTHING};
  uint32_t asked_{0};
  uint8_t awaited_setting_{0};  // the setting whose change awaits its acknowledgement

  std::map<uint8_t, Job> jobs_;
  uint32_t failed_{0};
  uint32_t repeated_{0};
  uint32_t unanswered_{0};
  uint32_t late_{0};
  uint32_t revision_{0};
};

}  // namespace ecomax
