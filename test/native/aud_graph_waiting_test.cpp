// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of events that wait: taken back in the very block they are
// due in, kept for a parked node in the order of their times, and closed with
// the source that sent them.

#include <algorithm>
#include <functional>
#include <random>
#include <utility>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

// What arrives at the test node: the input and the first word.
using Arrived = std::vector<std::pair<uint32_t, uint32_t>>;

uint32_t on(uint32_t note, uint32_t channel = 0) {
  return aud_ump_midi1_word(0, 0x90 | channel, note, 100);
}
uint32_t off(uint32_t note, uint32_t channel = 0) {
  return aud_ump_midi1_word(0, 0x80 | channel, note, 64);
}

// A running graph with the test node of eight event inputs.
struct InputsFixture {
  Fixture f;
  int32_t node;

  InputsFixture() : node(f.node("aud.test.inputs")) {
    f.commit([] {});
    aud_graph_start(f.graph);
    f.render(64);
  }

  int32_t send(const AudEvent& event, const AudTimestamp* at = nullptr,
               uint32_t id = 0) {
    return aud_graph_send_event(f.graph, node, &event, at, id);
  }

  // Plays a node in front.
  void play(int32_t source, const AudEvent& event) {
    AUD_CHECK(aud_graph_send_event(f.graph, source, &event, nullptr, 0) == AUD_OK);
  }

  // Renders a block and returns what arrived in it.
  Arrived render(uint32_t frames = 64) {
    g_records.clear();
    f.render(frames);
    Arrived arrived;
    for (const Record& r : g_records) arrived.emplace_back(r.port, r.word0);
    return arrived;
  }
};

}  // namespace

// ############################################################################
// Taken back in the block of the call

AUD_TEST(an_event_due_in_the_block_of_the_call_is_taken_back) {
  // The block before ended at 64, so every time below lies in the block that
  // takes the events and the calls.
  InputsFixture i;
  const AudTimestamp at = atSample(100);
  AUD_CHECK(i.send(noteOn(60, 100, 3), &at, 7) == AUD_OK);
  AUD_CHECK(i.send(noteOn(62, 100, 3), &at, 8) == AUD_OK);
  AUD_CHECK(aud_graph_cancel(i.f.graph, i.node, 7) == AUD_OK);
  // One sent after the call plays, with the same id too.
  AUD_CHECK(i.send(noteOn(64, 100, 3), &at, 7) == AUD_OK);
  AUD_CHECK(i.render() == Arrived({{3, on(62)}, {3, on(64)}}));
  // Its place in the scheduler is free again, and nothing was dropped.
  const AudGraphStats s = i.f.stats();
  AUD_CHECK(s.scheduled == 0 && s.events_dropped == 0 && s.events_late == 0);
}

AUD_TEST(what_is_taken_back_in_its_block_leaves_no_trace) {
  InputsFixture i;
  i.send(noteOn(60, 100, 3));
  AUD_CHECK(i.render() == Arrived({{3, on(60)}}));
  // The note off that was taken back does not count as the one that closes the
  // running note: the next one still goes before the note on at its sample.
  const AudTimestamp at = atSample(140);
  i.send(noteOff(60, 3), &at, 7);
  aud_graph_cancel(i.f.graph, i.node, 7);
  i.send(noteOn(60, 100, 3), &at);
  i.send(noteOff(60, 3), &at);
  AUD_CHECK(i.render() == Arrived({{3, off(60)}, {3, on(60)}}));
  // Neither does closing the input find a note that never came.
  const AudTimestamp start = atSample(192);
  i.send(noteOn(62, 100, 3), &start, 7);
  aud_graph_close_notes(i.f.graph, i.node, 3);
  aud_graph_cancel(i.f.graph, i.node, 7);
  AUD_CHECK(i.render() == Arrived({{3, off(60)}}));
}

