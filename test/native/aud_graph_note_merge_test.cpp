// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of the node aud.graph.note_merge: its rules without a graph
// - against a model of them, and against the rules for one stream where both
// say the same -, then the node between its sources and a recorder.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_graph_note_merge_rules.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

using Words = std::vector<uint32_t>;

uint32_t on(uint32_t note, uint32_t channel = 0, uint32_t velocity = 100) {
  return aud_ump_midi1_word(0, 0x90 | channel, note, velocity);
}
// A note off with a velocity of its own, to tell it from one the node makes.
uint32_t off(uint32_t note, uint32_t channel = 0, uint32_t velocity = 30) {
  return aud_ump_midi1_word(0, 0x80 | channel, note, velocity);
}
// The note off the node makes.
uint32_t made(uint32_t note, uint32_t channel = 0) {
  return off(note, channel, 64);
}

// A message of one or two words.
struct Message {
  uint32_t words[2];
};

Message midi2Note(bool down, uint32_t note, uint32_t channel = 0,
                  uint32_t velocity = 0x9000, uint32_t group = 0) {
  Message m{};
  aud_ump_midi2_note(group, channel, down, note, velocity, 0, 0, m.words);
  return m;
}

// Takes a message and returns what leaves, both words of each message.
std::vector<Words> take(aud::NoteMergeRules& rules, uint32_t input,
                        const Message& message) {
  std::vector<Words> left;
  rules.take(input, message.words, [&](const uint32_t* words) {
    left.emplace_back(words, words + aud_ump_word_count(words[0]));
  });
  return left;
}

// The same for a message of one word.
Words take(aud::NoteMergeRules& rules, uint32_t input, uint32_t word) {
  Words left;
  for (const Words& w : take(rules, input, Message{{word, 0}})) {
    AUD_CHECK(w.size() == 1);
    left.push_back(w[0]);
  }
  return left;
}

}  // namespace

// ############################################################################
// The rules against those of one stream

namespace {

// A message at an input and what leaves for it, with the switch on and off.
struct Step {
  uint32_t input;
  uint32_t word;
  Words struck;
  Words dropped;
};

void check(const std::string& name, const std::vector<Step>& steps) {
  for (const bool strikes : {true, false}) {
    aud::NoteMergeRules rules;
    // The switch of channel 1 alone.
    rules.setRetrigger(strikes ? 0xFFFF : 0xFFFE);
    for (size_t i = 0; i < steps.size(); ++i) {
      const Words left = take(rules, steps[i].input, steps[i].word);
      const std::string what = name + ", step " + std::to_string(i) +
                               (strikes ? ", struck" : ", dropped");
      AUD_CHECK_MSG(left == (strikes ? steps[i].struck : steps[i].dropped),
                    what.c_str());
    }
  }
}

}  // namespace

// Where every input holds a tone once at most and ends only what it holds, the
// inputs make no difference: what leaves is what the MidiNoteMatrix of
// aud_midi_state_matrix 1.1.0, which merges one stream, gives for the same
// messages. The table holds its answers.
AUD_TEST(note_merge_rules_agree_with_those_of_one_stream) {
  const Words none;
  check("one tone", {
      {0, on(60), {on(60)}, {on(60)}},
      {0, off(60), {off(60)}, {off(60)}},
  });
  check("two inputs", {
      {0, on(60), {on(60)}, {on(60)}},
      {1, on(60, 0, 90), {made(60), on(60, 0, 90)}, none},
      {0, off(60), none, none},
      {1, off(60, 0, 31), {off(60, 0, 31)}, {off(60, 0, 31)}},
  });
  check("three inputs", {
      {0, on(60), {on(60)}, {on(60)}},
      {1, on(60, 0, 90), {made(60), on(60, 0, 90)}, none},
      {2, on(60, 0, 80), {made(60), on(60, 0, 80)}, none},
      {1, off(60), none, none},
      {0, off(60, 0, 31), none, none},
      {2, off(60, 0, 32), {off(60, 0, 32)}, {off(60, 0, 32)}},
  });
  check("an input comes back", {
      {0, on(60), {on(60)}, {on(60)}},
      {1, on(60, 0, 90), {made(60), on(60, 0, 90)}, none},
      {0, off(60), none, none},
      {0, on(60, 0, 80), {made(60), on(60, 0, 80)}, none},
      {1, off(60, 0, 31), none, none},
      {0, off(60, 0, 32), {off(60, 0, 32)}, {off(60, 0, 32)}},
      {1, on(60), {on(60)}, {on(60)}},
      {1, off(60), {off(60)}, {off(60)}},
  });
  check("two tones", {
      {0, on(60), {on(60)}, {on(60)}},
      {0, on(64), {on(64)}, {on(64)}},
      {1, on(60, 0, 90), {made(60), on(60, 0, 90)}, none},
      {0, off(64), {off(64)}, {off(64)}},
      {0, off(60), none, none},
      {1, off(60, 0, 31), {off(60, 0, 31)}, {off(60, 0, 31)}},
  });
  check("a note off nobody waits for", {
      {0, off(60), {off(60)}, {off(60)}},
      {0, on(60), {on(60)}, {on(60)}},
      {0, off(60), {off(60)}, {off(60)}},
      {0, off(60, 0, 31), {off(60, 0, 31)}, {off(60, 0, 31)}},
  });
  check("velocity 0", {
      {0, on(60), {on(60)}, {on(60)}},
      {1, on(60, 0, 90), {made(60), on(60, 0, 90)}, none},
      {0, on(60, 0, 0), none, none},
      {1, on(60, 0, 0), {on(60, 0, 0)}, {on(60, 0, 0)}},
  });
  for (const uint32_t mode : {120u, 123u, 124u, 125u, 126u, 127u}) {
    const uint32_t all = ccWord(mode, 0);
    check("mode " + std::to_string(mode), {
        {0, on(60), {on(60)}, {on(60)}},
        {0, on(64), {on(64)}, {on(64)}},
        {1, on(60, 0, 90), {made(60), on(60, 0, 90)}, none},
        {1, on(60, 1), {on(60, 1)}, {on(60, 1)}},
        {2, all, {made(60), made(64), all}, {made(60), made(64), all}},
        {0, off(60), {off(60)}, {off(60)}},
        {1, off(60, 1), {off(60, 1)}, {off(60, 1)}},
        {1, on(60), {on(60)}, {on(60)}},
        {1, off(60), {off(60)}, {off(60)}},
    });
  }
  check("the order of the tones", {
      {0, on(60), {on(60)}, {on(60)}},
      {0, on(64), {on(64)}, {on(64)}},
      {1, on(60, 0, 90), {made(60), on(60, 0, 90)}, none},
      {0, off(60), none, none},
      {0, ccWord(123, 0),
       {made(60), made(64), ccWord(123, 0)},
       {made(60), made(64), ccWord(123, 0)}},
  });
  const auto same = [](uint32_t input, uint32_t word) {
    return Step{input, word, {word}, {word}};
  };
  check("what is no note", {
      same(0, on(60)), same(1, ccWord(64, 127)), same(1, ccWord(121, 0)),
      same(1, ccWord(122, 0)), same(1, ccWord(1, 5)), same(0, off(60)),
      same(1, ccWord(64, 0)),
  });
}

