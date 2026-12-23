// Tests of the protocol core on a PC, with frames recorded from a real controller.

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../../components/plum_ecomax/controller.h"
#include "fixtures.h"

using namespace ecomax;

namespace {

int failures = 0;
const char *current = "";

#define CHECK(condition)                                                    \
  do {                                                                      \
    if (!(condition)) {                                                     \
      std::printf("FAIL %s, line %d: %s\n", current, __LINE__, #condition); \
      failures++;                                                           \
    }                                                                       \
  } while (false)

bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

Bytes hex(const std::string &text) {
  Bytes out;
  for (size_t i = 0; i + 1 < text.size(); i += 2)
    out.push_back(static_cast<uint8_t>(std::stoi(text.substr(i, 2), nullptr, 16)));
  return out;
}

Frame from_controller(uint8_t type, Bytes payload, uint8_t recipient = address::ALL) {
  return Frame{recipient, address::CONTROLLER, type, std::move(payload)};
}

/// A controller at the other end of the wire: it keeps a table of settings and answers like the real one.
class Bench {
 public:
  explicit Bench(Mode mode) : gateway(mode) {
    this->table = hex(fixtures::SETTINGS);
    this->gateway.on_send([this](const Bytes &bytes) {
      FrameParser parser;
      parser.feed(bytes);
      Frame frame;
      if (parser.next(frame))
        this->heard.push_back(frame);
    });
    this->gateway.on_changed([this](uint8_t setting, uint8_t before, uint8_t after) {
      this->changes += std::to_string(setting) + ":" + std::to_string(before) + ">" + std::to_string(after) + " ";
    });
    this->gateway.on_finished(
        [this](uint8_t setting, uint8_t value, bool success) { this->results.push_back({setting, value, success}); });
  }

  /// `age` is how late the gateway reads the frame.
  void say(const Frame &frame, uint32_t after = 0, uint32_t age = 0) {
    this->now += after;
    const Bytes bytes = encode(frame);
    this->gateway.receive(bytes.data(), bytes.size(), this->now, age);
  }

  uint8_t &value(uint8_t setting) { return this->table[2 + setting * 3]; }

  /// One broadcast, and the answer to what the gateway says after it.
  void broadcast(bool regulator = true) {
    const size_t before = this->heard.size();
    Bytes payload = hex(regulator ? fixtures::REGULATOR_DATA : fixtures::SENSOR_DATA);
    if (regulator) {
      // The counter of the settings is the third entry: a type byte and two bytes of its number.
      payload[12] = this->counter & 0xFF;
      payload[13] = this->counter >> 8;
    }
    this->say(from_controller(regulator ? frame_type::REGULATOR_DATA : frame_type::SENSOR_DATA, payload), 500);
    if (this->heard.size() > before)
      this->answer(this->heard.back());
  }

  void broadcasts(int count) {
    for (int i = 0; i < count; i++)
      this->broadcast(i % 2 == 0);
  }

  void answer(const Frame &request) {
    if (this->lose > 0) {
      this->lose--;
      return;
    }
    if (request.type == frame_type::GET_SETTINGS) {
      if (request.payload[0] == 0xFF) {
        this->say(from_controller(frame_type::SETTINGS, this->table), 100);
      } else {
        const uint8_t which = request.payload[1];
        const auto entry = this->table.begin() + 2 + which * 3;
        this->say(from_controller(frame_type::SETTINGS, {1, which, entry[0], entry[1], entry[2]}), 100);
      }
    }
    if (request.type == frame_type::SET_SETTING) {
      const uint8_t which = request.payload[1];
      if (!this->stubborn && request.payload[2] <= this->table[2 + which * 3 + 2])
        this->value(which) = request.payload[2];
      this->counter++;
      if (this->lose_answers > 0) {
        this->lose_answers--;
      } else {
        this->say(from_controller(frame_type::SETTING_ACCEPTED, {}), 90);
      }
    }
  }

  int count(uint8_t type) const {
    int found = 0;
    for (const Frame &frame : this->heard)
      found += frame.type == type;
    return found;
  }

  struct Result {
    uint8_t setting;
    uint8_t value;
    bool success;
  };

  Controller gateway;
  Bytes table;
  uint16_t counter{42};
  int lose{0};          // frames of the gateway lost on the way
  int lose_answers{0};  // changes made, but not acknowledged
  bool stubborn{false};
  std::vector<Frame> heard;
  std::vector<Result> results;
  std::string changes;
  uint32_t now{1000};
};

void test_frames() {
  current = "frames";
  // A change of the heat source, as the real panel sent it, and its acknowledgement.
  const Frame change{address::CONTROLLER, address::PANEL, frame_type::SET_SETTING, {1, 179, 1}};
  const Bytes bytes = encode(change);
  CHECK(bytes.size() == 13);
  CHECK(bytes.front() == 0x68 && bytes.back() == 0x16);
  FrameParser parser;
  Frame frame;
  // In two parts, with noise in front and a start byte that belongs to nothing.
  const uint8_t noise[] = {0x00, 0x68, 0x05, 0x00, 0x16};
  parser.feed(noise, sizeof(noise));
  parser.feed(bytes.data(), 6);
  CHECK(!parser.next(frame));
  CHECK(parser.pending());
  parser.feed(bytes.data() + 6, bytes.size() - 6);
  CHECK(parser.next(frame));
  CHECK(!parser.pending());
  CHECK(frame.sender == address::PANEL && frame.recipient == address::CONTROLLER);
  CHECK(frame.type == frame_type::SET_SETTING && frame.payload == (Bytes{1, 179, 1}));
  CHECK(parser.errors() == 0);
  // A damaged frame is counted, and the next one is still found.
  Bytes damaged = bytes;
  damaged[9] ^= 0x10;
  parser.feed(damaged);
  parser.feed(bytes);
  CHECK(parser.next(frame));
  CHECK(!parser.next(frame));
  CHECK(parser.errors() == 1);
  CHECK(parser.frames() == 2);
}

void test_sensor_data() {
  current = "sensor data";
  // The expected values are what PyPlumIO 0.7.13 makes of the same message.
  SensorData data;
  CHECK(decode_sensor_data(hex(fixtures::SENSOR_DATA), data));
  CHECK(data.state == 3);
  CHECK(near(data.temperature(Temperature::BOILER), 65.5328f));
  CHECK(near(data.temperature(Temperature::FEEDER), 22.3409f));
  CHECK(near(data.temperature(Temperature::HOT_WATER), 55.0091f));
  CHECK(near(data.temperature(Temperature::EXHAUST), 142.0172f));
  CHECK(near(data.temperature(Temperature::BUFFER_TOP), 36.3299f));
  CHECK(near(data.temperature(Temperature::BUFFER_BOTTOM), 29.7555f));
  CHECK(std::isnan(data.temperature(Temperature::OUTDOOR)));
  CHECK(data.output(Output::FAN) && data.output(Output::FEEDER) && data.output(Output::BOILER_PUMP));
  CHECK(!data.output(Output::HOT_WATER_PUMP) && !data.output(Output::LIGHTER));
  CHECK(data.output(Output::RESERVE_BOILER));
  CHECK(data.boiler_target == 75 && data.hot_water_target == 56 && data.alerts == 0);
  CHECK(near(data.fuel_level, 100) && near(data.fan_power, 90) && near(data.boiler_load, 100));
  CHECK(std::isnan(data.boiler_power) && std::isnan(data.fuel_consumption) && std::isnan(data.oxygen));
  CHECK(data.controller_version == "10.40.186.R5" && data.panel_version == "10.14.51");
  CHECK(near(data.circuits[0].temperature, 28.9652f) && data.circuits[0].target == 28 && data.circuits[0].pump);
  CHECK(near(data.circuits[3].temperature, 29.3794f) && data.circuits[3].target == 30 && data.circuits[3].pump);
  CHECK(std::isnan(data.circuits[4].temperature));
  CHECK(data.versions.size() == 8 && data.versions.at(86) == 59820 && data.versions.count(97) == 0);
}

void test_state_names() {
  current = "state names";
  CHECK(std::string(state_name(0)) == "off" && std::string(state_name(3)) == "working");
  CHECK(std::string(state_name(11)) == "other");
  // The ecoMAX 810P-L TOUCH stabilizes in state 12 and not in 1, and PyPlumIO 0.7.13 calls both the same.
  CHECK(std::string(state_name(1)) == "stabilization" && std::string(state_name(12)) == "stabilization");
  CHECK(std::string(state_name(23)) == "stabilization");
  CHECK(state_name(13) == nullptr && state_name(22) == nullptr && state_name(255) == nullptr);
}

void test_cut_messages() {
  current = "cut messages";
  // Whatever its length, a message is either decoded or refused, and never read past its end.
  const Bytes whole = hex(fixtures::SENSOR_DATA);
  for (size_t size = 0; size < whole.size(); size++) {
    SensorData data;
    data.state = 77;
    CHECK(!decode_sensor_data(Bytes(whole.begin(), whole.begin() + size), data));
    CHECK(data.state == 77);
  }
  const Bytes table = hex(fixtures::SETTINGS);
  for (size_t size = 0; size < table.size(); size++) {
    Settings settings;
    CHECK(!decode_settings(Bytes(table.begin(), table.begin() + size), settings));
  }
  const Bytes regulator = hex(fixtures::REGULATOR_DATA);
  for (size_t size = 0; size < regulator.size(); size++) {
    Versions versions;
    CHECK(!decode_regulator_versions(Bytes(regulator.begin(), regulator.begin() + size), versions));
  }
}

void test_versions_and_settings() {
  current = "versions and settings";
  Versions versions;
  CHECK(decode_regulator_versions(hex(fixtures::REGULATOR_DATA), versions));
  CHECK(versions.size() == 9 && versions.at(97) == 42 && versions.at(86) == 59820);
  Settings settings;
  CHECK(decode_settings(hex(fixtures::SETTINGS), settings));
  CHECK((settings.at(48) == Setting{75, 65, 88}));
  CHECK((settings.at(179) == Setting{0, 0, 1}));
  CHECK(settings.at(69).allows(38) && !settings.at(69).allows(39));
}

void test_answers_when_asked() {
  current = "answers when asked";
  Bench bench(Mode::READ_ONLY);
  bench.say(from_controller(frame_type::CHECK_DEVICE, {}, address::ECONET));
  CHECK(bench.heard.size() == 1);
  CHECK(bench.heard[0].type == 0xB0 && bench.heard[0].payload.size() == 35);
  CHECK(bench.heard[0].sender == address::ECONET && bench.heard[0].recipient == address::CONTROLLER);
  bench.say(from_controller(frame_type::PROGRAM_VERSION, {}, address::ECONET));
  CHECK(bench.heard.size() == 2 && bench.heard[1].type == 0xC0 && bench.heard[1].payload.size() == 15);
  // What is said to the others is none of its business.
  bench.say(from_controller(frame_type::PROGRAM_VERSION, {}, 0x51));
  CHECK(bench.heard.size() == 2);
}

void test_reads_settings_when_they_change() {
  current = "reads settings when they change";
  Bench bench(Mode::READ_ONLY);
  CHECK(bench.gateway.setting(48) == nullptr);
  bench.broadcasts(4);
  CHECK(bench.count(frame_type::START_MASTER) == 1);
  CHECK(bench.count(frame_type::GET_SETTINGS) == 1);
  CHECK(bench.gateway.online() && bench.gateway.has_data());
  CHECK(bench.gateway.settings_known() == 180);
  CHECK(bench.gateway.setting(48) != nullptr && bench.gateway.setting(48)->value == 75);
  // Nothing has changed, so nothing is asked, for as long as it takes.
  bench.broadcasts(400);
  CHECK(bench.count(frame_type::GET_SETTINGS) == 1);
  // Somebody turns the knob on the panel: the counter moves, and the table is read again.
  bench.say(Frame{address::CONTROLLER, address::PANEL, frame_type::SET_SETTING, {1, 69, 31}});
  bench.value(69) = 31;
  bench.counter++;
  bench.broadcasts(2);
  CHECK(bench.count(frame_type::GET_SETTINGS) == 2);
  CHECK(bench.gateway.setting(69)->value == 31);
  CHECK(bench.gateway.panel_change() == "69=31");
  // The first reading of the table is no change.
  CHECK(bench.changes == "69:30>31 ");
}

void test_changes_a_setting() {
  current = "changes a setting";
  Bench bench(Mode::READ_WRITE);
  CHECK(bench.gateway.change(69, 31, bench.now) == Refusal::OFFLINE);
  bench.broadcast();
  CHECK(bench.gateway.change(69, 31, bench.now) == Refusal::NOT_READ);
  bench.broadcasts(3);
  const size_t before = bench.heard.size();
  CHECK(bench.gateway.change(69, 31, bench.now) == Refusal::NONE);
  // It does not talk before the floor is free, and the old value stays until the controller has the new one.
  CHECK(bench.heard.size() == before);
  CHECK(bench.gateway.setting(69)->value == 30);
  bench.broadcasts(2);
  CHECK(bench.results.size() == 1 && bench.results[0].success && bench.results[0].value == 31);
  CHECK(bench.gateway.setting(69)->value == 31);
  CHECK(bench.count(frame_type::SET_SETTING) == 1);
  CHECK(bench.gateway.failed_changes() == 0 && bench.gateway.repeated_changes() == 0);
}

void test_refuses_what_the_controller_would_not_take() {
  current = "refusals";
  Bench bench(Mode::READ_WRITE);
  bench.broadcasts(4);
  CHECK(bench.gateway.change(69, 39, bench.now) == Refusal::OUT_OF_RANGE);
  CHECK(bench.gateway.change(69, 19, bench.now) == Refusal::OUT_OF_RANGE);
  CHECK(bench.gateway.change(200, 1, bench.now) == Refusal::NOT_READ);
  Bench reader(Mode::READ_ONLY);
  reader.broadcasts(4);
  CHECK(reader.gateway.change(69, 31, reader.now) == Refusal::MODE);
  CHECK(reader.gateway.command(143, 3, reader.now) == Refusal::MODE);
  bench.broadcasts(6);
  reader.broadcasts(6);
  CHECK(bench.count(frame_type::SET_SETTING) == 0 && reader.count(frame_type::SET_SETTING) == 0);
}

void test_repeats_a_lost_change() {
  current = "repeats a lost change";
  Bench bench(Mode::READ_WRITE);
  bench.broadcasts(4);
  // As on 2026-12-23 at 12:28:50, when a change from 31 to 30 collided with the panel.
  bench.lose = 1;
  bench.gateway.change(69, 31, bench.now);
  bench.broadcasts(8);
  CHECK(bench.results.size() == 1 && bench.results[0].success);
  CHECK(bench.value(69) == 31 && bench.gateway.setting(69)->value == 31);
  CHECK(bench.count(frame_type::SET_SETTING) == 2 && bench.gateway.repeated_changes() == 1);
  // The change arrives and only its acknowledgement is lost: reading it back shows it, without a repeat.
  bench.lose_answers = 1;
  bench.gateway.change(69, 32, bench.now);
  bench.broadcasts(8);
  CHECK(bench.results.size() == 2 && bench.results[1].success);
  CHECK(bench.count(frame_type::SET_SETTING) == 3);
}

void test_gives_up_and_tells() {
  current = "gives up and tells";
  Bench bench(Mode::READ_WRITE);
  bench.broadcasts(4);
  bench.stubborn = true;
  bench.gateway.change(69, 31, bench.now);
  bench.broadcasts(40);
  CHECK(bench.results.size() == 1 && !bench.results[0].success);
  CHECK(bench.count(frame_type::SET_SETTING) == 5);
  CHECK(bench.gateway.setting(69)->value == 30 && bench.gateway.failed_changes() == 1);
  // A controller that has gone silent: the change must not come through hours later.
  bench.stubborn = false;
  bench.gateway.change(69, 32, bench.now);
  bench.gateway.tick(bench.now + 31000);
  CHECK(bench.results.size() == 2 && !bench.results[1].success);
  CHECK(!bench.gateway.online() && bench.gateway.setting(69) == nullptr);
  bench.now += 40000;
  bench.broadcasts(6);
  CHECK(bench.gateway.online() && bench.gateway.setting(69)->value == 30);
  CHECK(bench.count(frame_type::SET_SETTING) == 5);
}

void test_the_newest_value_wins() {
  current = "the newest value wins";
  Bench bench(Mode::READ_WRITE);
  bench.broadcasts(4);
  for (uint8_t value = 31; value <= 36; value++)
    bench.gateway.change(69, value, bench.now);
  bench.gateway.change(66, 25, bench.now);
  bench.broadcasts(8);
  CHECK(bench.value(69) == 36 && bench.value(66) == 25);
  CHECK(bench.count(frame_type::SET_SETTING) == 2 && bench.results.size() == 2);
}

void test_commands() {
  current = "commands";
  Bench bench(Mode::READ_WRITE);
  bench.broadcasts(4);
  // The refuelled hopper: outside the limits of the setting, and it reads back as before.
  CHECK(bench.gateway.command(143, 3, bench.now) == Refusal::NONE);
  bench.broadcasts(2);
  CHECK(bench.results.size() == 1 && bench.results[0].success);
  CHECK(bench.count(frame_type::SET_SETTING) == 1 && bench.gateway.setting(143)->value == 2);
  bench.lose = 1;
  bench.gateway.command(143, 3, bench.now);
  bench.broadcasts(4);
  CHECK(bench.results.size() == 2 && bench.results[1].success && bench.count(frame_type::SET_SETTING) == 3);
  bench.lose = 100;
  bench.gateway.command(143, 3, bench.now);
  bench.broadcasts(20);
  CHECK(bench.results.size() == 3 && !bench.results[2].success && bench.count(frame_type::SET_SETTING) == 8);
}

void test_talks_only_when_the_floor_is_free() {
  current = "talks only when the floor is free";
  Bench bench(Mode::READ_WRITE);
  bench.broadcasts(4);
  const size_t before = bench.heard.size();
  bench.gateway.change(69, 31, bench.now);
  // The broadcast is read late, together with the poll of the panel that came after it.
  Bytes late = encode(from_controller(frame_type::SENSOR_DATA, hex(fixtures::SENSOR_DATA)));
  const Bytes poll = encode(from_controller(0x0A, {}, address::PANEL));
  late.insert(late.end(), poll.begin(), poll.end());
  bench.gateway.receive(late.data(), late.size(), bench.now + 500);
  CHECK(bench.heard.size() == before);
  // And here somebody has only begun to talk.
  late.resize(late.size() - 4);
  bench.gateway.receive(late.data(), late.size(), bench.now + 1000);
  CHECK(bench.heard.size() == before);
}

void test_listening_is_silent() {
  current = "listening is silent";
  Bench bench(Mode::LISTEN);
  bench.say(from_controller(frame_type::CHECK_DEVICE, {}, address::ECONET));
  bench.say(from_controller(frame_type::PROGRAM_VERSION, {}, address::ECONET));
  bench.broadcasts(10);
  CHECK(bench.heard.empty());
  CHECK(bench.gateway.change(69, 31, bench.now) == Refusal::MODE);
  // The panel or another module asks for the settings, and everybody hears the answer.
  bench.say(from_controller(frame_type::SETTINGS, bench.table));
  CHECK(bench.gateway.settings_known() == 180 && bench.gateway.has_data());
  CHECK(bench.heard.empty());
}

void test_settings_without_a_counter() {
  current = "settings without a counter";
  Bench bench(Mode::READ_ONLY);
  // A model that does not announce the counter gets asked once a minute.
  for (int i = 0; i < 400; i++)
    bench.broadcast(false);
  const int asked = bench.count(frame_type::GET_SETTINGS);
  CHECK(asked >= 3 && asked <= 5);
}

void test_keeps_quiet_after_late_bytes() {
  current = "keeps quiet after late bytes";
  Bench bench(Mode::READ_WRITE);
  bench.broadcasts(4);
  const size_t before = bench.heard.size();
  bench.gateway.change(69, 31, bench.now);
  // The board was busy, and the broadcast may be 100 ms old: its quiet may be over.
  bench.say(from_controller(frame_type::SENSOR_DATA, hex(fixtures::SENSOR_DATA)), 500, 100);
  CHECK(bench.heard.size() == before);
  // Nor is a poll answered that may be this old, or that was not the last thing said.
  bench.say(from_controller(frame_type::CHECK_DEVICE, {}, address::ECONET), 100, 100);
  CHECK(bench.heard.size() == before);
  Bytes both = encode(from_controller(frame_type::CHECK_DEVICE, {}, address::ECONET));
  const Bytes poll = encode(from_controller(0x0A, {}, 0x55));
  both.insert(both.end(), poll.begin(), poll.end());
  bench.gateway.receive(both.data(), both.size(), bench.now);
  CHECK(bench.heard.size() == before);
  CHECK(bench.gateway.late_turns() == 2);
  // Heard in time, the change goes through.
  bench.broadcasts(3);
  CHECK(bench.results.size() == 1 && bench.results[0].success);
}

void test_readings_for_the_module_alone() {
  current = "readings for the module alone";
  // Some models send the readings to the module's address and not to everybody.
  Bench bench(Mode::READ_ONLY);
  bench.say(from_controller(frame_type::SENSOR_DATA, hex(fixtures::SENSOR_DATA), address::ECONET), 500);
  CHECK(bench.gateway.has_data() && bench.gateway.data().state == 3);
  CHECK(bench.count(frame_type::START_MASTER) == 1);
  Bench other(Mode::READ_ONLY);
  other.say(from_controller(frame_type::SENSOR_DATA, hex(fixtures::SENSOR_DATA), 0x51), 500);
  CHECK(!other.gateway.has_data() && other.heard.empty());
}

void test_old_readings_are_not_shown() {
  current = "old readings are not shown";
  Bench bench(Mode::READ_ONLY);
  bench.broadcasts(4);
  CHECK(bench.gateway.has_data());
  // The controller goes on talking, but without its readings.
  for (int i = 0; i < 30; i++)
    bench.broadcast(true);
  bench.gateway.tick(bench.now);
  CHECK(bench.gateway.online() && !bench.gateway.has_data());
  CHECK(bench.gateway.setting(48) != nullptr);
  // The gateway says again that it is there, but not with every broadcast.
  for (int i = 0; i < 30; i++) {
    bench.broadcast(true);
    bench.gateway.tick(bench.now);
  }
  const int introductions = bench.count(frame_type::START_MASTER);
  CHECK(introductions >= 2 && introductions <= 4);
  bench.broadcast(false);
  CHECK(bench.gateway.has_data());
}

void test_a_part_of_the_table_is_not_the_table() {
  current = "a part of the table is not the table";
  Bench bench(Mode::READ_ONLY);
  bench.broadcasts(10);
  CHECK(bench.count(frame_type::GET_SETTINGS) == 1);
  // The settings change. The gateway's question is lost, and what it hears instead is an answer
  // with the first ten settings, which somebody else has asked for.
  bench.value(69) = 31;
  bench.counter++;
  bench.lose = 1;
  bench.broadcast();
  CHECK(bench.count(frame_type::GET_SETTINGS) == 2);
  Bytes part{10, 0};
  part.insert(part.end(), bench.table.begin() + 2, bench.table.begin() + 32);
  bench.say(from_controller(frame_type::SETTINGS, part), 100);
  CHECK(bench.gateway.setting(69)->value == 30);
  bench.broadcasts(8);
  CHECK(bench.gateway.setting(69)->value == 31);
  CHECK(bench.count(frame_type::GET_SETTINGS) == 3);
}

void test_somebody_elses_acknowledgement() {
  current = "somebody else's acknowledgement";
  Bench bench(Mode::READ_WRITE);
  bench.broadcasts(4);
  // The command is lost on the way. Then the panel changes something, and the controller
  // acknowledges that: it is not the command that has arrived.
  bench.lose = 1;
  bench.gateway.command(143, 3, bench.now);
  bench.broadcast();
  CHECK(bench.count(frame_type::SET_SETTING) == 1);
  bench.say(from_controller(0x0A, {}, address::PANEL), 150);
  bench.say(Frame{address::CONTROLLER, address::PANEL, frame_type::SET_SETTING, {1, 69, 31}}, 5);
  bench.say(from_controller(frame_type::SETTING_ACCEPTED, {}), 90);
  CHECK(bench.results.empty());
  bench.broadcasts(2);
  CHECK(bench.results.size() == 1 && bench.results[0].success);
  CHECK(bench.count(frame_type::SET_SETTING) == 2 && bench.gateway.repeated_changes() == 1);
}

void test_asks_again_at_leisure() {
  current = "asks again at leisure";
  // A controller that does not answer is not asked with every broadcast.
  Bench bench(Mode::READ_ONLY);
  bench.lose = 1000;
  bench.broadcasts(40);
  const int asked = bench.count(frame_type::GET_SETTINGS);
  CHECK(asked >= 7 && asked <= 9);
  CHECK(bench.gateway.unanswered() + 1 >= static_cast<uint32_t>(asked));
  CHECK(bench.gateway.settings_known() == 0);
}

void test_settings_that_are_gone() {
  current = "settings that are gone";
  Bench bench(Mode::READ_ONLY);
  bench.broadcasts(10);
  CHECK(bench.gateway.setting(100) != nullptr);
  // The controller no longer has a setting: its entry reads as three bytes of nothing.
  bench.table[2 + 100 * 3] = bench.table[3 + 100 * 3] = bench.table[4 + 100 * 3] = 0xFF;
  bench.counter++;
  bench.broadcasts(2);
  CHECK(bench.gateway.setting(100) == nullptr && bench.gateway.settings_known() == 179);
}

}  // namespace

int main() {
  test_frames();
  test_sensor_data();
  test_state_names();
  test_cut_messages();
  test_versions_and_settings();
  test_answers_when_asked();
  test_reads_settings_when_they_change();
  test_changes_a_setting();
  test_refuses_what_the_controller_would_not_take();
  test_repeats_a_lost_change();
  test_gives_up_and_tells();
  test_the_newest_value_wins();
  test_commands();
  test_talks_only_when_the_floor_is_free();
  test_listening_is_silent();
  test_settings_without_a_counter();
  test_keeps_quiet_after_late_bytes();
  test_readings_for_the_module_alone();
  test_old_readings_are_not_shown();
  test_a_part_of_the_table_is_not_the_table();
  test_somebody_elses_acknowledgement();
  test_asks_again_at_leisure();
  test_settings_that_are_gone();
  if (failures == 0)
    std::printf("all passed\n");
  return failures == 0 ? 0 : 1;
}