AUD_TEST(a_call_takes_back_what_its_node_and_id_name) {
  InputsFixture i;
  const int32_t emitter = i.f.node("aud.test.emitter");
  i.f.commit([&] {
    aud_graph_connect_events(i.f.graph, emitter, 0, i.node, 5);
    aud_graph_connect_events(i.f.graph, AUD_GRAPH_NODE, 0, i.node, 6);
  });
  i.render();
  const auto sendAll = [&] {
    const AudTimestamp at = atSample(aud_graph_sample_position(i.f.graph) + 9);
    const AudEvent played = noteOn(60);
    i.send(noteOn(60, 100, 1), &at, 7);
    i.send(noteOn(60, 100, 2), &at, 8);
    aud_graph_send_event(i.f.graph, emitter, &played, &at, 7);
    aud_graph_send_event(i.f.graph, AUD_GRAPH_NODE, &played, &at, 7);
  };
  // All of a node; what goes to others with the same id plays.
  sendAll();
  aud_graph_cancel(i.f.graph, i.node, 0);
  AUD_CHECK(i.render() == Arrived({{6, on(60)}, {5, on(60)}}));
  // An id of every node, those behind the graph's event output too.
  sendAll();
  aud_graph_cancel(i.f.graph, AUD_GRAPH_NODE, 7);
  AUD_CHECK(i.render() == Arrived({{2, on(60)}}));
  // Everything that waits; an event without a time does not wait.
  sendAll();
  i.send(noteOff(60, 2), nullptr, 7);
  aud_graph_cancel(i.f.graph, AUD_GRAPH_NODE, 0);
  AUD_CHECK(i.render() == Arrived({{2, off(60)}}));
  AUD_CHECK(i.f.stats().scheduled == 0);
}

AUD_TEST(a_place_of_the_scheduler_comes_back_with_the_event) {
  InputsFixture i;
  // More rounds than the scheduler has places: each call frees its own.
  for (uint32_t n = 0; n < 5000; ++n) {
    const AudTimestamp at = atSample(aud_graph_sample_position(i.f.graph) + 1);
    if (i.send(noteOn(60), &at, 7) != AUD_OK) {
      AUD_CHECK_MSG(false, "the scheduler is full");
      break;
    }
    aud_graph_cancel(i.f.graph, i.node, 7);
    i.f.render(64);
  }
}

// ############################################################################
// Kept for a parked node

namespace {

// The first words of the events a node got.
using Words = std::vector<uint32_t>;

// Creates a node of a type, which is registered unless it is the test type.
int32_t nodeOf(Fixture& f, const AudNodeDescriptor* type) {
  const AudHostApi* host = aud_graph_host_api(f.graph);
  if (type != &kPresetDescriptor) host->register_node_type(host->host, type);
  return f.node(type->type_id);
}

// An emitter in front of a node a state call can park; `held` counts the notes
// the node holds.
struct ParkedFixture {
  Fixture f;
  int32_t emitter;
  int32_t node;

  explicit ParkedFixture(std::function<void(AudGraphConfig&)> tweak = nullptr,
                         const AudNodeDescriptor* type = &kPresetDescriptor)
      : f(0, 1, 256, std::move(tweak)),
        emitter(f.node("aud.test.emitter")),
        node(nodeOf(f, type)) {
    f.commit([&] {
      f.connect(node, AUD_GRAPH_NODE);
      aud_graph_connect_events(f.graph, emitter, 0, node, 0);
    });
    aud_graph_start(f.graph);
    f.render(64);
  }

  // Does something while a state call of the node runs: what reaches the node
  // in a block rendered meanwhile waits for its next block.
  void whileParked(const std::function<void()>& body) {
    g_lastPreset->duringStateCall = body;
    float state = 0;
    size_t size = 0;
    AUD_CHECK(aud_graph_node_save_state(f.graph, node, &state, sizeof(state),
                                        &size) == AUD_OK);
    g_lastPreset->duringStateCall = nullptr;
  }

  // Sends events to a node and renders the block while the state call runs.
  void sendWhileParked(int32_t to, const std::vector<AudEvent>& events) {
    whileParked([&] {
      for (const AudEvent& event : events) send(to, event);
      f.render(64);
    });
  }