// ............................................................................
// Where the inputs make the difference

AUD_TEST(note_merge_rules_end_a_hold_with_one_note_off) {
  aud::NoteMergeRules rules;
  take(rules, 3, on(60));
  AUD_CHECK(take(rules, 3, on(60, 0, 90)) == Words({made(60), on(60, 0, 90)}));
  AUD_CHECK(rules.numHolds() == 1);
  AUD_CHECK(take(rules, 3, off(60)) == Words({off(60)}));
  AUD_CHECK(rules.numHolds() == 0);
}

AUD_TEST(note_merge_rules_drop_a_note_off_of_an_input_that_holds_nothing) {
  aud::NoteMergeRules rules;
  take(rules, 3, on(60));
  AUD_CHECK(take(rules, 4, off(60)).empty());
  AUD_CHECK(rules.numHolds() == 1);
  AUD_CHECK(take(rules, 3, off(60)) == Words({off(60)}));
}

AUD_TEST(note_merge_rules_take_both_kinds_of_midi_as_one_tone) {
  aud::NoteMergeRules rules;
  const Message on2 = midi2Note(true, 60);
  const Message made2 = midi2Note(false, 60, 0, 0x8000);
  const auto both = [](const Message& m) {
    return Words({m.words[0], m.words[1]});
  };
  take(rules, 0, on(60));
  // The note off that is made is of the kind of the note on behind it.
  AUD_CHECK(take(rules, 1, on2) == std::vector<Words>({both(made2), both(on2)}));
  AUD_CHECK(take(rules, 0, on(60)) == Words({made(60), on(60)}));
  // A tone that began in one kind ends in the other, velocity 0 included.
  AUD_CHECK(take(rules, 0, midi2Note(false, 60)).empty());
  const Message silent = midi2Note(true, 60, 0, 0);
  AUD_CHECK(take(rules, 1, silent) == std::vector<Words>({both(silent)}));
  AUD_CHECK(rules.numHolds() == 0);
  // The same key of another group is another tone.
  take(rules, 0, on(60));
  const Message other = midi2Note(true, 60, 0, 0x9000, 5);
  AUD_CHECK(take(rules, 0, other) == std::vector<Words>({both(other)}));
  // A mode message of MIDI 2.0 ends the tones in its kind.
  const Message all{{aud_ump_midi2_word0(0, AUD_UMP_STATUS_CONTROL_CHANGE, 0,
                                         123, 0),
                     0}};
  AUD_CHECK(take(rules, 9, all) == std::vector<Words>({both(made2), both(all)}));
  AUD_CHECK(rules.numHolds() == 1);
}

