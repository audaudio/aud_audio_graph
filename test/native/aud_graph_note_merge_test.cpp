// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of the node aud.graph.note_merge: first its rules without
// a graph, against a model and against recorded output, then the node between
// what plays it and a recorder.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_graph_note_merge_rules.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

constexpr uint32_t kEveryChannel = 0xFFFF;

// The words of a packet; a MIDI 1.0 packet has a second word of zero.
using Packet = std::pair<uint32_t, uint32_t>;
using Packets = std::vector<Packet>;

uint32_t on(uint32_t channel, uint32_t note, uint32_t velocity = 100) {
  return aud_ump_midi1_word(0, 0x90 | channel, note, velocity);
}
uint32_t off(uint32_t channel, uint32_t note, uint32_t velocity = 64) {
  return aud_ump_midi1_word(0, 0x80 | channel, note, velocity);
}
Packet note2(bool isOn, uint32_t channel, uint32_t note, uint32_t velocity,
             uint32_t group = 0) {
  uint32_t words[2];
  aud_ump_midi2_note(group, channel, isOn, note, velocity, 0, 0, words);
  return {words[0], words[1]};
}

bool isOn(const Packet& p) { return aud_ump_is_note_on(p.first, p.second); }
bool isOff(const Packet& p) { return aud_ump_is_note_off(p.first, p.second); }
uint32_t toneOf(uint32_t word0) { return word0 >> 8 & 0x000F0F7Fu; }

// The rules and what left them.
struct Rules {
  aud::NoteMergeRules rules;
  bool taken = true;

  Packets take(uint32_t input, Packet packet,
               uint32_t retrigger = kEveryChannel) {
    const uint32_t words[2] = {packet.first, packet.second};
    Packets left;
    taken = rules.take(input, words, retrigger,
                       [&left](const uint32_t* w, uint32_t count) {
                         left.push_back({w[0], count > 1 ? w[1] : 0});
                       });
    return left;
  }
  Packets take(uint32_t input, uint32_t word0,
               uint32_t retrigger = kEveryChannel) {
    return take(input, Packet(word0, 0), retrigger);
  }
};

// The same rules, written to be read: who holds each tone.
struct Model {
  std::map<uint32_t, std::set<uint32_t>> holders;

  Packets take(uint32_t input, Packet p, uint32_t retrigger) {
    const uint32_t tone = toneOf(p.first);
    const bool sounds = holders.count(tone) > 0;
    if (isOn(p)) {
      holders[tone].insert(input);
      if (!sounds) return {p};
      if ((retrigger >> aud_ump_channel(p.first) & 1) == 0) return {};
      return {ending(p, tone), p};
    }
    if (isOff(p)) {
      if (!sounds) return {p};
      holders[tone].erase(input);
      if (!holders[tone].empty()) return {};
      holders.erase(tone);
      return {p};
    }
    Packets left;
    const uint32_t controller = p.first >> 8 & 0x7F;
    if (aud_ump_status(p.first) == AUD_UMP_STATUS_CONTROL_CHANGE &&
        (controller == 120 || controller >= 123)) {
      for (auto it = holders.begin(); it != holders.end();) {
        if (it->first >> 8 != tone >> 8) {
          ++it;
          continue;
        }
        left.push_back(ending(p, it->first));
        it = holders.erase(it);
      }
    }
    left.push_back(p);
    return left;
  }

  static Packet ending(const Packet& like, uint32_t tone) {
    const uint32_t group = tone >> 16;
    const uint32_t channel = tone >> 8 & 0xF;
    if (aud_ump_message_type(like.first) == AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE) {
      return note2(false, channel, tone & 0x7F, 0x8000, group);
    }
    return {aud_ump_midi1_word(group, 0x80 | channel, tone & 0x7F, 64), 0};
  }
};

// The tones that sound behind the rules, by what left them.
struct Sounding {
  std::set<uint32_t> tones;
  uint32_t doubled = 0;  // note ons of a tone that sounded

  void hear(const Packets& packets) {
    for (const Packet& p : packets) {
      if (isOn(p) && !tones.insert(toneOf(p.first)).second) doubled += 1;
      if (isOff(p)) tones.erase(toneOf(p.first));
    }
  }
};

}  // namespace

// ############################################################################
// The rules without a graph

