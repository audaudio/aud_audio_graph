// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of the node aud.graph.note_map: which messages pass and
// what becomes of them, and that every note ends where it began, whatever the
// parameters do while it sounds.

#include <algorithm>
#include <map>
#include <random>
#include <set>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

using Words = std::vector<uint32_t>;

constexpr uint32_t kPitchAttributeType = 3;

// A note map between the event input of the graph and a recorder.
struct MapFixture {
  Fixture f;
  int32_t map;
  int32_t receiver;

  MapFixture() {
    map = f.node(AUD_GRAPH_NOTE_MAP_TYPE_ID);
    receiver = f.node("aud.test.recorder");
    f.commit([&] {
      aud_graph_connect_events(f.graph, AUD_GRAPH_NODE, 0, map, 0);
      aud_graph_connect_events(f.graph, map, 0, receiver, 0);
    });
    aud_graph_start(f.graph);
    f.render(64);
  }

  void set(uint32_t index, float value) {
    AUD_CHECK(aud_graph_set_param(f.graph, map, index, value, 0) == AUD_OK);
  }

  // Sends one message and returns the first words of what arrives.
  Words send(uint32_t word0, uint32_t word1 = 0) {
    const uint32_t words[2] = {word0, word1};
    AudEvent event =
        aud_event_ump(words, aud_ump_word_count(word0), 0, 0);
    event.sample_offset = 5;
    g_records.clear();
    f.render(64, nullptr, &event, 1);
    Words got;
    for (const Record& r : g_records) {
      AUD_CHECK(r.offset == 5);
      got.push_back(r.word0);
    }
    return got;
  }
};

uint32_t on(uint32_t channel, uint32_t note, uint32_t velocity = 100) {
  return aud_ump_midi1_word(0, 0x90 | channel, note, velocity);
}
uint32_t off(uint32_t channel, uint32_t note, uint32_t velocity = 64) {
  return aud_ump_midi1_word(0, 0x80 | channel, note, velocity);
}
uint32_t pressure(uint32_t channel, uint32_t note) {
  return aud_ump_midi1_word(0, 0xA0 | channel, note, 9);
}

}  // namespace

// ############################################################################

AUD_TEST(note_map_passes_everything_by_default) {
  MapFixture m;
  for (const uint32_t word :
       {on(0, 60), pressure(0, 60), off(0, 60), on(15, 127), off(15, 127),
        ccWord(1, 5, 3), aud_ump_midi1_word(0, 0xE2, 1, 2),
        // A song position and a tempo clock belong to no channel.
        0x10F20102u, 0x10F80000u}) {
    AUD_CHECK(m.send(word) == Words({word}));
  }
  // A note off without its note on is dropped, as is a second one.
  AUD_CHECK(m.send(off(0, 60)).empty());
}

AUD_TEST(note_map_takes_the_chosen_channels_and_keys) {
  MapFixture m;
  m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 0b101);
  m.set(AUD_NOTE_MAP_PARAM_LOW_KEY, 48);
  m.set(AUD_NOTE_MAP_PARAM_HIGH_KEY, 72);
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, 12);
  AUD_CHECK(m.send(on(0, 48)) == Words({on(0, 60)}));
  AUD_CHECK(m.send(on(2, 72)) == Words({on(2, 84)}));
  AUD_CHECK(m.send(pressure(0, 48)) == Words({pressure(0, 60)}));
  AUD_CHECK(m.send(on(1, 60)).empty());
  AUD_CHECK(m.send(on(0, 47)).empty() && m.send(on(0, 73)).empty());
  AUD_CHECK(m.send(pressure(0, 47)).empty() && m.send(off(0, 47)).empty());
  AUD_CHECK(m.send(ccWord(1, 5, 1)).empty());
  AUD_CHECK(m.send(ccWord(1, 5, 2)) == Words({ccWord(1, 5, 2)}));
  AUD_CHECK(m.send(0x10F80000u) == Words({0x10F80000u}));
  AUD_CHECK(m.send(off(0, 48)) == Words({off(0, 60)}));
  AUD_CHECK(m.send(on(2, 72, 0)) == Words({on(2, 84, 0)}));
  // Everything on one channel.
  m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 10);
  AUD_CHECK(m.send(on(2, 60)) == Words({on(9, 72)}));
  AUD_CHECK(m.send(ccWord(1, 5, 0)) == Words({ccWord(1, 5, 9)}));
  // Beyond the keys the note goes with its note off.
  m.set(AUD_NOTE_MAP_PARAM_HIGH_KEY, 127);
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, 48);
  AUD_CHECK(m.send(on(0, 79)) == Words({on(9, 127)}));
  AUD_CHECK(m.send(on(0, 80)).empty() && m.send(off(0, 80)).empty());
}