AUD_TEST(note_merge_rules_close_an_input_a_channel_or_all) {
  aud::NoteMergeRules rules;
  Words left;
  const auto emit = [&](const uint32_t* words) { left.push_back(words[0]); };
  take(rules, 0, on(60));
  take(rules, 1, on(60));
  take(rules, 1, on(64));
  take(rules, 1, midi2Note(true, 67));
  take(rules, 1, on(60, 5));
  // What another input holds goes on; the kind is that of the note on.
  rules.closeInput(1, emit);
  AUD_CHECK(left == Words({made(64), midi2Note(false, 67).words[0], made(60, 5)}));
  AUD_CHECK(rules.numHolds() == 1);
  left.clear();
  rules.closeInput(1, emit);
  AUD_CHECK(left.empty());
  take(rules, 2, on(60));
  take(rules, 2, on(60, 5));
  rules.closeChannel(0, 0, false, emit);
  AUD_CHECK(left == Words({made(60)}));
  AUD_CHECK(rules.numHolds() == 1);
  rules.clear();
  AUD_CHECK(left.size() == 1 && rules.numHolds() == 0);
  AUD_CHECK(take(rules, 0, on(60, 5)) == Words({on(60, 5)}));
}

AUD_TEST(note_merge_rules_refuse_a_note_on_beyond_their_holds) {
  aud::NoteMergeRules rules;
  const auto drop = [](const uint32_t*) {};
  for (uint32_t i = 0; i < aud::NoteMergeRules::kCapacity; ++i) {
    const uint32_t word = on(i % 128, i / 128);
    AUD_CHECK(rules.take(0, &word, drop));
  }
  const uint32_t more = on(60, 2);
  uint32_t left = 0;
  AUD_CHECK(!rules.take(0, &more, [&](const uint32_t*) { left += 1; }));
  AUD_CHECK(left == 0);
  // A tone that has its hold is struck again all the same.
  AUD_CHECK(take(rules, 0, on(60, 1)) == Words({made(60, 1), on(60, 1)}));
  AUD_CHECK(take(rules, 0, off(60, 1)) == Words({off(60, 1)}));
  AUD_CHECK(rules.take(0, &more, drop));
}

// ............................................................................
// The rules against a model

namespace {

// The rules once more, as short as they can be said.
struct Model {
  std::map<uint32_t, std::set<uint32_t>> holds;  // the inputs by tone
  std::vector<uint32_t> order;                   // the tones as they began
  uint32_t retrigger = 0xFFFF;

  static uint32_t tone(uint32_t word0) { return word0 & 0x0F0F7F00u; }

  void end(uint32_t t) {
    holds.erase(t);
    order.erase(std::find(order.begin(), order.end(), t));
  }

  std::vector<Words> take(uint32_t input, const Message& m) {
    const uint32_t w = m.words[0];
    const bool midi2 = w >> 28 == 4;
    const Words message(m.words, m.words + (midi2 ? 2 : 1));
    const auto close = [&](uint32_t t) {
      return midi2 ? Words({0x40800000u | t, 0x80000000u})
                   : Words({0x20800040u | t});
    };
    std::vector<Words> left;
    if (aud_ump_is_note_on(w, m.words[1])) {
      const bool sounds = holds.count(tone(w)) > 0;
      if (!sounds) order.push_back(tone(w));
      holds[tone(w)].insert(input);
      if (sounds && (retrigger >> (w >> 16 & 0xF) & 1) == 0) return left;
      if (sounds) left.push_back(close(tone(w)));
    } else if (aud_ump_is_note_off(w, m.words[1])) {
      if (holds.count(tone(w)) > 0) {
        holds[tone(w)].erase(input);
        if (!holds[tone(w)].empty()) return left;
        end(tone(w));
      }
    } else if ((w >> 8 & 0x7F) == 120 || (w >> 8 & 0x7F) >= 123) {
      for (const uint32_t t : std::vector<uint32_t>(order)) {
        if ((t ^ w) & 0x0F0F0000u) continue;
        left.push_back(close(t));
        end(t);
      }
    }
    left.push_back(message);
    return left;
  }
};

// The tones that sound behind the rules or the node.
struct Behind {
  std::set<uint32_t> tones;

  void hear(uint32_t word0, uint32_t word1) {
    if (aud_ump_is_note_on(word0, word1)) {
      // A tone never sounds twice at a time.
      AUD_CHECK(tones.insert(Model::tone(word0)).second);
    } else if (aud_ump_is_note_off(word0, word1)) {
      tones.erase(Model::tone(word0));
    }
  }
};

// A random message on three channels and six keys, of both kinds of MIDI.
Message randomMessage(std::mt19937& random) {
  const auto below = [&](uint32_t n) {
    return static_cast<uint32_t>(random() % n);
  };
  // Two channels of one group and one of another.
  const uint32_t place = below(3);
  const uint32_t group = place == 2 ? 1 : 0;
  const uint32_t channel = place == 1 ? 9 : 0;
  const uint32_t key = 60 + below(6);
  const uint32_t what = below(200);
  const bool midi2 = below(2) == 1;
  if (what < 6) {
    const uint32_t controllers[] = {120, 123, 126, 121, 64, 7};
    if (midi2) {
      return {{aud_ump_midi2_word0(group, AUD_UMP_STATUS_CONTROL_CHANGE,
                                   channel, controllers[what], 0),
               0x80000000u}};
    }
    return {{ccWord(controllers[what], 0, channel, group), 0}};
  }
  const bool down = what < 103;
  const uint32_t velocity = below(20) == 0 ? 0 : 1 + below(127);
  if (midi2) return midi2Note(down, key, channel, velocity << 9, group);
  return {{aud_ump_midi1_word(group, (down ? 0x90 : 0x80) | channel, key,
                              velocity),
           0}};
}

}  // namespace