  // Sends events to the node and renders their block.
  void sendAndRender(const std::vector<AudEvent>& events) {
    for (const AudEvent& event : events) send(node, event);
    f.render(64);
  }

  void send(int32_t to, const AudEvent& event) {
    AUD_CHECK(aud_graph_send_event(f.graph, to, &event, nullptr, 0) == AUD_OK);
  }

  void send(int32_t to, const AudEvent& event, int64_t sample) {
    const AudTimestamp at = atSample(sample);
    AUD_CHECK(aud_graph_send_event(f.graph, to, &event, &at, 0) == AUD_OK);
  }

  // Renders a block and returns the first words of what the node got in it.
  Words render() {
    g_lastPreset->heard.clear();
    f.render(64);
    return g_lastPreset->heard;
  }

  uint32_t held() const { return g_lastPreset->held(); }
};

}  // namespace

AUD_TEST(a_removed_connection_closes_what_a_parked_node_waits_for) {
  ParkedFixture p;
  p.sendWhileParked(p.emitter, {noteOn(60)});
  p.f.render(64);
  AUD_CHECK(p.held() == 1);
  p.sendWhileParked(p.emitter, {noteOff(60), noteOn(62), noteOn(64), noteOff(64)});
  const uint32_t before = g_lastPreset->events;
  p.f.commit([&] {
    aud_graph_disconnect_events(p.f.graph, p.emitter, 0, p.node, 0);
  });
  // The four that waited, and with the block after them one note off for 62.
  p.f.render(64);
  AUD_CHECK(g_lastPreset->events == before + 4 && p.held() == 1);
  p.f.render(64);
  AUD_CHECK(g_lastPreset->events == before + 5 && p.held() == 0);
}

// ############################################################################
// The order of what waited for a parked node

AUD_TEST(events_wait_for_a_parked_node_in_the_order_of_their_times) {
  // The first block ended at 64.
  ParkedFixture p;
  p.whileParked([&] {
    p.send(p.node, noteOff(60), 100);
    p.send(p.node, noteOn(60), 80);
    p.f.render(64);
  });
  AUD_CHECK(p.render() == Words({on(60), off(60)}));
  AUD_CHECK(p.held() == 0);
  // Over several blocks, and up to an event at the start of the block that
  // brings them: it comes after what waited, whenever it was sent.
  p.whileParked([&] {
    p.send(p.node, noteOff(62), 384);
    p.send(p.node, noteOn(64), 325);
    p.send(p.node, noteOff(60), 330);
    p.send(p.node, noteOn(62), 200);
    p.send(p.node, noteOn(60), 270);
    for (int i = 0; i < 3; ++i) p.f.render(64);
  });
  AUD_CHECK(p.render() ==
            Words({on(62), on(60), on(64), off(60), off(62)}));
  AUD_CHECK(p.held() == 1);
}

AUD_TEST(what_a_node_in_front_hands_a_parked_node_waits_at_its_time_too) {
  // One tone goes to the node itself and ends over the one in front, another
  // the other way round.
  ParkedFixture p;
  p.whileParked([&] {
    p.send(p.node, noteOn(60), 80);
    p.send(p.emitter, noteOff(60), 100);
    p.send(p.emitter, noteOn(62), 90);
    p.send(p.node, noteOff(62), 110);
    p.f.render(64);
  });
  AUD_CHECK(p.render() == Words({on(60), on(62), off(60), off(62)}));
  AUD_CHECK(p.held() == 0);
}

AUD_TEST(what_waited_comes_behind_a_note_off_of_its_own_time) {
  // A tone that runs is ended and struck again at one sample while the node is
  // parked: the rule of one sample holds for what waits as well.
  ParkedFixture p;
  p.send(p.node, noteOn(60));
  AUD_CHECK(p.render() == Words({on(60)}));
  p.whileParked([&] {
    p.send(p.node, noteOn(60), 150);
    p.send(p.node, noteOff(60), 150);
    p.f.render(64);
  });
  AUD_CHECK(p.render() == Words({off(60), on(60)}));
  AUD_CHECK(p.held() == 1);
}