AUD_TEST(note_merge_rules_follow_the_model) {
  std::mt19937 random(20261230);
  const auto below = [&random](uint32_t n) {
    return static_cast<uint32_t>(random() % n);
  };
  Rules rules;
  Model model;
  Sounding sounding;
  uint32_t retrigger = kEveryChannel;
  uint32_t differing = 0;
  uint32_t open = 0;
  for (uint32_t i = 0; i < 100000; ++i) {
    if (below(50) == 0) retrigger = below(1 << 16);
    const uint32_t input = below(8);
    const uint32_t channel = below(3);
    const uint32_t note = 60 + below(6);
    const uint32_t group = below(10) == 0 ? 1 : 0;
    const bool second = below(2) == 0;
    Packet packet;
    const uint32_t kind = below(100);
    if (kind < 90) {
      // Every eighth note on has a velocity of zero.
      const bool noteOn = kind < 46;
      const uint32_t velocity = below(8) == 0 ? 0 : 1 + below(127);
      packet = second ? note2(noteOn, channel, note, velocity << 9, group)
                      : Packet(aud_ump_midi1_word(
                                   group, (noteOn ? 0x90 : 0x80) | channel,
                                   note, velocity),
                               0);
    } else {
      // Controllers around those that end notes, or pressure of a note.
      const uint32_t controller = kind < 94 ? 118 + below(10) : 60;
      const uint32_t status = kind < 94 ? 0xB : 0xA;
      packet = second ? Packet(aud_ump_midi2_word0(group, status, channel,
                                                   controller, 0),
                               below(1000))
                      : Packet(aud_ump_midi1_word(group, status << 4 | channel,
                                                  controller, below(128)),
                               0);
    }
    Packets left = rules.take(input, packet, retrigger);
    Packets expected = model.take(input, packet, retrigger);
    sounding.hear(left);
    // The note offs of one mode message come in any order, before it.
    if (left.size() > 2) std::sort(left.begin(), left.end() - 1);
    if (expected.size() > 2) std::sort(expected.begin(), expected.end() - 1);
    if (left != expected) differing += 1;
    if (sounding.tones.size() != model.holders.size()) open += 1;
    if (i % 500 != 0) continue;
    // From here on every input lets go: nothing sounds behind the rules.
    Rules rest = rules;
    Sounding after = sounding;
    for (const auto& [tone, holders] : model.holders) {
      for (const uint32_t holder : holders) {
        after.hear(rest.take(holder, Model::ending({0x20000000u, 0}, tone),
                             retrigger));
      }
    }
    if (!after.tones.empty() || rest.rules.numHolds() != 0) open += 1;
  }
  AUD_CHECK(differing == 0);
  AUD_CHECK(open == 0);
  AUD_CHECK(sounding.doubled == 0);
}

namespace {

struct Sequence {
  const char* name;
  uint32_t retrigger;
  std::vector<std::pair<uint32_t, uint32_t>> in;  // an input and a word
  std::vector<uint32_t> out;
};

// What MidiNoteMatrix of aud_midi_state_matrix 1.1.0 hands on for the same
// words in one stream. Every input holds a tone once at most and ends only
// what it holds, or what nobody holds: there both follow the same rules.
const std::vector<Sequence>& recorded() {
  static const std::vector<Sequence> sequences = {
      {"one source", 0xFFFF,
       {{0, 0x20903C64}, {0, 0x20803C1E}},
       {0x20903C64, 0x20803C1E}},
      {"two sources, struck again", 0xFFFF,
       {{0, 0x20903C64}, {1, 0x20903C32}, {0, 0x20803C0A}, {1, 0x20803C14}},
       {0x20903C64, 0x20803C40, 0x20903C32, 0x20803C14}},
      {"two sources, dropped", 0x0,
       {{0, 0x20903C64}, {1, 0x20903C32}, {0, 0x20803C0A}, {1, 0x20803C14}},
       {0x20903C64, 0x20803C14}},
      {"three sources hand a tone over", 0x0,
       {{0, 0x20903C64}, {1, 0x20903C5A}, {0, 0x20803C01}, {2, 0x20903C50},
        {1, 0x20803C02}, {0, 0x20903C46}, {2, 0x20803C03}, {0, 0x20803C04},
        {0, 0x20903C3C}, {0, 0x20803C05}},
       {0x20903C64, 0x20803C04, 0x20903C3C, 0x20803C05}},
      {"the switch of each channel", 0x1,
       {{0, 0x20903C64}, {0, 0x20913C64}, {1, 0x20903C5A}, {1, 0x20913C5A},
        {0, 0x20803C01}, {0, 0x20813C02}, {1, 0x20803C03}, {1, 0x20813C04}},
       {0x20903C64, 0x20913C64, 0x20803C40, 0x20903C5A, 0x20803C03,
        0x20813C04}},
      {"a velocity of zero ends a tone", 0xFFFF,
       {{0, 0x20903C64}, {1, 0x20903C5A}, {1, 0x20903C00}, {0, 0x20903C00}},
       {0x20903C64, 0x20803C40, 0x20903C5A, 0x20903C00}},
      {"all notes off", 0xFFFF,
       {{0, 0x20903C64}, {1, 0x2090405A}, {1, 0x20903C50}, {2, 0x20913E46},
        {3, 0x20B07B00}, {0, 0x20903C3C}, {0, 0x20803C01}, {2, 0x20813E02}},
       {0x20903C64, 0x2090405A, 0x20803C40, 0x20903C50, 0x20913E46, 0x20803C40,
        0x20804040, 0x20B07B00, 0x20903C3C, 0x20803C01, 0x20813E02}},
      {"all sound off and the modes", 0x0,
       {{0, 0x20903C64}, {1, 0x20B07800}, {0, 0x20903D63}, {1, 0x20B07C00},
        {0, 0x20903E62}, {1, 0x20B07D00}, {0, 0x20903F61}, {1, 0x20B07E01},
        {0, 0x20904060}, {1, 0x20B07F00}},
       {0x20903C64, 0x20803C40, 0x20B07800, 0x20903D63, 0x20803D40, 0x20B07C00,
        0x20903E62, 0x20803E40, 0x20B07D00, 0x20903F61, 0x20803F40, 0x20B07E01,
        0x20904060, 0x20804040, 0x20B07F00}},
      {"what is no note", 0xFFFF,
       {{0, 0x20903C64}, {1, 0x20B0407F}, {0, 0x20B07900}, {2, 0x20B07A00},
        {1, 0x20E00102}, {1, 0x20D00700}, {1, 0x20C00800}, {1, 0x20A03C09},
        {0, 0x20803C40}, {1, 0x20B04000}},
       {0x20903C64, 0x20B0407F, 0x20B07900, 0x20B07A00, 0x20E00102, 0x20D00700,
        0x20C00800, 0x20A03C09, 0x20803C40, 0x20B04000}},
      {"a note off nobody waits for", 0xFFFF,
       {{0, 0x20803C0B}, {0, 0x20903C64}, {1, 0x20B07B00}, {0, 0x20803C0C}},
       {0x20803C0B, 0x20903C64, 0x20803C40, 0x20B07B00, 0x20803C0C}},
  };
  return sequences;
}

}  // namespace