AUD_TEST(note_merge_rules_equal_their_model) {
  aud::NoteMergeRules rules;
  Model model;
  Behind behind;
  std::mt19937 random(7);
  size_t most = 0;
  bool equal = true;
  for (uint32_t event = 0; event < 100000 && equal; ++event) {
    if (random() % 50 == 0) {
      model.retrigger = static_cast<uint32_t>(random() % 65536);
      rules.setRetrigger(model.retrigger);
    }
    const uint32_t input = static_cast<uint32_t>(random() % 8);
    const Message message = randomMessage(random);
    const std::vector<Words> left = take(rules, input, message);
    equal = left == model.take(input, message);
    for (const Words& w : left) behind.hear(w[0], w.size() > 1 ? w[1] : 0);
    size_t holds = 0;
    for (const auto& entry : model.holds) holds += entry.second.size();
    equal = equal && rules.numHolds() == holds;
    equal = equal && behind.tones.size() == model.holds.size();
    most = std::max(most, holds);
    // After any prefix a note off for every hold leaves no tone open.
    if (random() % 100 != 0) continue;
    aud::NoteMergeRules rest = rules;
    Behind open = behind;
    for (const auto& entry : model.holds) {
      for (const uint32_t holder : entry.second) {
        const uint32_t word = 0x20800000u | entry.first;
        for (const uint32_t w : take(rest, holder, word)) open.hear(w, 0);
      }
    }
    AUD_CHECK(open.tones.empty() && rest.numHolds() == 0);
  }
  AUD_CHECK(equal);
  // Tones were held by several inputs at once.
  AUD_CHECK(most > 40);
}

// ############################################################################
// The node

namespace {

// The merge between its sources and a recorder. Blocks of `frames` frames; the
// first event with a time can sound in the second one.
struct MergeFixture {
  Fixture f;
  uint32_t frames;
  int32_t merge;
  int32_t receiver;

  explicit MergeFixture(uint32_t frames = 64)
      : f(0, 1, frames),
        frames(frames),
        merge(f.node(AUD_GRAPH_NOTE_MERGE_TYPE_ID)),
        receiver(f.node("aud.test.recorder")) {
    AUD_CHECK(f.commit([&] {
      f.connect(receiver, AUD_GRAPH_NODE);
      aud_graph_connect_events(f.graph, merge, 0, receiver, 0);
    }) > 0);
    aud_graph_start(f.graph);
    f.render(frames);
    g_records.clear();
  }

  void retrigger(uint32_t channels) {
    AUD_CHECK(aud_graph_set_param(f.graph, merge,
                                  AUD_NOTE_MERGE_PARAM_RETRIGGER,
                                  static_cast<float>(channels), 0) == AUD_OK);
  }

  // Sends a message to an input, at a sample position or with the next block.
  void send(uint32_t input, uint32_t word, int64_t at = -1, uint32_t id = 0) {
    const AudEvent event = aud_event_ump(&word, 1, 0, input);
    const AudTimestamp time = atSample(at);
    AUD_CHECK(aud_graph_send_event(f.graph, merge, &event,
                                   at < 0 ? nullptr : &time, id) == AUD_OK);
  }

  // Renders a block and returns what arrived behind the node in it.
  Words render() {
    g_records.clear();
    f.render(frames);
    Words arrived;
    for (const Record& r : g_records) {
      AUD_CHECK(r.port == 0);
      arrived.push_back(r.word0);
    }
    return arrived;
  }
};

// What arrives, with its place on the timeline.
struct Heard {
  int64_t at;
  uint32_t word;
  bool operator==(const Heard& other) const {
    return at == other.at && word == other.word;
  }
};

std::vector<Heard> heard() {
  std::vector<Heard> all;
  for (const Record& r : g_records) {
    all.push_back({r.position + r.offset, r.word0});
  }
  return all;
}

}  // namespace

AUD_TEST(note_merge_describes_64_inputs_and_one_output) {
  Fixture f;
  const AudNodeDescriptor* d =
      aud_graph_node_type_by_id(f.graph, AUD_GRAPH_NOTE_MERGE_TYPE_ID);
  AUD_CHECK(d != nullptr);
  if (d == nullptr) return;
  AUD_CHECK(d->num_event_inputs == 64 && AUD_NOTE_MERGE_NUM_INPUTS == 64);
  std::set<std::string> ids;
  for (uint32_t i = 0; i < d->num_event_inputs; ++i) {
    const std::string number = std::to_string(i + 1);
    AUD_CHECK(d->event_inputs[i].id == "in" + number);
    AUD_CHECK(d->event_inputs[i].name == "Input " + number);
    AUD_CHECK(d->event_inputs[i].flags ==
              (AUD_EVENT_PORT_MIDI | AUD_EVENT_PORT_CONTROL));
    ids.insert(d->event_inputs[i].id);
  }
  AUD_CHECK(ids.size() == 64);
  AUD_CHECK(d->num_event_outputs == 1);
  AUD_CHECK(d->num_input_buses == 0 && d->num_output_buses == 0);
  AUD_CHECK(d->num_params == AUD_NOTE_MERGE_NUM_PARAMS);
  AUD_CHECK(std::string(d->params[0].id) == "retrigger");
  AUD_CHECK(d->params[0].default_value == 65535.0f);
  AUD_CHECK((d->params[0].flags & AUD_PARAM_STEPPED) != 0);
}