AUD_TEST(a_parked_node_gets_its_events_in_the_order_of_a_free_one) {
  // Every event at a sample of its own, sent in any order to the node itself or
  // to the one in front.
  for (uint32_t seed = 1; seed <= 50; ++seed) {
    std::vector<uint32_t> heard[2];
    for (const bool parks : {false, true}) {
      ParkedFixture p;
      std::mt19937 random(seed);
      std::vector<uint32_t> places(400);
      for (uint32_t k = 0; k < places.size(); ++k) places[k] = k;
      std::shuffle(places.begin(), places.end(), random);
      for (const uint32_t k : places) {
        const AudEvent event = k % 2 == 0 ? noteOn(k / 2 % 128) : noteOff(k / 2 % 128);
        p.send(random() % 2 == 0 ? p.node : p.emitter, event, 100 + 5 * k);
      }
      while (aud_graph_sample_position(p.f.graph) < 2200) {
        const uint32_t blocks = 1 + random() % 4;
        const auto render = [&] {
          for (uint32_t i = 0; i < blocks; ++i) p.f.render(64);
        };
        if (parks && random() % 2 == 0) {
          p.whileParked(render);
        } else {
          render();
        }
      }
      p.f.render(64);
      heard[parks ? 1 : 0] = g_lastPreset->heard;
      AUD_CHECK(p.held() == 0);
    }
    AUD_CHECK(heard[0].size() == 400 && heard[0] == heard[1]);
  }
}

// ############################################################################
// The release of a source in front of a parked node

AUD_TEST(a_release_ends_what_a_parked_node_waits_for) {
  for (const bool destroy : {false, true}) {
    ParkedFixture p;
    AudEventSource* source = makeSource(p.f, p.node, AUD_SOURCE_TIMING_IMMEDIATE);
    const auto release = [&] {
      if (destroy) {
        aud_graph_destroy_event_source(p.f.graph, source);
      } else {
        aud_event_source_release(source);
      }
    };
    pushWord(source, on(60));
    AUD_CHECK(p.render() == Words({on(60)}));
    // 60 runs, 62 and 64 wait; 64 ends among what waits.
    p.whileParked([&] {
      pushWord(source, on(62));
      pushWord(source, on(64));
      pushWord(source, off(64));
      p.f.render(64);
    });
    release();
    // One note off each.
    AUD_CHECK(p.render() ==
              Words({on(62), on(64), off(64), off(60), off(62)}));
    AUD_CHECK(p.held() == 0);
    AUD_CHECK(p.render().empty());
  }
}

AUD_TEST(a_release_does_its_work_while_the_node_is_parked) {
  ParkedFixture p;
  AudEventSource* source = makeSource(p.f, p.node, AUD_SOURCE_TIMING_IMMEDIATE);
  pushWord(source, on(60));
  p.render();
  p.whileParked([&] {
    pushWord(source, on(62));
    pushWord(source, off(60));
    pushWord(source, on(60));
    p.f.render(64);
    aud_event_source_release(source);
    p.f.render(64);
    p.f.render(64);
  });
  AUD_CHECK(sourceStats(source).releases == 1);
  // The note off of 60 goes first, since 60 runs.
  AUD_CHECK(p.render() ==
            Words({off(60), on(62), on(60), off(60), off(62)}));
  AUD_CHECK(p.held() == 0);
}