AUD_TEST(note_merge_rules_give_what_the_matrix_of_one_stream_gives) {
  for (const Sequence& sequence : recorded()) {
    Rules rules;
    std::vector<uint32_t> out;
    for (const auto& [input, word] : sequence.in) {
      for (const Packet& p : rules.take(input, word, sequence.retrigger)) {
        out.push_back(p.first);
      }
    }
    AUD_CHECK_MSG(out == sequence.out, sequence.name);
  }
}

AUD_TEST(note_merge_rules_keep_a_hold_as_a_flag) {
  Rules rules;
  AUD_CHECK(rules.take(0, on(0, 60)) == Packets({{on(0, 60), 0}}));
  AUD_CHECK(rules.take(0, on(0, 60, 90)) ==
            Packets({{off(0, 60), 0}, {on(0, 60, 90), 0}}));
  // Two note ons of one input end with one note off.
  AUD_CHECK(rules.take(0, off(0, 60, 1)) == Packets({{off(0, 60, 1), 0}}));
  AUD_CHECK(rules.rules.numHolds() == 0);
}

AUD_TEST(note_merge_rules_end_the_tones_in_the_order_they_began) {
  Rules rules;
  rules.take(0, on(0, 60));
  rules.take(0, on(0, 64));
  rules.take(1, on(0, 60));
  // The one who began the tone lets go; it began first all the same.
  AUD_CHECK(rules.take(0, off(0, 60)).empty());
  const uint32_t allOff = aud_ump_midi1_word(0, 0xB0, 123, 0);
  AUD_CHECK(rules.take(2, allOff) ==
            Packets({{off(0, 60), 0}, {off(0, 64), 0}, {allOff, 0}}));
  AUD_CHECK(rules.rules.numHolds() == 0);
}

AUD_TEST(note_merge_rules_drop_a_note_off_of_who_holds_nothing) {
  Rules rules;
  rules.take(0, on(0, 60));
  AUD_CHECK(rules.take(1, off(0, 60)).empty());
  AUD_CHECK(rules.take(0, off(0, 60)) == Packets({{off(0, 60), 0}}));
  // Nobody holds it now: the same note off passes.
  AUD_CHECK(rules.take(1, off(0, 60)) == Packets({{off(0, 60), 0}}));
}