AUD_TEST(note_map_ends_a_note_where_it_began) {
  MapFixture m;
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, 7);
  AUD_CHECK(m.send(on(0, 60)) == Words({on(0, 67)}));
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, -5);
  m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 0);
  m.set(AUD_NOTE_MAP_PARAM_LOW_KEY, 100);
  m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 4);
  AUD_CHECK(m.send(pressure(0, 60)) == Words({pressure(0, 67)}));
  AUD_CHECK(m.send(off(0, 60)) == Words({off(0, 67)}));
  // A key pressed again ends the old note before the new one starts.
  m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 1);
  m.set(AUD_NOTE_MAP_PARAM_LOW_KEY, 0);
  AUD_CHECK(m.send(on(0, 60)) == Words({on(3, 55)}));
  AUD_CHECK(m.send(on(0, 60)) == Words({on(3, 55)}));
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, 0);
  AUD_CHECK(m.send(on(0, 60)) == Words({off(3, 55), on(3, 60)}));
  m.set(AUD_NOTE_MAP_PARAM_LOW_KEY, 61);
  AUD_CHECK(m.send(on(0, 60)) == Words({off(3, 60)}));
  AUD_CHECK(m.send(off(0, 60)).empty());
}

AUD_TEST(note_map_ends_a_shared_note_with_its_last_key) {
  MapFixture m;
  m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 1);
  AUD_CHECK(m.send(on(0, 60)) == Words({on(0, 60)}));
  AUD_CHECK(m.send(on(5, 60)) == Words({on(0, 60)}));
  AUD_CHECK(m.send(off(0, 60)).empty());
  AUD_CHECK(m.send(off(5, 60)) == Words({off(0, 60)}));
}

AUD_TEST(note_map_releases_the_pedals_it_pressed) {
  MapFixture m;
  for (const uint32_t pedal : {64u, 66u}) {
    m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 65535);
    m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 2);
    AUD_CHECK(m.send(ccWord(pedal, 127, 0)) == Words({ccWord(pedal, 127, 1)}));
    m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 0);
    AUD_CHECK(m.send(ccWord(pedal, 0, 0)) == Words({ccWord(pedal, 0, 1)}));
    AUD_CHECK(m.send(ccWord(pedal, 0, 0)).empty());
    // Pressed again elsewhere, or on a channel that passes no more.
    m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 1);
    AUD_CHECK(m.send(ccWord(pedal, 90, 0)) == Words({ccWord(pedal, 90, 1)}));
    m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 3);
    AUD_CHECK(m.send(ccWord(pedal, 91, 0)) ==
              Words({ccWord(pedal, 0, 1), ccWord(pedal, 91, 2)}));
    m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 0);
    AUD_CHECK(m.send(ccWord(pedal, 92, 0)) == Words({ccWord(pedal, 0, 2)}));
  }
}

AUD_TEST(note_map_shifts_the_pitches_of_midi_2) {
  MapFixture m;
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, 2);
  uint32_t words[2];
  // The pitch 60.5 as the attribute of the note.
  aud_ump_midi2_note(1, 4, 1, 60, 0x9000, kPitchAttributeType,
                     (60 << 9) | 256, words);
  AUD_CHECK(m.send(words[0], words[1]) ==
            Words({words[0] + (2 << 8)}));
  AUD_CHECK(g_records[0].word1 == ((0x9000u << 16) | (62 << 9) | 256));
  // The pitch as a registered per-note controller, and one that is none.
  aud_ump_midi2_per_note_controller(1, 4, 60, 3, 60u << 25, words);
  AUD_CHECK(m.send(words[0], words[1]) == Words({words[0] + (2 << 8)}));
  AUD_CHECK(g_records[0].word1 == 62u << 25);
  aud_ump_midi2_per_note_controller(1, 4, 60, 7, 12345, words);
  AUD_CHECK(m.send(words[0], words[1]) == Words({words[0] + (2 << 8)}));
  AUD_CHECK(g_records[0].word1 == 12345);
  // The highest pitch stays one.
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, 3);
  aud_ump_midi2_per_note_controller(0, 0, 100, 3, 126u << 25, words);
  m.send(words[0], words[1]);
  AUD_CHECK(g_records[0].word1 == 0xFFFFFFFFu);
  // The note off of another group ends nothing.
  aud_ump_midi2_note(0, 4, 0, 60, 0, 0, 0, words);
  AUD_CHECK(m.send(words[0], words[1]).empty());
  aud_ump_midi2_note(1, 4, 0, 60, 0, 0, 0, words);
  AUD_CHECK(m.send(words[0], words[1]) == Words({words[0] + (2 << 8)}));
}