AUD_TEST(a_release_leaves_no_note_open_however_long_the_node_is_parked) {
  for (uint32_t seed = 1; seed <= 200; ++seed) {
    ParkedFixture p;
    AudEventSource* source =
        makeSource(p.f, p.node, AUD_SOURCE_TIMING_IMMEDIATE);
    std::mt19937 random(seed);
    const auto below = [&](uint32_t n) { return static_cast<uint32_t>(random() % n); };
    const auto playBlocks = [&] {
      for (uint32_t blocks = 1 + below(3); blocks > 0; --blocks) {
        for (uint32_t n = below(5); n > 0; --n) {
          const uint32_t key = 60 + below(4);
          pushWord(source, below(3) == 0 ? off(key) : on(key));
        }
        if (below(4) == 0) aud_event_source_release(source);
        p.f.render(64);
      }
    };
    for (int round = 0; round < 6; ++round) {
      playBlocks();
      p.whileParked(playBlocks);
    }
    aud_event_source_release(source);
    p.f.render(64);
    AUD_CHECK(p.held() == 0);
    p.f.takeAll();
  }
}

AUD_TEST(a_release_leaves_what_begins_in_its_block) {
  // The control side strikes a tone at the same input in the block of the
  // release: it goes on, as it does without a parked node.
  ParkedFixture p;
  AudEventSource* source = makeSource(p.f, p.node, AUD_SOURCE_TIMING_IMMEDIATE);
  p.whileParked([&] {
    pushWord(source, on(62));
    p.f.render(64);
  });
  aud_event_source_release(source);
  p.send(p.node, noteOn(64));
  AUD_CHECK(p.render() == Words({on(62), off(62), on(64)}));
  AUD_CHECK(p.held() == 1);
}

AUD_TEST(a_release_of_what_waits_goes_on_when_the_table_has_room) {
  // The table holds 3 + 256 + 512 events here. What waits leaves room for two
  // of the ten note offs; the rest follows in the next block, none is dropped.
  for (const bool parked : {false, true}) {
    ParkedFixture p([](AudGraphConfig& c) { c.max_events_per_block = 1; });
    p.f.commit([&] {
      aud_graph_connect_events(p.f.graph, AUD_GRAPH_NODE, 0, p.node, 0);
    });
    p.render();
    AudEventSource* source =
        makeSource(p.f, p.node, AUD_SOURCE_TIMING_IMMEDIATE);
    std::vector<AudEvent> events;
    for (uint32_t note = 60; note < 70; ++note) events.push_back(noteOn(note));
    const uint32_t control = ccWord(1, 5);
    while (events.size() < 769) events.push_back(aud_event_ump(&control, 1, 0, 0));
    p.whileParked([&] {
      p.f.render(64, nullptr, events.data(), static_cast<uint32_t>(events.size()));
      if (!parked) return;
      aud_event_source_release(source);
      for (int i = 0; i < 3; ++i) p.f.render(64);
    });
    aud_event_source_release(source);
    std::vector<uint32_t> heard = p.render();
    AUD_CHECK(heard.size() == 771 && p.held() == 8);
    AUD_CHECK(sourceStats(source).releases == 0);
    AUD_CHECK(p.render().size() == 8 && p.held() == 0);
    AUD_CHECK(sourceStats(source).releases == 1);
    AUD_CHECK(p.f.stats().events_dropped == 0);
  }
}

// ############################################################################
// A stop takes out the notes that wait for a parked node

namespace {

// Brings a parked node a note on, a whole note, the note off of the running
// note 62, a parameter and three controllers between them.
void playWhileParked(ParkedFixture& p) {
  const auto control = [](uint32_t value) {
    const uint32_t word = ccWord(1, value);
    return aud_event_ump(&word, 1, 0, 0);
  };
  p.sendAndRender({control(1)});
  p.sendAndRender({noteOn(60)});
  p.sendAndRender({control(2), aud_event_param(0, 0.25f, 0, 0)});
  p.sendAndRender({noteOff(62), noteOn(64)});
  p.sendAndRender({noteOff(64), control(3)});
}

// What of it reaches the node after a stop: the first word of a parameter event
// is its index. The note 62 ends once, by the note off of the stop.
const Words kLeft = {ccWord(1, 1), ccWord(1, 2), 0, ccWord(1, 3), off(62)};

}  // namespace