AUD_TEST(note_merge_rules_take_both_kinds_of_midi_as_one_tone) {
  Rules rules;
  const Packet on2 = note2(true, 0, 60, 0x9000);
  const Packet off2 = note2(false, 0, 60, 0x1000);
  rules.take(0, on(0, 60));
  // The note off in between is of the kind of the note on behind it.
  AUD_CHECK(rules.take(1, on2) ==
            Packets({note2(false, 0, 60, 0x8000), on2}));
  AUD_CHECK(rules.take(2, on(0, 60, 9)) ==
            Packets({{off(0, 60), 0}, {on(0, 60, 9), 0}}));
  AUD_CHECK(rules.take(0, off2).empty());
  AUD_CHECK(rules.take(1, off(0, 60)).empty());
  AUD_CHECK(rules.take(2, off2) == Packets({off2}));
  // Another group is another tone.
  const Packet other = note2(true, 0, 60, 0x9000, 5);
  rules.take(0, on(0, 60));
  AUD_CHECK(rules.take(0, other) == Packets({other}));
  // All notes off in MIDI 2.0 ends its own group, in its own kind.
  const Packet all = {aud_ump_midi2_word0(5, 0xB, 0, 123, 0), 0};
  AUD_CHECK(rules.take(3, all) ==
            Packets({note2(false, 0, 60, 0x8000, 5), all}));
  AUD_CHECK(rules.rules.numHolds() == 1);
}

AUD_TEST(note_merge_rules_refuse_what_they_cannot_hold) {
  Rules rules;
  for (uint32_t note = 0; note < 128; ++note) {
    rules.take(0, on(0, note));
    rules.take(1, on(0, note));
  }
  AUD_CHECK(rules.rules.numHolds() == aud::NoteMergeRules::kMaxHolds);
  AUD_CHECK(rules.taken);
  // A hold more, of a tone that sounds or of a new one, is refused; the
  // note on of an input that holds the tone needs none.
  AUD_CHECK(rules.take(2, on(0, 60)).empty() && !rules.taken);
  AUD_CHECK(rules.take(2, on(1, 60)).empty() && !rules.taken);
  AUD_CHECK(rules.take(1, on(0, 60)).size() == 2 && rules.taken);
  for (uint32_t note = 0; note < 128; ++note) {
    AUD_CHECK(rules.take(0, off(0, note)).empty());
    AUD_CHECK(rules.take(1, off(0, note)).size() == 1);
  }
  AUD_CHECK(rules.take(2, on(1, 60)).size() == 1);
  rules.rules.clear();
  AUD_CHECK(rules.rules.numHolds() == 0);
}

// ############################################################################
// The node in a graph

namespace {

// What arrived at a recorder: when, counted from the first block, and what.
struct Heard {
  int64_t frame;
  uint32_t word0;

  bool operator==(const Heard& other) const {
    return frame == other.frame && word0 == other.word0;
  }
};
using Arrivals = std::vector<Heard>;

// A note merge in front of a recorder, played by the control side.
struct MergeFixture {
  Fixture f;
  uint32_t block;
  int32_t merge;
  int32_t target;
  const void* recorder;
  int64_t position = 0;

  explicit MergeFixture(uint32_t frames = 64)
      : f(0, 1, frames), block(frames) {
    merge = f.node(AUD_GRAPH_NOTE_MERGE_TYPE_ID);
    target = f.node("aud.test.recorder");
    recorder = g_recorders.back();
    f.commit([&] {
      f.connect(target, AUD_GRAPH_NODE);
      aud_graph_connect_events(f.graph, merge, 0, target, 0);
    });
    aud_graph_start(f.graph);
  }

  void strikeAgain(uint32_t channels) {
    AUD_CHECK(aud_graph_set_param(f.graph, merge,
                                  AUD_NOTE_MERGE_PARAM_RETRIGGER,
                                  static_cast<float>(channels), 0) == AUD_OK);
  }

  // Sends a word to an input (from 0 on), at once or at a frame.
  void send(uint32_t input, uint32_t word0, int64_t frame = -1,
            uint32_t id = 0) {
    const AudEvent event = aud_event_ump(&word0, 1, 0, input);
    const AudTimestamp at = atSample(frame);
    AUD_CHECK(aud_graph_send_event(f.graph, merge, &event,
                                   frame < 0 ? nullptr : &at, id) == AUD_OK);
  }

  void render(uint32_t blocks = 1) {
    for (uint32_t i = 0; i < blocks; ++i) {
      f.render(block);
      position += block;
    }
  }

  // What arrived since the last call.
  Arrivals heard() {
    Arrivals arrivals;
    for (const Record& r : g_records) {
      if (r.node != recorder) continue;
      AUD_CHECK(r.port == 0);
      arrivals.push_back({r.position + r.offset, r.word0});
    }
    g_records.clear();
    return arrivals;
  }

  // Renders one block and returns what arrived in it.
  Arrivals next() {
    render();
    return heard();
  }
};

constexpr uint32_t kBlocks[] = {64, 1000};

}  // namespace