AUD_TEST(note_merge_passes_what_is_no_note_unchanged) {
  MergeFixture m;
  // Messages of one to four words, and an event that is no MIDI.
  const uint32_t messages[][4] = {
      {ccWord(64, 127), 0, 0, 0},       // a pedal
      {ccWord(121, 0), 0, 0, 0},        // reset all controllers
      {0x20C50700u, 0, 0, 0},           // a program change
      {0x20A03C09u, 0, 0, 0},           // a pressure of a key
      {0x20E20102u, 0, 0, 0},           // a pitch bend
      {0x10F80000u, 0, 0, 0},           // a clock
      {0x40603C00u, 0x12345678u, 0, 0},  // a per-note pitch bend
      {0x30061234u, 0x56789ABCu, 0, 0},  // seven bits of system exclusive
      {0x50100102u, 1, 2, 3},           // eight bits of it
  };
  std::vector<AudEvent> events;
  for (const auto& words : messages) {
    const uint32_t input = static_cast<uint32_t>(events.size()) * 7;
    AudEvent event =
        aud_event_ump(words, aud_ump_word_count(words[0]), 0, input);
    event.flags = AUD_EVENT_FLAG_LIVE;
    events.push_back(event);
  }
  AudEvent control{};
  control.struct_size = sizeof(AudEvent);
  control.type = AUD_EVENT_CONTROL;
  control.port = 63;
  control.words[0] = 17;
  control.words[1] = 18;
  events.push_back(control);
  for (const AudEvent& event : events) {
    AUD_CHECK(aud_graph_send_event(m.f.graph, m.merge, &event, nullptr, 0) ==
              AUD_OK);
  }
  AUD_CHECK(m.render().size() == events.size());
  for (size_t i = 0; i < g_records.size() && i < events.size(); ++i) {
    AUD_CHECK(g_records[i].type == events[i].type);
    AUD_CHECK(g_records[i].word0 == events[i].words[0]);
    AUD_CHECK(g_records[i].word1 == events[i].words[1]);
    AUD_CHECK(g_records[i].flags == events[i].flags);
  }
}

AUD_TEST(note_merge_plays_a_tone_of_two_inputs_once) {
  for (const uint32_t frames : {64u, 1000u}) {
    for (const bool strikes : {false, true}) {
      MergeFixture m(frames);
      m.retrigger(strikes ? 0xFFFF : 0);
      // Sent ahead in the reverse order of their times; they count in the
      // order of these.
      const int64_t t = frames;
      m.send(1, off(60, 0, 31), t + 1900);
      m.send(0, off(60), t + 1000);
      m.send(1, on(60, 0, 90), t + 37);
      m.send(0, on(60), t + 5);
      for (uint32_t done = 0; done < 3000; done += frames) m.f.render(frames);
      const std::vector<Heard> once = {{t + 5, on(60)}, {t + 1900, off(60, 0, 31)}};
      const std::vector<Heard> again = {{t + 5, on(60)},
                                        {t + 37, made(60)},
                                        {t + 37, on(60, 0, 90)},
                                        {t + 1900, off(60, 0, 31)}};
      AUD_CHECK(heard() == (strikes ? again : once));
    }
  }
}

AUD_TEST(note_merge_never_counts_what_was_taken_back) {
  MergeFixture m;
  m.send(0, on(60), 70);
  // The second note on is taken back while it waits.
  m.send(1, on(60), 300, 9);
  AUD_CHECK(m.render() == Words({on(60)}));
  AUD_CHECK(aud_graph_cancel(m.f.graph, m.merge, 9) == AUD_OK);
  for (int i = 0; i < 5; ++i) AUD_CHECK(m.render().empty());
  m.send(0, off(60));
  AUD_CHECK(m.render() == Words({off(60)}));
}

AUD_TEST(note_merge_strikes_a_tone_handed_over_at_one_sample) {
  for (const uint32_t frames : {64u, 1000u}) {
    MergeFixture m(frames);
    m.retrigger(0);
    m.send(0, on(60));
    m.render();
    // The note on is sent first; the engine puts the note off that ends a
    // running note in front of it. So the tone ends and begins, although the
    // switch says drop.
    const int64_t t = 2 * frames + 20;
    m.send(1, on(60, 0, 90), t);
    m.send(0, off(60), t);
    AUD_CHECK(m.render() == Words({off(60), on(60, 0, 90)}));
    AUD_CHECK(heard() == std::vector<Heard>({{t, off(60)}, {t, on(60, 0, 90)}}));
  }
}