// ############################################################################

namespace {

// The notes that sound behind the map.
struct Sounding {
  std::set<uint32_t> notes;
  size_t seen = 0;

  void read() {
    for (; seen < g_records.size(); ++seen) {
      const Record& r = g_records[seen];
      const uint32_t key = r.word0 & 0x0F0F7F00u;
      if (aud_ump_is_note_on(r.word0, r.word1)) notes.insert(key);
      if (aud_ump_is_note_off(r.word0, r.word1)) notes.erase(key);
    }
  }
};

}  // namespace

AUD_TEST(note_map_leaves_no_note_open) {
  for (uint32_t seed = 1; seed <= 20; ++seed) {
    MapFixture m;
    g_records.clear();
    std::mt19937 random(seed);
    const auto below = [&](uint32_t n) { return random() % n; };
    std::map<uint32_t, bool> held;  // by key, whether it is MIDI 2.0
    Sounding sounding;
    const auto send = [&](uint32_t key, bool down, bool midi2) {
      const uint32_t group = key >> 24;
      const uint32_t channel = key >> 16 & 0xF;
      const uint32_t note = key >> 8 & 0x7F;
      uint32_t words[2] = {0, 0};
      if (midi2) {
        aud_ump_midi2_note(group, channel, down, note, 0x8000, 0, 0, words);
      } else {
        words[0] = aud_ump_midi1_word(group, (down ? 0x90 : 0x80) | channel,
                                      note, 80);
      }
      return aud_event_ump(words, midi2 ? 2 : 1, below(128), 0);
    };
    for (uint32_t block = 0; block < 400; ++block) {
      if (below(3) == 0) {
        switch (below(5)) {
          case 0: m.set(AUD_NOTE_MAP_PARAM_CHANNELS, below(65536)); break;
          case 1: m.set(AUD_NOTE_MAP_PARAM_LOW_KEY, below(80)); break;
          case 2: m.set(AUD_NOTE_MAP_PARAM_HIGH_KEY, 40 + below(88)); break;
          case 3:
            m.set(AUD_NOTE_MAP_PARAM_SHIFT,
                  static_cast<float>(below(97)) - 48.0f);
            break;
          default: m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, below(17));
        }
      }
      std::vector<AudEvent> events;
      const uint32_t count = below(6);
      for (uint32_t i = 0; i < count; ++i) {
        const uint32_t key =
            below(2) << 24 | below(4) << 16 | (40 + below(40)) << 8;
        const auto known = held.find(key);
        const bool midi2 = known != held.end() ? known->second : below(2) == 0;
        const bool down = known == held.end() || below(4) == 0;
        events.push_back(send(key, down, midi2));
        if (down) held[key] = midi2;
        if (!down) held.erase(key);
      }
      std::sort(events.begin(), events.end(),
                [](const AudEvent& a, const AudEvent& b) {
                  return a.sample_offset < b.sample_offset;
                });
      // The order of the block decides what is held, not that of the dice.
      for (const AudEvent& e : events) {
        const uint32_t key = e.words[0] & 0x0F0F7F00u;
        if (aud_ump_is_note_on(e.words[0], e.words[1])) {
          held[key] = aud_ump_message_type(e.words[0]) ==
                      AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE;
        } else {
          held.erase(key);
        }
      }
      m.f.render(128, nullptr, events.data(),
                 static_cast<uint32_t>(events.size()));
      sounding.read();
      AUD_CHECK(sounding.notes.size() <= held.size());
    }
    AUD_CHECK(!sounding.notes.empty());
    if (seed % 2 == 0) {
      // Every key is let go.
      for (const auto& entry : held) {
        const AudEvent event = send(entry.first, false, entry.second);
        m.f.render(128, nullptr, &event, 1);
      }
    } else {
      // The engine closes what is held when the graph stops.
      AUD_CHECK(aud_graph_stop(m.f.graph) == AUD_OK);
      AUD_CHECK(aud_graph_start(m.f.graph) == AUD_OK);
      m.f.render(128);
      m.f.render(128);
    }
    sounding.read();
    AUD_CHECK(sounding.notes.empty());
  }
}