AUD_TEST(note_merge_describes_an_input_per_source) {
  Fixture f;
  const AudNodeDescriptor* d =
      aud_graph_node_type_by_id(f.graph, AUD_GRAPH_NOTE_MERGE_TYPE_ID);
  AUD_CHECK(d != nullptr);
  if (d == nullptr) return;
  AUD_CHECK(d->num_event_inputs == AUD_NOTE_MERGE_NUM_INPUTS);
  AUD_CHECK(d->num_event_outputs == 1 && d->num_input_buses == 0 &&
            d->num_output_buses == 0);
  AUD_CHECK(std::string(d->event_inputs[0].id) == "in1");
  AUD_CHECK(std::string(d->event_inputs[63].id) == "in64");
  AUD_CHECK(std::string(d->event_inputs[63].name) == "Input 64");
  AUD_CHECK(d->num_params == AUD_NOTE_MERGE_NUM_PARAMS);
  AUD_CHECK(std::string(d->params[0].id) == "retrigger");
  AUD_CHECK(d->params[0].default_value == 65535.0f &&
            d->params[0].max_value == 65535.0f);
  AUD_CHECK((d->capabilities & AUD_NODE_CAP_PASSES_EVENTS) == 0);
}

AUD_TEST(note_merge_plays_a_tone_of_two_inputs_once) {
  for (const uint32_t frames : kBlocks) {
    MergeFixture m(frames);
    m.strikeAgain(0);
    // Sent in the reverse order of their times: they count when they sound.
    m.send(63, off(0, 60, 7), 2 * frames + 9);
    m.send(0, off(0, 60, 5), 2 * frames + 5);
    m.send(63, on(0, 60, 90), frames + 20);
    m.send(0, on(0, 60, 100), 30);
    m.render(4);
    AUD_CHECK(m.heard() ==
              Arrivals({{30, on(0, 60, 100)},
                        {2 * frames + 9, off(0, 60, 7)}}));
    m.strikeAgain(kEveryChannel);
    const int64_t start = m.position;
    m.send(63, off(0, 60, 7), start + 50);
    m.send(0, off(0, 60, 5), start + 40);
    m.send(63, on(0, 60, 90), start + 20);
    m.send(0, on(0, 60, 100), start + 10);
    m.render(2);
    AUD_CHECK(m.heard() == Arrivals({{start + 10, on(0, 60, 100)},
                                     {start + 20, off(0, 60)},
                                     {start + 20, on(0, 60, 90)},
                                     {start + 50, off(0, 60, 7)}}));
  }
}

AUD_TEST(note_merge_leaves_nothing_of_two_kinds_of_midi_behind) {
  // One source plays MIDI 2.0, the other MIDI 1.0: the note offs in between are
  // of the kind of the note on behind them. The target counts each tone once.
  MergeFixture m;
  for (uint32_t i = 0; i < 400; ++i) {
    const uint32_t note = i % 128;
    const uint32_t channel = i / 128;
    const Packet begin = note2(true, channel, note, 0x9000);
    const uint32_t words[2] = {begin.first, begin.second};
    const AudEvent on2 = aud_event_ump(words, 2, 0, 0);
    aud_graph_send_event(m.f.graph, m.merge, &on2, nullptr, 0);
    m.send(1, on(channel, note));
    m.send(0, off(channel, note));
    m.send(1, off(channel, note));
    m.render();
  }
  AUD_CHECK(m.heard().size() == 4 * 400);
  AUD_CHECK(m.f.stats().events_dropped == 0);
  aud_graph_stop(m.f.graph);
  aud_graph_start(m.f.graph);
  AUD_CHECK(m.next().empty());
}

AUD_TEST(note_merge_never_counts_what_was_taken_back) {
  MergeFixture m;
  m.send(0, on(0, 60), 10);
  m.send(1, on(0, 60, 90), 100, 7);
  m.send(0, off(0, 60, 5), 200);
  m.render();
  aud_graph_cancel(m.f.graph, m.merge, 7);
  m.render(4);
  AUD_CHECK(m.heard() == Arrivals({{10, on(0, 60)}, {200, off(0, 60, 5)}}));
}

AUD_TEST(note_merge_hands_a_tone_over_at_one_sample) {
  // Of what the control side sent the note off that ends a running note
  // comes first: the tone ends and begins, whatever the switch says and
  // whatever was sent first.
  for (const bool offFirst : {true, false}) {
    MergeFixture m;
    m.strikeAgain(0);
    m.send(0, on(0, 60), 10);
    m.render();
    if (offFirst) m.send(0, off(0, 60, 5), 100);
    m.send(1, on(0, 60, 90), 100);
    if (!offFirst) m.send(0, off(0, 60, 5), 100);
    m.render(2);
    AUD_CHECK(m.heard() == Arrivals({{10, on(0, 60)},
                                     {100, off(0, 60, 5)},
                                     {100, on(0, 60, 90)}}));
  }
}