AUD_TEST(note_merge_takes_the_order_of_the_nodes_in_front) {
  // Two emitters in front of the merge. The one that was created first runs
  // first, and what it emits comes first at one sample.
  for (const bool endsFirst : {true, false}) {
    MergeFixture m;
    m.retrigger(0);
    const int32_t first = m.f.node("aud.test.emitter");
    const int32_t second = m.f.node("aud.test.emitter");
    m.f.commit([&] {
      aud_graph_connect_events(m.f.graph, first, 0, m.merge, 0);
      aud_graph_connect_events(m.f.graph, second, 0, m.merge, 1);
    });
    m.render();
    const auto play = [&](int32_t node, const AudEvent& event) {
      aud_graph_send_event(m.f.graph, node, &event, nullptr, 0);
    };
    const int32_t holder = endsFirst ? first : second;
    const int32_t other = endsFirst ? second : first;
    play(holder, noteOn(60));
    AUD_CHECK(m.render() == Words({on(60)}));
    play(other, noteOn(60, 90));
    play(holder, noteOff(60));
    // The note off first: the tone ends and begins. The note on first: a tone
    // that sounds goes on, held by the other input.
    AUD_CHECK(m.render() ==
              (endsFirst ? Words({made(60), on(60, 0, 90)}) : Words()));
    play(other, noteOff(60));
    AUD_CHECK(m.render() == Words({made(60)}));
  }
}

AUD_TEST(note_merge_ends_a_channel_for_every_input) {
  MergeFixture m;
  m.send(0, on(60));
  m.send(1, on(60));
  m.send(1, on(64));
  m.send(2, on(60, 3));
  m.render();
  m.send(63, ccWord(123, 0));
  AUD_CHECK(m.render() == Words({made(60), made(64), ccWord(123, 0)}));
  // The node has forgotten them: the next note on begins the tone.
  m.send(5, on(60));
  AUD_CHECK(m.render() == Words({on(60)}));
  m.send(5, off(60));
  AUD_CHECK(m.render() == Words({off(60)}));
  // The other channel played on.
  m.send(2, off(60, 3));
  AUD_CHECK(m.render() == Words({off(60, 3)}));
}

AUD_TEST(note_merge_switches_at_a_sample) {
  MergeFixture m;
  m.retrigger(0);
  m.send(0, on(60), 64);
  m.send(1, on(60, 0, 91), 70);
  const AudEvent change =
      aud_event_param(AUD_NOTE_MERGE_PARAM_RETRIGGER, 1.0f, 0, 0);
  const AudTimestamp at = atSample(80);
  AUD_CHECK(aud_graph_send_event(m.f.graph, m.merge, &change, &at, 0) == AUD_OK);
  m.send(2, on(60, 0, 92), 79);
  m.send(3, on(60, 0, 93), 80);
  // Channel 2 goes on dropping.
  m.send(0, on(60, 1), 64);
  m.send(1, on(60, 1), 90);
  AUD_CHECK(m.render() ==
            Words({on(60), on(60, 1), made(60), on(60, 0, 93)}));
  AUD_CHECK(!g_records.empty() && g_records.back().offset == 16);
}

// ............................................................................
// The engine closes what the inputs hold

AUD_TEST(note_merge_ends_every_tone_once_after_a_stop) {
  MergeFixture m;
  m.send(0, on(60));
  m.send(1, on(60));
  m.send(2, on(64));
  m.render();
  // The recorder behind the node is closed by the engine itself. A note off
  // of the node for a tone that ended there does no harm.
  AUD_CHECK(aud_graph_stop(m.f.graph) == AUD_OK);
  AUD_CHECK(aud_graph_start(m.f.graph) == AUD_OK);
  Words got = m.render();
  std::sort(got.begin(), got.end());
  AUD_CHECK(got == Words({made(60), made(60), made(64), made(64)}));
  // The inputs hold nothing any more.
  m.send(7, on(60));
  AUD_CHECK(m.render() == Words({on(60)}));
}

AUD_TEST(note_merge_hands_on_its_note_offs_when_it_is_removed) {
  MergeFixture m;
  m.send(0, on(60));
  m.send(1, on(60));
  m.send(2, on(64));
  m.render();
  m.f.commit([&] { aud_graph_remove_node(m.f.graph, m.merge); });
  AUD_CHECK(m.render() == Words({made(60), made(64)}));
  for (int i = 0; i < 8; ++i) AUD_CHECK(m.render().empty());
}

AUD_TEST(note_merge_loses_no_tone_of_another_input_with_a_source) {
  MergeFixture m;
  AudEventSource* source =
      makeSource(m.f, m.merge, AUD_SOURCE_TIMING_IMMEDIATE, 0, 0, 1);
  // Input 1 holds 60 and 64, the source at input 2 holds 64 and 67.
  m.send(0, on(60));
  m.send(0, on(64));
  m.render();
  pushWord(source, on(64));
  pushWord(source, on(67));
  AUD_CHECK(m.render() == Words({made(64), on(64), on(67)}));
  aud_event_source_release(source);
  AUD_CHECK(m.render() == Words({made(67)}));
  m.send(0, off(64));
  m.send(0, off(60));
  AUD_CHECK(m.render() == Words({off(64), off(60)}));
}