AUD_TEST(note_map_closes_its_notes_when_it_is_removed) {
  MapFixture m;
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, 12);
  AUD_CHECK(m.send(on(0, 60)) == Words({on(0, 72)}));
  g_records.clear();
  m.f.commit([&] { aud_graph_remove_node(m.f.graph, m.map); });
  for (int i = 0; i < 8; ++i) m.f.render(64);
  AUD_CHECK(g_records.size() == 1);
  AUD_CHECK(!g_records.empty() && g_records[0].word0 == off(0, 72));
}

AUD_TEST(note_map_ends_the_notes_of_a_channel_mode_message) {
  for (const uint32_t mode : {120u, 123u, 126u}) {
    MapFixture m;
    m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 1);
    const auto all = [&](uint32_t channel) {
      return aud_ump_midi1_word(0, 0xB0 | channel, mode, 0);
    };
    // The notes end where they left, whatever was set since.
    m.send(on(0, 60));
    m.send(on(0, 64));
    m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 2);
    Words got = m.send(all(0));
    AUD_CHECK(got.size() == 3 && got.back() == all(1));
    std::sort(got.begin(), got.begin() + std::min<size_t>(got.size(), 2));
    AUD_CHECK(got == Words({off(0, 60), off(0, 64), all(1)}));
    // Also those of a channel that passes no longer.
    m.send(on(0, 60));
    m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 0);
    AUD_CHECK(m.send(all(0)) == Words({off(1, 60)}));
    m.set(AUD_NOTE_MAP_PARAM_CHANNELS, 65535);
    // Nothing is left that would keep the next note from ending.
    AUD_CHECK(m.send(on(1, 60)) == Words({on(1, 60)}));
    AUD_CHECK(m.send(off(1, 60)) == Words({off(1, 60)}));
  }
}

AUD_TEST(note_map_lets_the_other_channels_play_on) {
  MapFixture m;
  m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 1);
  m.send(on(0, 60));
  m.send(on(1, 60));
  m.send(on(1, 64));
  // The second channel still holds the note the first one ends.
  AUD_CHECK(m.send(ccWord(123, 0, 0)).empty());
  AUD_CHECK(m.send(off(1, 60)) == Words({off(0, 60)}));
  AUD_CHECK(m.send(off(1, 64)) == Words({off(0, 64)}));
  AUD_CHECK(m.send(ccWord(123, 0, 0)) == Words({ccWord(123, 0, 0)}));
}

AUD_TEST(note_map_ends_midi_2_notes_with_a_mode_message) {
  MapFixture m;
  m.set(AUD_NOTE_MAP_PARAM_SHIFT, 12);
  uint32_t words[2];
  aud_ump_midi2_note(0, 0, 1, 60, 0x8000, kPitchAttributeType, 60 << 9, words);
  m.send(words[0], words[1]);
  const Words got = m.send(0x40B07B00u, 0);
  AUD_CHECK(got.size() == 2);
  AUD_CHECK(!got.empty() && aud_ump_is_note_off(got[0], 0) &&
            aud_ump_note(got[0]) == 72);
}

AUD_TEST(note_map_holds_a_pedal_until_the_last_channel_lifts_it) {
  for (const uint32_t pedal : {64u, 66u}) {
    MapFixture m;
    m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 1);
    m.send(ccWord(pedal, 127, 0));
    m.send(ccWord(pedal, 127, 1));
    AUD_CHECK(m.send(ccWord(pedal, 0, 0)).empty());
    AUD_CHECK(m.send(ccWord(pedal, 0, 0)).empty());
    AUD_CHECK(m.send(ccWord(pedal, 0, 1)) == Words({ccWord(pedal, 0, 0)}));
    // A reset of one channel leaves the pedal of the other one pressed.
    m.send(ccWord(pedal, 100, 1));
    AUD_CHECK(m.send(ccWord(121, 0, 0)) ==
              Words({ccWord(121, 0, 0), ccWord(pedal, 127, 0)}));
    // It lifts it where it was pressed.
    m.send(ccWord(pedal, 127, 1));
    m.set(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 3);
    AUD_CHECK(m.send(ccWord(121, 0, 1)) ==
              Words({ccWord(pedal, 0, 0), ccWord(121, 0, 2)}));
  }
}