AUD_TEST(note_merge_takes_what_nodes_emit_at_one_sample_in_their_order) {
  // The emitter that was created first runs first.
  for (const bool enderFirst : {true, false}) {
    MergeFixture m;
    m.strikeAgain(0);
    const int32_t first = m.f.node("aud.test.emitter");
    const int32_t second = m.f.node("aud.test.emitter");
    m.f.commit([&] {
      aud_graph_connect_events(m.f.graph, first, 0, m.merge, 0);
      aud_graph_connect_events(m.f.graph, second, 0, m.merge, 1);
    });
    const int32_t ender = enderFirst ? first : second;
    const int32_t beginner = enderFirst ? second : first;
    const auto play = [&m](int32_t node, uint32_t word, int64_t frame) {
      const AudEvent event = aud_event_ump(&word, 1, 0, 0);
      const AudTimestamp at = atSample(frame);
      aud_graph_send_event(m.f.graph, node, &event, &at, 0);
    };
    play(ender, on(0, 60), 10);
    play(ender, off(0, 60, 5), 100);
    play(beginner, on(0, 60, 90), 100);
    play(beginner, off(0, 60, 6), 150);
    m.render(4);
    if (enderFirst) {
      AUD_CHECK(m.heard() == Arrivals({{10, on(0, 60)},
                                       {100, off(0, 60, 5)},
                                       {100, on(0, 60, 90)},
                                       {150, off(0, 60, 6)}}));
    } else {
      // The other one held the tone already when this one let go.
      AUD_CHECK(m.heard() == Arrivals({{10, on(0, 60)}, {150, off(0, 60, 6)}}));
    }
  }
}

AUD_TEST(note_merge_ends_a_channel_for_every_input) {
  MergeFixture m;
  m.strikeAgain(0);
  m.send(0, on(0, 60));
  m.send(1, on(0, 60));
  m.send(1, on(0, 64));
  m.send(2, on(1, 60));
  m.next();
  const int64_t start = m.position;
  m.send(3, ccWord(123, 0), start + 9);
  AUD_CHECK(m.next() == Arrivals({{start + 9, off(0, 60)},
                                  {start + 9, off(0, 64)},
                                  {start + 9, ccWord(123, 0)}}));
  // The tracker of the engine keeps the notes: a tone begins again all the
  // same, and what the stop closes finds nothing held.
  m.send(0, on(0, 60, 70));
  AUD_CHECK(m.next() == Arrivals({{start + 64, on(0, 60, 70)}}));
}

AUD_TEST(note_merge_passes_what_is_no_note) {
  MergeFixture m;
  std::vector<uint32_t> words = {
      ccWord(64, 127), ccWord(121, 0), ccWord(64, 0),
      aud_ump_midi1_word(0, 0xE2, 1, 2), aud_ump_midi1_word(0, 0xC2, 9, 0),
      aud_ump_midi1_word(0, 0xA0, 60, 9), 0x10F20102u, 0x10F80000u};
  for (uint32_t i = 0; i < words.size(); ++i) m.send(i, words[i], 5);
  AudEvent control = aud_event_control_float(3, 0.5f, 0, 40);
  control.flags = AUD_EVENT_FLAG_LIVE;
  const AudTimestamp at = atSample(5);
  aud_graph_send_event(m.f.graph, m.merge, &control, &at, 0);
  m.render();
  AUD_CHECK(g_records.size() == words.size() + 1);
  for (uint32_t i = 0; i < words.size() && i < g_records.size(); ++i) {
    AUD_CHECK(g_records[i].word0 == words[i] && g_records[i].offset == 5 &&
              g_records[i].port == 0);
  }
  const Record& last = g_records.back();
  AUD_CHECK(last.type == AUD_EVENT_CONTROL && last.word0 == 3 &&
            last.port == 0 && last.flags == AUD_EVENT_FLAG_LIVE);
}

AUD_TEST(note_merge_turns_its_switch_at_a_sample) {
  MergeFixture m;
  AudEvent drop = aud_event_param(AUD_NOTE_MERGE_PARAM_RETRIGGER, 2.0f, 0, 0);
  const AudTimestamp at = atSample(30);
  aud_graph_send_event(m.f.graph, m.merge, &drop, &at, 0);
  m.send(0, on(0, 60, 1), 10);
  m.send(1, on(0, 60, 2), 29);
  m.send(2, on(0, 60, 3), 30);
  m.send(0, on(1, 60, 4), 40);
  m.send(1, on(1, 60, 5), 41);
  AUD_CHECK(m.next() == Arrivals({{10, on(0, 60, 1)},
                                  {29, off(0, 60)},
                                  {29, on(0, 60, 2)},
                                  {40, on(1, 60, 4)},
                                  {41, off(1, 60)},
                                  {41, on(1, 60, 5)}}));
}