AUD_TEST(a_stop_takes_out_the_notes_that_wait) {
  for (const bool prepares : {false, true}) {
    ParkedFixture p;
    p.send(p.node, noteOn(62));
    p.render();
    p.whileParked([&] { playWhileParked(p); });
    AUD_CHECK(aud_graph_stop(p.f.graph) == AUD_OK);
    if (prepares) {
      AUD_CHECK(aud_graph_prepare(p.f.graph, kRate, 256) == AUD_OK);
    }
    // What is sent between the stop and the start plays.
    p.send(p.node, noteOn(67));
    AUD_CHECK(aud_graph_start(p.f.graph) == AUD_OK);
    Words expected = kLeft;
    expected.push_back(on(67));
    AUD_CHECK(p.render() == expected);
    AUD_CHECK(p.held() == 1);
    AUD_CHECK_NEAR(g_lastPreset->a, 0.25, 1e-6);
    // Nothing comes later, and nothing counts as dropped.
    AUD_CHECK(p.render().empty());
    AUD_CHECK(p.f.stats().events_dropped == 0);
  }
}

AUD_TEST(a_stop_or_a_seek_of_the_transport_takes_out_the_notes_that_wait) {
  for (const uint32_t request :
       {AUD_TRANSPORT_REQUEST_STOP, AUD_TRANSPORT_REQUEST_SEEK}) {
    for (const bool during : {false, true}) {
      ParkedFixture p;
      AUD_CHECK(p.f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
      p.send(p.node, noteOn(62));
      p.render();
      // The block of the request brings a note of its own, which plays.
      const auto ask = [&] {
        AUD_CHECK(p.f.request(request, 0, 4 * AUD_BEAT_FACTOR) == AUD_OK);
        p.send(p.node, noteOn(67));
      };
      p.whileParked([&] {
        playWhileParked(p);
        if (!during) return;
        ask();
        p.f.render(64);
        p.f.render(64);
      });
      if (!during) ask();
      Words expected = kLeft;
      expected.push_back(on(67));
      AUD_CHECK(p.render() == expected);
      AUD_CHECK(g_lastPreset->resets == 1);
      AUD_CHECK(p.held() == 1);
      AUD_CHECK(p.f.stats().events_dropped == 0);
    }
  }
}

AUD_TEST(a_node_the_transport_does_not_reset_keeps_the_notes_that_wait) {
  static const AudNodeDescriptor kKeeps = [] {
    AudNodeDescriptor d = kPresetDescriptor;
    d.type_id = "aud.test.preset_keeps";
    d.capabilities &= ~static_cast<uint32_t>(AUD_NODE_CAP_RESET_ON_STOP |
                                             AUD_NODE_CAP_RESET_ON_SEEK);
    return d;
  }();
  ParkedFixture p(nullptr, &kKeeps);
  AUD_CHECK(p.f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
  p.render();
  p.sendWhileParked(p.node, {noteOn(60)});
  AUD_CHECK(p.f.request(AUD_TRANSPORT_REQUEST_STOP) == AUD_OK);
  AUD_CHECK(p.render() == Words({on(60)}));
  AUD_CHECK(p.held() == 1 && g_lastPreset->resets == 0);
}

AUD_TEST(a_stop_ends_a_note_whose_end_waits) {
  // The note off of a running note waits with a closed input, an earlier seek
  // or a second note on of its pitch when the stop comes: it ends once.
  const auto endsAfter = [](const std::function<void(ParkedFixture&)>& meanwhile) {
    for (const bool transport : {false, true}) {
      ParkedFixture p;
      AUD_CHECK(p.f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
      p.send(p.node, noteOn(60));
      p.render();
      p.whileParked([&] {
        meanwhile(p);
        p.f.render(64);
        p.f.render(64);
      });
      if (transport) {
        AUD_CHECK(p.f.request(AUD_TRANSPORT_REQUEST_STOP) == AUD_OK);
      } else {
        aud_graph_stop(p.f.graph);
        aud_graph_start(p.f.graph);
      }
      AUD_CHECK(p.render() == Words({off(60)}));
      AUD_CHECK(p.held() == 0);
    }
  };
  const auto closes = [](ParkedFixture& p) {
    AUD_CHECK(aud_graph_close_notes(p.f.graph, p.node, 0) == AUD_OK);
  };
  endsAfter(closes);
  endsAfter([](ParkedFixture& p) {
    AUD_CHECK(p.f.request(AUD_TRANSPORT_REQUEST_SEEK, 0, AUD_BEAT_FACTOR) == AUD_OK);
  });
  endsAfter([&](ParkedFixture& p) {
    p.sendAndRender({noteOn(60)});
    closes(p);
  });
  endsAfter([](ParkedFixture& p) { p.sendAndRender({noteOff(60), noteOn(60)}); });
}

AUD_TEST(no_note_outlives_a_stop_whatever_came_before) {
  // Notes at once, ahead and late, jumps of the stream, seeks and closed inputs,
  // half of it while a state call runs. A stop then ends every note.
  for (uint32_t seed = 1; seed <= 200; ++seed) {
    ParkedFixture p;
    std::mt19937 random(seed);
    const auto below = [&random](uint32_t n) { return random() % n; };
    AUD_CHECK(p.f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
    const auto play = [&] {
      const int64_t now = aud_graph_sample_position(p.f.graph);
      for (uint32_t n = below(8); n > 0; --n) {
        const AudEvent event =
            below(3) == 0 ? noteOff(60 + below(4)) : noteOn(60 + below(4));
        const int32_t to = below(4) == 0 ? p.emitter : p.node;
        if (below(3) == 0) {
          p.send(to, event);
        } else {
          p.send(to, event, std::max<int64_t>(0, now - 200 + below(500)));
        }
      }
      if (below(6) == 0) aud_graph_close_notes(p.f.graph, p.node, 0);
      if (below(6) == 0) {
        p.f.request(AUD_TRANSPORT_REQUEST_SEEK, 0, below(8) * AUD_BEAT_FACTOR);
      }
      AudStreamTime time{};
      time.struct_size = sizeof(time);
      time.sample_rate = kRate;
      time.frames = 64;
      time.sample_position = now + 300;
      p.f.render(64, below(4) == 0 ? &time : nullptr);
    };
    for (int round = 0; round < 8; ++round) {
      play();
      if (below(2) == 0) p.whileParked([&] { play(); play(); });
    }
    aud_graph_cancel(p.f.graph, AUD_GRAPH_NODE, 0);
    p.whileParked([&] { p.sendAndRender({noteOn(65)}); });
    aud_graph_stop(p.f.graph);
    aud_graph_start(p.f.graph);
    p.f.render(64);
    AUD_CHECK(p.held() == 0);
    AUD_CHECK(p.render().empty());
    AUD_CHECK(p.f.stats().events_dropped == 0);
  }
}

// ############################################################################
// Of two values of a parameter the one set last holds

namespace {

// A running node with two parameters, `a` and `b`.
struct ParamFixture {
  Fixture f;
  int32_t node;

  explicit ParamFixture(const AudNodeDescriptor* type = &kPresetDescriptor)
      : node(nodeOf(f, type)) {
    f.commit([&] { f.connect(node, AUD_GRAPH_NODE); });
    aud_graph_start(f.graph);
    f.render(64);
  }

  void set(uint32_t param, float value, uint32_t ramp = 0) {
    AUD_CHECK(aud_graph_set_param(f.graph, node, param, value, ramp) == AUD_OK);
  }

  void send(const AudEvent& event, const AudTimestamp* at = nullptr) {
    AUD_CHECK(aud_graph_send_event(f.graph, node, &event, at, 0) == AUD_OK);
  }

  // Renders two blocks and returns the value of `a`.
  float a() {
    f.render(64);
    f.render(64);
    return g_lastPreset->a;
  }
};

}  // namespace

AUD_TEST(a_param_set_after_a_state_call_holds) {
  ParkedFixture p;
  const auto set = [&](uint32_t param, float value) {
    AUD_CHECK(aud_graph_set_param(p.f.graph, p.node, param, value, 0) == AUD_OK);
  };
  p.whileParked([&] {
    set(0, 0.25f);
    p.f.render(64);
  });
  set(0, 0.75f);
  p.f.render(64);
  AUD_CHECK_NEAR(g_lastPreset->a, 0.75, 1e-6);
  // Over several blocks of one state call, and the last two of them after it.
  p.whileParked([&] {
    for (int i = 1; i < 4; ++i) {
      set(0, 0.1f * static_cast<float>(i));
      p.f.render(64);
    }
  });
  set(0, 0.5f);
  set(0, 0.6f);
  p.f.render(64);
  AUD_CHECK_NEAR(g_lastPreset->a, 0.6, 1e-6);
  // A parameter nothing waits for is set as ever, without an event.
  p.whileParked([&] {
    set(0, 0.25f);
    p.f.render(64);
  });
  const uint32_t before = g_lastPreset->events;
  set(1, 5);
  p.f.render(64);
  AUD_CHECK_NEAR(g_lastPreset->a, 0.25, 1e-6);
  AUD_CHECK_NEAR(g_lastPreset->b, 5, 1e-6);
  AUD_CHECK(g_lastPreset->events == before + 1);
}

AUD_TEST(a_param_set_after_a_ramp_ends_the_ramp) {
  ParamFixture p;
  p.set(0, 0.25f, 64);
  p.set(0, 0.75f);
  AUD_CHECK_NEAR(p.a(), 0.75, 1e-6);
  // The other way round the ramp holds, between two values the last one.
  p.set(0, 0.75f);
  p.set(0, 0.25f, 64);
  AUD_CHECK_NEAR(p.a(), 0.25, 1e-6);
  p.set(0, 0.1f);
  p.set(0, 0.2f, 64);
  p.set(0, 0.3f);
  AUD_CHECK_NEAR(p.a(), 0.3, 1e-6);
}

AUD_TEST(a_param_set_after_one_sent_as_an_event_holds) {
  ParamFixture p;
  p.send(aud_event_param(0, 0.25f, 0, 0));
  p.set(0, 0.75f);
  AUD_CHECK_NEAR(p.a(), 0.75, 1e-6);
  p.set(0, 0.75f);
  p.send(aud_event_param(0, 0.25f, 0, 0));
  AUD_CHECK_NEAR(p.a(), 0.25, 1e-6);
  // An event for a later sample of the block comes after what is set now.
  const AudTimestamp later = atSample(aud_graph_sample_position(p.f.graph) + 9);
  p.send(aud_event_param(0, 0.5f, 0, 0), &later);
  p.set(0, 0.75f);
  AUD_CHECK_NEAR(p.a(), 0.5, 1e-6);
  // One that is late comes before it.
  const AudTimestamp late = atSample(1);
  p.send(aud_event_param(0, 0.5f, 0, 0), &late);
  p.set(0, 0.75f);
  AUD_CHECK_NEAR(p.a(), 0.75, 1e-6);
}

AUD_TEST(a_param_set_while_a_fixed_block_fills_holds) {
  // The events of a node with a fixed block wait until the block is full.
  static AudNodeDescriptor fixed = kPresetDescriptor;
  fixed.type_id = "aud.test.fixed_preset";
  fixed.capabilities &= ~static_cast<uint32_t>(AUD_NODE_CAP_VARIABLE_BLOCK);
  ParamFixture p(&fixed);
  p.set(0, 0.25f, 16);
  p.f.render(64);
  p.set(0, 0.75f);
  for (int i = 0; i < 8; ++i) p.f.render(64);
  AUD_CHECK(g_lastPreset->calls > 0);
  AUD_CHECK_NEAR(g_lastPreset->a, 0.75, 1e-6);
}
