// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of events a block gets behind their time: late ones, and
// those nearer than the lead of their node. All of them go to the block start
// and keep the order of their times there.

#include <algorithm>
#include <functional>
#include <random>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

// The first words of the events a node got.
using Words = std::vector<uint32_t>;

uint32_t on(uint32_t note) { return aud_ump_midi1_word(0, 0x90, note, 100); }
uint32_t off(uint32_t note) { return aud_ump_midi1_word(0, 0x80, note, 64); }

// A running graph with a node that counts the notes it holds, behind it a node
// with a latency when it shall have a lead.
struct LateFixture {
  Fixture f;
  int32_t node;

  explicit LateFixture(bool leads = false,
                       std::function<void(AudGraphConfig&)> tweak = nullptr)
      : f(0, 1, 256, std::move(tweak)), node(f.node("aud.test.preset")) {
    f.commit([&] {
      int32_t last = node;
      if (leads) {
        last = f.node("aud.test.delay");
        f.connect(node, last);
      }
      f.connect(last, AUD_GRAPH_NODE);
    });
    aud_graph_start(f.graph);
    f.render(64);
  }

  int64_t position() { return aud_graph_sample_position(f.graph); }

  void send(const AudEvent& event) {
    AUD_CHECK(aud_graph_send_event(f.graph, node, &event, nullptr, 0) == AUD_OK);
  }

  void send(const AudEvent& event, const AudTimestamp& at) {
    AUD_CHECK(aud_graph_send_event(f.graph, node, &event, &at, 0) == AUD_OK);
  }

  void send(const AudEvent& event, int64_t sample) {
    send(event, atSample(sample));
  }

  // Renders a block, at `sample` when the stream jumps there, and returns the
  // first words of what the node got in it.
  Words render(int64_t sample = -1) {
    AudStreamTime time{};
    time.struct_size = sizeof(time);
    time.sample_rate = kRate;
    time.frames = 64;
    time.sample_position = sample;
    g_lastPreset->heard.clear();
    f.render(64, sample < 0 ? nullptr : &time);
    return g_lastPreset->heard;
  }

  uint32_t held() const { return g_lastPreset->held(); }
};

}  // namespace

// ############################################################################
// The order of their times

AUD_TEST(late_events_come_in_the_order_of_their_times) {
  LateFixture l;
  // The stream jumps over them while they wait in the scheduler.
  l.send(noteOff(60), 1100);
  l.send(noteOn(60), 1000);
  AUD_CHECK(l.render().empty());
  AUD_CHECK(l.render(5000) == Words({on(60), off(60)}));
  AUD_CHECK(l.held() == 0);
  // They are late already when they are sent.
  l.send(noteOff(62), 1100);
  l.send(noteOn(62), 1000);
  AUD_CHECK(l.render() == Words({on(62), off(62)}));
  AUD_CHECK(l.held() == 0);
  // Both in one block.
  l.send(noteOff(64), 9100);
  l.send(noteOn(66), 9050);
  AUD_CHECK(l.render().empty());
  l.send(noteOff(66), 9150);
  l.send(noteOn(64), 9000);
  AUD_CHECK(l.render(20000) == Words({on(64), on(66), off(64), off(66)}));
  AUD_CHECK(l.f.stats().events_late == 8);
}

AUD_TEST(events_nearer_than_the_lead_come_in_the_order_of_their_times) {
  LateFixture l(true);
  AUD_CHECK(aud_graph_node_lead(l.f.graph, l.node) == kTestLatency);
  const int64_t now = l.position();
  l.send(noteOff(60), now + 50);
  l.send(noteOn(60), now + 10);
  // One at the end of the lead goes to its sample, the one behind the block
  // waits.
  l.send(noteOff(62), now + kTestLatency + 64);
  l.send(noteOn(62), now + kTestLatency);
  AUD_CHECK(l.render() == Words({on(60), off(60), on(62)}));
  AUD_CHECK(l.render() == Words({off(62)}));
  // They are not late.
  AUD_CHECK(l.f.stats().events_late == 0);
}