AUD_TEST(note_merge_ends_every_tone_with_a_stop_and_with_itself) {
  for (const uint32_t frames : kBlocks) {
    for (const bool removed : {false, true}) {
      MergeFixture m(frames);
      m.strikeAgain(0);
      m.send(0, on(0, 60));
      m.send(1, on(0, 60));
      m.send(1, on(0, 64));
      AUD_CHECK(m.next().size() == 2);
      if (removed) {
        m.f.commit([&] { aud_graph_remove_node(m.f.graph, m.merge); });
        AUD_CHECK(m.next() == Arrivals({{frames, off(0, 60)},
                                        {frames, off(0, 64)}}));
        continue;
      }
      // The engine closes the notes of the target and those of the node,
      // whose note offs the target gets as well.
      aud_graph_stop(m.f.graph);
      aud_graph_start(m.f.graph);
      const Arrivals ends = m.next();
      AUD_CHECK(ends.size() == 4);
      for (const Heard& h : ends) AUD_CHECK((h.word0 >> 20 & 0xF) == 0x8);
      // Nothing is held behind it: the next note on is a first one.
      m.send(2, on(0, 60, 80));
      AUD_CHECK(m.next() == Arrivals({{2 * frames, on(0, 60, 80)}}));
    }
  }
}

AUD_TEST(note_merge_goes_on_when_a_source_goes) {
  MergeFixture m;
  m.strikeAgain(0);
  AudEventSource* source = makeSource(
      m.f, m.merge, AUD_SOURCE_TIMING_IMMEDIATE, 0, 0, 1);
  m.send(0, on(0, 60));
  m.send(0, on(0, 62));
  pushWord(source, on(0, 62));
  pushWord(source, on(0, 64));
  AUD_CHECK(m.next().size() == 3);
  // It ends the tone it held alone; the one both held and the one only the
  // first input held go on.
  aud_event_source_release(source);
  AUD_CHECK(m.next() == Arrivals({{64, off(0, 64)}}));
  m.send(0, off(0, 62, 3));
  m.send(0, off(0, 60, 3));
  AUD_CHECK(m.next() ==
            Arrivals({{128, off(0, 62, 3)}, {128, off(0, 60, 3)}}));
}

AUD_TEST(note_merge_goes_on_when_a_connection_goes) {
  MergeFixture m;
  m.strikeAgain(0);
  const int32_t first = m.f.node("aud.test.emitter");
  const int32_t second = m.f.node("aud.test.emitter");
  m.f.commit([&] {
    aud_graph_connect_events(m.f.graph, first, 0, m.merge, 0);
    aud_graph_connect_events(m.f.graph, second, 0, m.merge, 1);
  });
  const auto play = [&m](int32_t node, uint32_t word) {
    const AudEvent event = aud_event_ump(&word, 1, 0, 0);
    aud_graph_send_event(m.f.graph, node, &event, nullptr, 0);
  };
  play(first, on(0, 60));
  play(first, on(0, 62));
  play(second, on(0, 62));
  AUD_CHECK(m.next().size() == 2);
  m.f.commit([&] {
    aud_graph_disconnect_events(m.f.graph, first, 0, m.merge, 0);
  });
  AUD_CHECK(m.next() == Arrivals({{64, off(0, 60)}}));
  // An emitter that is removed hands on the note off it gets.
  m.f.commit([&] { aud_graph_remove_node(m.f.graph, second); });
  AUD_CHECK(m.next() == Arrivals({{128, off(0, 62)}}));
}

AUD_TEST(note_merge_ends_what_a_closed_input_held_alone) {
  MergeFixture m;
  m.strikeAgain(0);
  m.send(1, on(0, 60));
  m.send(2, on(0, 60));
  m.send(2, on(0, 64));
  m.next();
  AUD_CHECK(aud_graph_close_notes(m.f.graph, m.merge, 2) == AUD_OK);
  AUD_CHECK(m.next() == Arrivals({{64, off(0, 64)}}));
  m.send(1, off(0, 60, 3));
  AUD_CHECK(m.next() == Arrivals({{128, off(0, 60, 3)}}));
}