AUD_TEST(note_merge_loses_no_tone_of_another_input_with_a_connection) {
  MergeFixture m;
  const int32_t emitter = m.f.node("aud.test.emitter");
  m.f.commit([&] { aud_graph_connect_events(m.f.graph, emitter, 0, m.merge, 1); });
  // Input 1 holds 60 and 64, the emitter at input 2 holds 64 and 67.
  m.send(0, on(60));
  m.send(0, on(64));
  m.render();
  for (const uint32_t key : {64u, 67u}) {
    const AudEvent event = noteOn(key);
    aud_graph_send_event(m.f.graph, emitter, &event, nullptr, 0);
  }
  AUD_CHECK(m.render() == Words({made(64), on(64), on(67)}));
  m.f.commit([&] {
    aud_graph_disconnect_events(m.f.graph, emitter, 0, m.merge, 1);
  });
  AUD_CHECK(m.render() == Words({made(67)}));
  m.send(0, off(64));
  m.send(0, off(60));
  AUD_CHECK(m.render() == Words({off(64), off(60)}));
}

AUD_TEST(note_merge_ends_what_one_input_held_on_a_call) {
  MergeFixture m;
  m.send(0, on(60));
  m.send(1, on(60));
  m.send(1, on(64));
  m.render();
  AUD_CHECK(aud_graph_close_notes(m.f.graph, m.merge, 1) == AUD_OK);
  AUD_CHECK(m.render() == Words({made(64)}));
  AUD_CHECK(aud_graph_close_notes(m.f.graph, m.merge, 0) == AUD_OK);
  AUD_CHECK(m.render() == Words({made(60)}));
}

AUD_TEST(note_merge_holds_as_many_notes_as_the_engine_tracks) {
  MergeFixture m;
  // Behind the node every tone is one note: 128 keys of one channel, held by
  // two inputs, are 256 running notes.
  m.retrigger(0);
  for (uint32_t key = 0; key < 128; ++key) {
    m.send(0, on(key));
    m.send(1, on(key));
  }
  AUD_CHECK(m.render().size() == 128);
  m.f.takeAll();
  m.send(2, on(60, 1));
  AUD_CHECK(m.render().empty());
  bool reported = false;
  for (const AudGraphNotification& n : m.f.takeAll()) {
    reported = reported || (n.type == AUD_NOTIFY_DIAGNOSTIC &&
                            n.code == AUD_ERROR_CAPACITY && n.node == m.merge);
  }
  AUD_CHECK(reported);
  for (uint32_t key = 0; key < 128; ++key) {
    m.send(0, off(key));
    m.send(1, off(key));
  }
  AUD_CHECK(m.render().size() == 128);
  // Nothing is open: the next note on begins its tone.
  m.send(2, on(60));
  AUD_CHECK(m.render() == Words({on(60)}));
}

// ............................................................................
// The place in the graph

AUD_TEST(note_merge_keeps_the_frame_of_a_note_in_front_of_latency) {
  // A recorder whose audio reaches the output through a node with latency gets
  // its events that much early; so does one behind the merge.
  for (const bool merged : {false, true}) {
    Fixture f;
    const int32_t merge = f.node(AUD_GRAPH_NOTE_MERGE_TYPE_ID);
    const int32_t player = f.node("aud.test.recorder");
    const int32_t delay = f.node("aud.test.delay");
    f.commit([&] {
      f.connect(player, delay);
      f.connect(delay, AUD_GRAPH_NODE);
      aud_graph_connect_events(f.graph, merge, 0, player, 0);
    });
    aud_graph_start(f.graph);
    f.render(256);
    const AudEvent event = noteOn(60, 100, merged ? 5 : 0);
    const AudTimestamp at = atSample(1000);
    aud_graph_send_event(f.graph, merged ? merge : player, &event, &at, 0);
    for (int i = 0; i < 6; ++i) f.render(256);
    AUD_CHECK(heard() ==
              std::vector<Heard>({{1000 - kTestLatency, on(60)}}));
  }
}

// ............................................................................
// Notes, switches and edits of the graph at random

namespace {

// Eight sources of a merge: nodes in front at inputs 1 to 4, event sources at 5
// and 6, the control side at 7 and 8. Each step plays, or changes the switch or
// the graph.
struct Players {
  MergeFixture m;
  std::mt19937 random;
  int32_t nodes[4];
  bool connected[4] = {true, true, true, true};
  AudEventSource* sources[2];

  explicit Players(uint32_t seed) : random(seed) {
    for (int32_t& node : nodes) node = m.f.node("aud.test.emitter");
    m.f.commit([&] {
      for (uint32_t k = 0; k < 4; ++k) connect(k);
    });
    for (uint32_t k = 0; k < 2; ++k) {
      sources[k] =
          makeSource(m.f, m.merge, AUD_SOURCE_TIMING_IMMEDIATE, 0, 0, 4 + k);
    }
    m.f.render(64);
  }

  uint32_t below(uint32_t n) { return static_cast<uint32_t>(random() % n); }