AUD_TEST(late_events_of_every_kind_of_time_come_in_one_order) {
  LateFixture l;
  AUD_CHECK(l.f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
  l.render();
  // The host time of the start of the block a sample lies in.
  AudGraphTiming timing{};
  timing.struct_size = sizeof(timing);
  AUD_CHECK(aud_graph_timing(l.f.graph, &timing) == AUD_OK);
  const auto atHost = [&](int64_t sample) {
    AudTimestamp at{};
    at.struct_size = sizeof(at);
    at.domain = AUD_TIME_HOST;
    at.value = timing.host_time_ns +
               (sample - timing.sample_position) * 1000000000 / 48000;
    return at;
  };
  // The transport began at sample 64 and plays 24000 samples a beat.
  const auto atBeatOf = [](int64_t sample) {
    return atBeat(static_cast<double>(sample - 64) / 24000);
  };
  l.send(noteOff(62), atSample(1600));
  l.send(noteOff(61), atHost(1500));
  l.send(noteOff(60), atBeatOf(1400));
  l.send(noteOn(62), atHost(1300));
  l.send(noteOn(61), atBeatOf(1200));
  l.send(noteOn(60), atSample(1100));
  AUD_CHECK(l.render().empty());
  AUD_CHECK(l.render(5000) ==
            Words({on(60), on(61), on(62), off(60), off(61), off(62)}));
  AUD_CHECK(l.held() == 0);
  // Two beats inside one sample.
  l.send(noteOff(60), atBeat(0.100002));
  l.send(noteOn(60), atBeat(0.100001));
  AUD_CHECK(l.render() == Words({on(60), off(60)}));
}

AUD_TEST(late_events_reach_every_input_in_the_order_of_their_times) {
  // An event of the graph's event output goes to two inputs of one node and to
  // another node.
  Fixture f;
  const int32_t inputs = f.node("aud.test.inputs");
  const int32_t other = f.node("aud.test.inputs");
  f.commit([&] {
    aud_graph_connect_events(f.graph, AUD_GRAPH_NODE, 0, inputs, 2);
    aud_graph_connect_events(f.graph, AUD_GRAPH_NODE, 0, inputs, 5);
    aud_graph_connect_events(f.graph, AUD_GRAPH_NODE, 0, other, 1);
  });
  aud_graph_start(f.graph);
  for (int i = 0; i < 4; ++i) f.render(64);
  g_records.clear();
  const AudEvent end = noteOff(60), begin = noteOn(60);
  const AudTimestamp t1 = atSample(20), t2 = atSample(30);
  aud_graph_send_event(f.graph, AUD_GRAPH_NODE, &end, &t2, 0);
  aud_graph_send_event(f.graph, AUD_GRAPH_NODE, &begin, &t1, 0);
  f.render(64);
  for (const uint32_t port : {2u, 5u, 1u}) {
    Words heard;
    for (const Record& r : g_records) {
      if (r.port == port) heard.push_back(r.word0);
    }
    AUD_CHECK(heard == Words({on(60), off(60)}));
  }
}

// ############################################################################
// Their place among the events of the block

AUD_TEST(late_events_come_before_those_of_the_block) {
  LateFixture l;
  l.render();
  const int64_t now = l.position();
  l.send(noteOff(60));
  l.send(noteOn(62), now);
  l.send(noteOn(60), 10);
  l.send(noteOff(62), now + 20);
  l.send(noteOff(62), 20);
  AUD_CHECK(l.render() ==
            Words({on(60), off(62), off(60), on(62), off(62)}));
  AUD_CHECK(l.held() == 0);
}

AUD_TEST(a_late_note_that_strikes_a_running_one_ends) {
  LateFixture l;
  l.send(noteOn(60));
  l.render();
  // The first note off by time ends the running note, whenever it was sent and
  // whatever comes at once.
  l.send(noteOn(60), 1000);
  l.send(noteOff(60), 1100);
  l.render();
  AUD_CHECK(l.render(5000) == Words({on(60), off(60)}));
  AUD_CHECK(l.held() == 0);
  l.send(noteOn(60));
  l.render();
  l.send(noteOff(60), 1200);
  l.send(noteOn(60), 1100);
  l.send(noteOff(60), 1000);
  AUD_CHECK(l.render() == Words({off(60), on(60), off(60)}));
  l.send(noteOn(60));
  l.render();
  l.send(noteOff(60), 8000);
  l.render();
  l.send(noteOn(60));
  l.send(noteOff(60));
  AUD_CHECK(l.render(9000) == Words({off(60), on(60), off(60)}));
  AUD_CHECK(l.held() == 0);
}

AUD_TEST(late_events_of_one_time_keep_the_rule_of_one_sample) {
  LateFixture l;
  l.send(noteOn(60));
  l.render();
  // The note off that ends the running note goes first.
  l.send(noteOn(60), 10);
  l.send(noteOff(60), 10);
  AUD_CHECK(l.render() == Words({off(60), on(60)}));
  AUD_CHECK(l.held() == 1);
  // It is the first by time: at the same time as the note on behind it, the
  // other one belongs to that note.
  l.send(noteOn(60), 20);
  l.send(noteOff(60), 20);
  l.send(noteOff(60), 10);
  AUD_CHECK(l.render() == Words({off(60), on(60), off(60)}));
  AUD_CHECK(l.held() == 0);
}

AUD_TEST(a_reset_closes_what_runs_before_late_events_come) {
  // The transport seeks over a note while one of the same pitch runs.
  LateFixture l;
  AUD_CHECK(l.f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
  l.send(noteOn(60));
  l.send(noteOff(60), atBeat(5));
  l.send(noteOn(60), atBeat(2));
  AUD_CHECK(l.render() == Words({on(60)}));
  AUD_CHECK(l.f.request(AUD_TRANSPORT_REQUEST_SEEK, 0, 4 * AUD_BEAT_FACTOR) ==
            AUD_OK);
  AUD_CHECK(l.render() == Words({off(60), on(60)}));
  AUD_CHECK(l.held() == 1);
}

AUD_TEST(closing_an_input_ends_the_last_note_by_time) {
  const auto closed = [](bool running, const std::function<void(LateFixture&)>& play) {
    LateFixture l;
    if (running) l.send(noteOn(60));
    l.render();
    play(l);
    AUD_CHECK(aud_graph_close_notes(l.f.graph, l.node, 0) == AUD_OK);
    const Words heard = l.render();
    AUD_CHECK(l.held() == 0);
    AUD_CHECK(l.render().empty());
    return heard;
  };
  // The note on was sent first and is the last by time.
  AUD_CHECK(closed(false, [](LateFixture& l) {
              l.send(noteOn(60), 20);
              l.send(noteOff(60), 10);
            }) == Words({off(60), on(60), off(60)}));
  // A running note ends before the late one that strikes it again.
  AUD_CHECK(closed(true, [](LateFixture& l) {
              l.send(noteOn(60), 20);
            }) == Words({off(60), on(60), off(60)}));
  // What a late note off ends needs no second one.
  AUD_CHECK(closed(true, [](LateFixture& l) {
              l.send(noteOff(60), 20);
            }) == Words({off(60)}));
}

// ############################################################################
// Limits

AUD_TEST(late_events_keep_their_order_over_the_budget_of_a_block) {
  LateFixture l(false, [](AudGraphConfig& c) { c.max_events_per_block = 4; });
  for (uint32_t k = 0; k < 10; ++k) {
    // Backwards, two in each block.
    const uint32_t i = 9 - k;
    l.send(i % 2 == 0 ? noteOn(60 + i / 2) : noteOff(60 + i / 2), 5000 + i);
    if (k % 2 == 1) l.render();
  }
  Words heard;
  for (int64_t sample : {9000, -1, -1}) {
    const Words block = l.render(sample);
    AUD_CHECK(block.size() <= 4);
    heard.insert(heard.end(), block.begin(), block.end());
  }
  AUD_CHECK(heard == Words({on(60), off(60), on(61), off(61), on(62), off(62),
                            on(63), off(63), on(64), off(64)}));
  AUD_CHECK(l.f.stats().events_dropped == 0);
}

AUD_TEST(the_policy_drops_late_events_only) {
  LateFixture l(true, [](AudGraphConfig& c) {
    c.flags = AUD_GRAPH_DROP_LATE_EVENTS;
  });
  l.render();
  const int64_t now = l.position();
  l.send(noteOff(60), now + 50);
  l.send(noteOn(60), now + 10);
  l.send(noteOn(62), 10);
  AUD_CHECK(l.render() == Words({on(60), off(60)}));
  AUD_CHECK(l.f.stats().events_dropped == 1);
}

// ############################################################################
// Any events

AUD_TEST(late_events_come_as_the_same_ones_in_time) {
  // Batches of notes, each at a sample of its own and sent in any order: once
  // the stream renders them in time, once it jumps over them, and a part of
  // them is sent behind the jump.
  for (uint32_t seed = 1; seed <= 200; ++seed) {
    Words heard[2];
    uint32_t held[2];
    for (const bool jumps : {false, true}) {
      LateFixture l;
      std::mt19937 random(seed);
      const auto below = [&random](uint32_t n) { return random() % n; };
      for (int64_t start = 64; start < 4 * 1024; start += 1024) {
        std::vector<int64_t> samples;
        for (int64_t s = start + 64; s < start + 960; s += 7) samples.push_back(s);
        std::shuffle(samples.begin(), samples.end(), random);
        samples.resize(1 + below(24));
        std::vector<std::pair<AudEvent, int64_t>> behind;
        for (const int64_t sample : samples) {
          const uint32_t note = 60 + below(3);
          const AudEvent event = below(2) == 0 ? noteOn(note) : noteOff(note);
          if (below(3) == 0) {
            behind.emplace_back(event, sample);
          } else {
            l.send(event, sample);
          }
        }
        const auto sendRest = [&] {
          for (const auto& [event, sample] : behind) l.send(event, sample);
        };
        const auto hear = [&](int64_t sample) {
          const Words block = l.render(sample);
          heard[jumps].insert(heard[jumps].end(), block.begin(), block.end());
        };
        if (!jumps) sendRest();
        hear(-1);
        if (jumps) {
          sendRest();
          hear(start + 960);
        }
        while (l.position() < start + 1024) hear(-1);
      }
      held[jumps] = l.held();
    }
    AUD_CHECK_MSG(heard[0] == heard[1] && held[0] == held[1],
                  "late events came in another order");
  }
}