AUD_TEST(note_merge_leaves_no_tone_open_while_the_graph_is_edited) {
  // Blocks render on a thread of their own while the control side plays
  // eight inputs, closes some, takes connections away and brings them back.
  MergeFixture m;
  int32_t emitters[2];
  for (int32_t& emitter : emitters) {
    emitter = m.f.node("aud.test.emitter");
  }
  const auto wire = [&m, &emitters](uint32_t i, bool connected) {
    m.f.commit([&] {
      if (connected) {
        aud_graph_connect_events(m.f.graph, emitters[i], 0, m.merge, i);
      } else {
        aud_graph_disconnect_events(m.f.graph, emitters[i], 0, m.merge, i);
      }
    });
  };
  bool wired[2] = {true, true};
  for (uint32_t i = 0; i < 2; ++i) wire(i, true);
  std::atomic<bool> stop{false};
  std::thread audio([&] {
    while (!stop.load(std::memory_order_acquire)) {
      m.f.render(64);
      std::this_thread::yield();
    }
  });
  std::mt19937 random(7);
  for (int i = 0; i < 4000; ++i) {
    const uint32_t input = random() % 8;
    const uint32_t note = 60 + random() % 4;
    const uint32_t word = random() % 2 == 0 ? on(0, note) : off(0, note);
    AudEvent event = aud_event_ump(&word, 1, 0, input < 2 ? 0 : input);
    const int32_t node = input < 2 ? emitters[input] : m.merge;
    aud_graph_send_event(m.f.graph, node, &event, nullptr, 0);
    if (i % 97 == 0) {
      aud_graph_close_notes(m.f.graph, m.merge, random() % 8);
    }
    if (i % 61 == 0) {
      const uint32_t which = random() % 2;
      wired[which] = !wired[which];
      wire(which, wired[which]);
    }
    if (i % 16 == 0) std::this_thread::yield();
    m.f.takeAll();
  }
  stop.store(true, std::memory_order_release);
  audio.join();
  // Every source goes, without a stop of the graph, which would close the
  // notes of the target whatever the node does.
  for (uint32_t i = 0; i < 2; ++i) {
    if (wired[i]) wire(i, false);
  }
  for (uint32_t i = 0; i < 8; ++i) {
    m.f.render(64);
    AUD_CHECK(aud_graph_close_notes(m.f.graph, m.merge, i) == AUD_OK);
  }
  for (int i = 0; i < 4; ++i) m.f.render(64);
  Sounding sounding;
  for (const Record& r : g_records) {
    if (r.node == m.recorder) sounding.hear({{r.word0, r.word1}});
  }
  AUD_CHECK(sounding.tones.empty());
  AUD_CHECK(sounding.doubled == 0);
  AUD_CHECK(m.f.stats().realtime_violations == 0);
}

AUD_TEST(note_merge_takes_no_more_notes_than_the_engine_keeps) {
  MergeFixture m;
  m.strikeAgain(0);
  for (uint32_t note = 0; note < 128; ++note) {
    m.send(0, on(0, note));
    m.send(1, on(0, note));
  }
  m.send(2, on(1, 60));
  AUD_CHECK(m.next().size() == 128);
  uint32_t refused = 0;
  for (const AudGraphNotification& n : m.f.takeAll()) {
    const bool full = n.type == AUD_NOTIFY_DIAGNOSTIC && n.node == m.merge;
    if (full) refused += n.count;
  }
  AUD_CHECK(refused == 1);
  for (uint32_t note = 0; note < 128; ++note) {
    m.send(0, off(0, note));
    m.send(1, off(0, note));
  }
  AUD_CHECK(m.next().size() == 128);
  aud_graph_stop(m.f.graph);
  aud_graph_start(m.f.graph);
  AUD_CHECK(m.next().empty());
}

AUD_TEST(note_merge_keeps_the_time_of_a_target_with_latency) {
  // A recorder whose audio runs through 100 frames of latency gets a timed
  // note 100 frames early, with the merge in front of it or without.
  for (const bool merged : {false, true}) {
    Fixture f(0, 1, 64);
    const int32_t merge = f.node(AUD_GRAPH_NOTE_MERGE_TYPE_ID);
    const int32_t target = f.node("aud.test.recorder");
    const void* recorder = g_recorders.back();
    const int32_t delay = f.node("aud.test.delay");
    f.commit([&] {
      f.connect(target, delay);
      f.connect(delay, AUD_GRAPH_NODE);
      aud_graph_connect_events(f.graph, merge, 0, target, 0);
    });
    aud_graph_start(f.graph);
    const uint32_t word = on(0, 60);
    const AudEvent event = aud_event_ump(&word, 1, 0, merged ? 9 : 0);
    const AudTimestamp at = atSample(300);
    aud_graph_send_event(f.graph, merged ? merge : target, &event, &at, 0);
    for (int i = 0; i < 6; ++i) f.render(64);
    AUD_CHECK(g_records.size() == 1);
    if (g_records.empty()) continue;
    AUD_CHECK(g_records[0].node == recorder);
    AUD_CHECK(g_records[0].position + g_records[0].offset == 200);
  }
}