  void connect(uint32_t k) {
    aud_graph_connect_events(m.f.graph, nodes[k], 0, m.merge, k);
  }

  // Plays a source; one the queue refuses is not played.
  void play(uint32_t input) {
    const uint32_t channel = below(2);
    const uint32_t key = 60 + below(5);
    const uint32_t word = below(40) == 0 ? ccWord(123, 0, channel)
                          : below(2) == 0 ? on(key, channel)
                                          : off(key, channel);
    if (input >= 4 && input < 6) {
      pushWord(sources[input - 4], word);
      return;
    }
    AudEvent event = aud_event_ump(&word, 1, 0, input < 4 ? 0 : input);
    const AudTimestamp at =
        atSample(aud_graph_sample_position(m.f.graph) + below(300));
    aud_graph_send_event(m.f.graph, input < 4 ? nodes[input] : m.merge, &event,
                         input < 4 || below(2) == 0 ? nullptr : &at,
                         1 + below(3));
  }

  void step() {
    const uint32_t k = below(4);
    switch (below(24)) {
      case 0:  // a connection comes or goes
        m.f.commit([&] {
          if (connected[k]) {
            aud_graph_disconnect_events(m.f.graph, nodes[k], 0, m.merge, k);
          } else {
            connect(k);
          }
          connected[k] = !connected[k];
        });
        break;
      case 1:  // another node takes the place of one in front
        m.f.commit([&] {
          aud_graph_remove_node(m.f.graph, nodes[k]);
          nodes[k] = m.f.node("aud.test.emitter");
          connect(k);
          connected[k] = true;
        });
        break;
      case 2:
        aud_event_source_release(sources[below(2)]);
        break;
      case 3:
        aud_graph_close_notes(m.f.graph, m.merge, below(8));
        break;
      case 4:
        aud_graph_set_param(m.f.graph, m.merge, AUD_NOTE_MERGE_PARAM_RETRIGGER,
                            static_cast<float>(below(4)), 0);
        break;
      case 5:
        aud_graph_cancel(m.f.graph, m.merge, 1 + below(3));
        break;
      default:
        play(below(8));
    }
  }

  // Every source goes, each the way it can.
  void finish() {
    m.f.commit([&] {
      for (uint32_t k = 0; k < 4; ++k) {
        if (k % 2 == 0) {
          aud_graph_remove_node(m.f.graph, nodes[k]);
        } else {
          aud_graph_disconnect_events(m.f.graph, nodes[k], 0, m.merge, k);
        }
      }
    });
    aud_event_source_release(sources[0]);
    aud_graph_destroy_event_source(m.f.graph, sources[1]);
    const auto send = [](const std::function<int32_t()>& call) {
      while (call() == AUD_ERROR_QUEUE_FULL) std::this_thread::yield();
    };
    send([&] { return aud_graph_cancel(m.f.graph, m.merge, 0); });
    send([&] { return aud_graph_close_notes(m.f.graph, m.merge, 6); });
    send([&] { return aud_graph_close_notes(m.f.graph, m.merge, 7); });
  }
};

}  // namespace

AUD_TEST(note_merge_leaves_no_tone_open) {
  uint32_t mostOpen = 0;
  for (uint32_t seed = 1; seed <= 20; ++seed) {
    Players p(seed);
    Behind behind;
    const auto render = [&] {
      p.m.render();
      for (const Record& r : g_records) behind.hear(r.word0, r.word1);
    };
    for (uint32_t block = 0; block < 500; ++block) {
      const uint32_t steps = p.below(6);
      for (uint32_t i = 0; i < steps; ++i) p.step();
      if (p.below(100) == 0) {
        aud_graph_stop(p.m.f.graph);
        aud_graph_start(p.m.f.graph);
      }
      render();
      mostOpen = std::max(mostOpen, static_cast<uint32_t>(behind.tones.size()));
      p.m.f.takeAll();
    }
    p.finish();
    for (int i = 0; i < 10; ++i) render();
    AUD_CHECK(behind.tones.empty());
  }
  AUD_CHECK(mostOpen > 5);
}

AUD_TEST(note_merge_takes_edits_while_notes_are_held) {
  Players p(99);
  std::atomic<bool> stop{false};
  std::atomic<uint32_t> blocks{0};
  g_records.clear();
  std::thread stream([&] {
    while (!stop.load(std::memory_order_acquire)) {
      p.m.f.render(64);
      blocks.fetch_add(1, std::memory_order_release);
    }
  });
  const auto wait = [&](uint32_t count) {
    const uint32_t until = blocks.load(std::memory_order_acquire) + count;
    while (blocks.load(std::memory_order_acquire) < until) {
      std::this_thread::yield();
    }
  };
  for (uint32_t i = 0; i < 6000; ++i) {
    p.step();
    if (i % 8 == 0) wait(1);
    p.m.f.take();
  }
  // What was sent ahead has sounded: at most 300 frames.
  wait(10);
  p.finish();
  wait(10);
  stop.store(true, std::memory_order_release);
  stream.join();
  Behind behind;
  for (const Record& r : g_records) behind.hear(r.word0, r.word1);
  AUD_CHECK(g_records.size() > 1000 && behind.tones.empty());
}
