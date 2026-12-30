// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of notes at several event inputs of one node: each input
// has its running notes, so the same key at two inputs is two notes. They are
// delivered, ranked, taken back and closed input by input.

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
// Delivery

AUD_TEST(inputs_of_a_node_each_have_their_notes) {
  InputsFixture i;
  i.send(noteOn(60, 100, 0));
  i.send(noteOn(60, 100, 3));
  AUD_CHECK(i.render() == Arrived({{0, on(60)}, {3, on(60)}}));
  // The note off of one input leaves the note of the other running.
  i.send(noteOff(60, 3));
  AUD_CHECK(i.render() == Arrived({{3, off(60)}}));
  AUD_CHECK(aud_graph_stop(i.f.graph) == AUD_OK);
  AUD_CHECK(aud_graph_start(i.f.graph) == AUD_OK);
  AUD_CHECK(i.render() == Arrived({{0, off(60)}}));
}

AUD_TEST(inputs_beyond_those_of_a_node_are_refused) {
  InputsFixture i;
  const int32_t emitter = i.f.node("aud.test.emitter");
  AUD_CHECK(i.send(noteOn(60, 100, 7)) == AUD_OK);
  AUD_CHECK(i.send(noteOn(60, 100, 8)) == AUD_ERROR_INVALID_ARGUMENT);
  i.f.commit([&] {
    AUD_CHECK(aud_graph_connect_events(i.f.graph, emitter, 0, i.node, 7) == AUD_OK);
    AUD_CHECK(aud_graph_connect_events(i.f.graph, emitter, 0, i.node, 8) ==
              AUD_ERROR_INVALID_ARGUMENT);
  });
  int32_t result = AUD_OK;
  AUD_CHECK(makeSource(i.f, i.node, AUD_SOURCE_TIMING_IMMEDIATE, 0, 0, 8,
                       &result) == nullptr);
  AUD_CHECK(result == AUD_ERROR_INVALID_ARGUMENT);
}

AUD_TEST(inputs_take_what_nodes_and_the_host_send_them) {
  InputsFixture i;
  const int32_t emitter = i.f.node("aud.test.emitter");
  i.f.commit([&] {
    aud_graph_connect_events(i.f.graph, emitter, 0, i.node, 5);
    aud_graph_connect_events(i.f.graph, AUD_GRAPH_NODE, 0, i.node, 2);
  });
  i.render();
  const AudEvent played = noteOn(60);
  aud_graph_send_event(i.f.graph, emitter, &played, nullptr, 0);
  aud_graph_send_event(i.f.graph, AUD_GRAPH_NODE, &played, nullptr, 0);
  AUD_CHECK(i.render() == Arrived({{2, on(60)}, {5, on(60)}}));
}

AUD_TEST(an_event_with_a_time_is_taken_back_at_its_input) {
  InputsFixture i;
  const AudTimestamp at = atSample(200);
  AUD_CHECK(i.send(noteOn(60, 100, 3), &at, 7) == AUD_OK);
  AUD_CHECK(i.send(noteOn(60, 100, 4), &at, 8) == AUD_OK);
  AUD_CHECK(i.render().empty());
  AUD_CHECK(aud_graph_cancel(i.f.graph, i.node, 7) == AUD_OK);
  AUD_CHECK(i.render().empty());
  // The fourth block begins at 192.
  AUD_CHECK(i.render() == Arrived({{4, on(60)}}));
  AUD_CHECK(!g_records.empty() && g_records[0].offset == 8);
}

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

AUD_TEST(an_event_source_plays_its_input) {
  InputsFixture i;
  AudEventSource* source =
      makeSource(i.f, i.node, AUD_SOURCE_TIMING_IMMEDIATE, 0, 0, 3);
  pushWord(source, on(60));
  AUD_CHECK(i.render() == Arrived({{3, on(60)}}));
  pushWord(source, off(60));
  AUD_CHECK(i.render() == Arrived({{3, off(60)}}));
}

// ############################################################################
// The order at one sample

AUD_TEST(a_note_off_ranks_first_where_its_input_holds_the_note) {
  InputsFixture i;
  i.send(noteOn(60, 100, 3));
  i.render();
  // Input 3 holds the note: the note off comes before the note on that was
  // sent first.
  i.send(noteOn(64, 100, 1));
  i.send(noteOff(60, 3));
  AUD_CHECK(i.render() == Arrived({{3, off(60)}, {1, on(64)}}));
  // Input 0 does, input 3 does not: the note off keeps its place.
  i.send(noteOn(60, 100, 0));
  i.render();
  i.send(noteOn(65, 100, 1));
  i.send(noteOff(60, 3));
  AUD_CHECK(i.render() == Arrived({{1, on(65)}, {3, off(60)}}));
  // A note on and its own note off keep their order at every input.
  i.send(noteOn(67, 100, 6));
  i.send(noteOff(67, 6));
  AUD_CHECK(i.render() == Arrived({{6, on(67)}, {6, off(67)}}));
}

// ############################################################################
// The engine closes the notes

AUD_TEST(a_stop_closes_the_notes_of_every_input) {
  InputsFixture i;
  i.send(noteOn(60, 100, 0));
  i.send(noteOn(60, 100, 3));
  i.send(noteOn(64, 100, 7, 2));
  i.render();
  AUD_CHECK(aud_graph_stop(i.f.graph) == AUD_OK);
  AUD_CHECK(aud_graph_start(i.f.graph) == AUD_OK);
  AUD_CHECK(i.render() ==
            Arrived({{0, off(60)}, {3, off(60)}, {7, off(64, 2)}}));
  AUD_CHECK(i.render().empty());
}

AUD_TEST(a_seek_closes_the_notes_of_every_input) {
  // The test node asks for a reset when the transport stops or jumps.
  InputsFixture i;
  i.send(noteOn(60, 100, 1));
  i.send(noteOn(60, 100, 2));
  i.render();
  AUD_CHECK(i.f.request(AUD_TRANSPORT_REQUEST_SEEK, 0, AUD_BEAT_FACTOR) == AUD_OK);
  AUD_CHECK(i.render() == Arrived({{1, off(60)}, {2, off(60)}}));
}

AUD_TEST(a_removed_node_gets_the_note_offs_of_every_input) {
  InputsFixture i;
  i.send(noteOn(60, 100, 0));
  i.send(noteOn(60, 100, 3));
  i.render();
  i.f.commit([&] { aud_graph_remove_node(i.f.graph, i.node); });
  AUD_CHECK(i.render() == Arrived({{0, off(60)}, {3, off(60)}}));
  AUD_CHECK(i.render().empty());
}

AUD_TEST(a_note_of_midi_2_closes_at_its_input) {
  InputsFixture i;
  uint32_t words[2];
  aud_ump_midi2_note(1, 4, 1, 60, 0x9000, 0, 0, words);
  i.send(aud_event_ump(words, 2, 0, 6));
  i.render();
  i.f.commit([&] { aud_graph_remove_node(i.f.graph, i.node); });
  aud_ump_midi2_note(1, 4, 0, 60, 0x8000, 0, 0, words);
  AUD_CHECK(i.render() == Arrived({{6, words[0]}}));
}

AUD_TEST(a_release_of_a_source_closes_its_input_alone) {
  for (const bool destroy : {false, true}) {
    InputsFixture i;
    AudEventSource* source =
        makeSource(i.f, i.node, AUD_SOURCE_TIMING_IMMEDIATE, 0, 0, 2);
    // Input 1 holds 60 and 64, the source 64 and 67, and its pedal is down.
    i.send(noteOn(60, 100, 1));
    i.send(noteOn(64, 100, 1));
    pushWord(source, on(64));
    pushWord(source, on(67));
    pushWord(source, ccWord(64, 127));
    AUD_CHECK(i.render().size() == 5);
    if (destroy) {
      aud_graph_destroy_event_source(i.f.graph, source);
    } else {
      aud_event_source_release(source);
    }
    AUD_CHECK(i.render() ==
              Arrived({{2, off(64)}, {2, off(67)}, {2, ccWord(64, 0)}}));
    // The notes of input 1 are still known: they close with the graph.
    aud_graph_stop(i.f.graph);
    aud_graph_start(i.f.graph);
    AUD_CHECK(i.render() == Arrived({{1, off(60)}, {1, off(64)}}));
  }
}

// ############################################################################
// A removed connection

namespace {

// Two emitters in front of the test node: the first at input 5, the second at
// an input a test names.
struct ConnectedFixture : InputsFixture {
  int32_t first;
  int32_t second;
  uint32_t secondPort;

  explicit ConnectedFixture(uint32_t port = 2)
      : first(f.node("aud.test.emitter")),
        second(f.node("aud.test.emitter")),
        secondPort(port) {
    f.commit([&] {
      aud_graph_connect_events(f.graph, first, 0, node, 5);
      aud_graph_connect_events(f.graph, second, 0, node, secondPort);
    });
    render();
  }

  void disconnectFirst() {
    AUD_CHECK(aud_graph_disconnect_events(f.graph, first, 0, node, 5) == AUD_OK);
  }
  void connectFirst() {
    AUD_CHECK(aud_graph_connect_events(f.graph, first, 0, node, 5) == AUD_OK);
  }
};

}  // namespace

AUD_TEST(a_removed_connection_closes_its_input) {
  ConnectedFixture c;
  c.play(c.first, noteOn(60));
  c.play(c.first, noteOn(64));
  c.play(c.second, noteOn(60));
  AUD_CHECK(c.render().size() == 3);
  c.f.commit([&] { c.disconnectFirst(); });
  AUD_CHECK(c.render() == Arrived({{5, off(60)}, {5, off(64)}}));
  // Nothing comes over it any more, and the other input plays on.
  c.play(c.first, noteOff(60));
  c.play(c.second, noteOff(60));
  AUD_CHECK(c.render() == Arrived({{2, off(60)}}));
  // A program without a removal closes nothing.
  c.f.commit([&] { c.connectFirst(); });
  c.play(c.first, noteOn(67));
  AUD_CHECK(c.render() == Arrived({{5, on(67)}}));
  c.f.commit([] {});
  AUD_CHECK(c.render().empty());
}

AUD_TEST(a_removed_connection_of_the_graph_closes_its_input) {
  InputsFixture i;
  const auto edit = [&](bool connect) {
    i.f.commit([&] {
      const auto call =
          connect ? aud_graph_connect_events : aud_graph_disconnect_events;
      AUD_CHECK(call(i.f.graph, AUD_GRAPH_NODE, 0, i.node, 4) == AUD_OK);
    });
  };
  edit(true);
  i.render();
  const AudEvent played = noteOn(60);
  aud_graph_send_event(i.f.graph, AUD_GRAPH_NODE, &played, nullptr, 0);
  AUD_CHECK(i.render() == Arrived({{4, on(60)}}));
  edit(false);
  AUD_CHECK(i.render() == Arrived({{4, off(60)}}));
}

AUD_TEST(connections_to_one_input_close_together) {
  ConnectedFixture c(5);
  c.play(c.first, noteOn(60));
  c.play(c.second, noteOn(64));
  c.render();
  c.f.commit([&] { c.disconnectFirst(); });
  // The tracker cannot tell them apart. The second begins again with its next
  // note on.
  AUD_CHECK(c.render() == Arrived({{5, off(60)}, {5, off(64)}}));
  c.play(c.second, noteOn(65));
  AUD_CHECK(c.render() == Arrived({{5, on(65)}}));
}

AUD_TEST(a_connection_that_stays_or_goes_with_its_node_closes_nothing) {
  ConnectedFixture c;
  c.play(c.first, noteOn(60));
  c.render();
  // Removed and connected again in one transaction.
  c.f.commit([&] {
    c.disconnectFirst();
    c.connectFirst();
  });
  AUD_CHECK(c.render().empty());
  // Rolled back.
  aud_graph_begin(c.f.graph);
  c.disconnectFirst();
  aud_graph_rollback(c.f.graph);
  AUD_CHECK(c.render().empty());
  // Refused for a cycle, which leaves the transaction open.
  const int32_t third = c.f.node("aud.test.emitter");
  aud_graph_begin(c.f.graph);
  c.disconnectFirst();
  aud_graph_connect_events(c.f.graph, third, 0, c.second, 0);
  aud_graph_connect_events(c.f.graph, c.second, 0, third, 0);
  AUD_CHECK(aud_graph_commit(c.f.graph) == AUD_ERROR_CYCLE);
  aud_graph_rollback(c.f.graph);
  c.f.commit([] {});
  AUD_CHECK(c.render().empty());
  // The node in front goes: it hands on the note off it gets, once.
  c.f.commit([&] { aud_graph_remove_node(c.f.graph, c.first); });
  AUD_CHECK(c.render() == Arrived({{5, off(60)}}));
  for (int i = 0; i < 6; ++i) AUD_CHECK(c.render().empty());
}

AUD_TEST(a_removal_outlives_a_program_that_never_ran) {
  ConnectedFixture c;
  c.play(c.first, noteOn(60));
  c.render();
  // The second commit replaces the first one before a block adopted it.
  c.f.commit([&] { c.disconnectFirst(); });
  c.f.commit([] {});
  AUD_CHECK(c.render() == Arrived({{5, off(60)}}));
  c.f.commit([&] { c.connectFirst(); });
  c.play(c.first, noteOn(60));
  c.render();
  // The realtime thread never missed a connection that came back in time.
  c.f.commit([&] { c.disconnectFirst(); });
  c.f.commit([&] { c.connectFirst(); });
  AUD_CHECK(c.render().empty());
}

AUD_TEST(a_removal_closes_its_input_once) {
  ConnectedFixture c(5);
  c.play(c.first, noteOn(60));
  c.render();
  c.f.commit([&] { c.disconnectFirst(); });
  // This transaction begins before the removal runs, so its program names the
  // input once more. What began there since goes on.
  aud_graph_begin(c.f.graph);
  AUD_CHECK(c.render() == Arrived({{5, off(60)}}));
  c.play(c.second, noteOn(62));
  c.render();
  AUD_CHECK(aud_graph_commit(c.f.graph) > 0);
  AUD_CHECK(c.render().empty());
}

namespace {

// An emitter in front of a node a state call can park; `sounding` is what the
// node holds.
struct ParkedFixture {
  Fixture f;
  int32_t emitter;
  int32_t node;

  explicit ParkedFixture(std::function<void(AudGraphConfig&)> tweak = nullptr)
      : f(0, 1, 256, std::move(tweak)),
        emitter(f.node("aud.test.emitter")),
        node(f.node("aud.test.preset")) {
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
    g_duringStateCall = body;
    float state = 0;
    size_t size = 0;
    AUD_CHECK(aud_graph_node_save_state(f.graph, node, &state, sizeof(state),
                                        &size) == AUD_OK);
    g_duringStateCall = nullptr;
  }

  // Sends events to a node and renders the block while the state call runs.
  void sendWhileParked(int32_t to, const std::vector<AudEvent>& events) {
    whileParked([&] {
      for (const AudEvent& event : events) send(to, event);
      f.render(64);
    });
  }

  void send(int32_t to, const AudEvent& event) {
    AUD_CHECK(aud_graph_send_event(f.graph, to, &event, nullptr, 0) == AUD_OK);
  }

  void send(int32_t to, const AudEvent& event, int64_t sample) {
    const AudTimestamp at = atSample(sample);
    AUD_CHECK(aud_graph_send_event(f.graph, to, &event, &at, 0) == AUD_OK);
  }

  // Renders a block and returns the first words of what the node got in it.
  std::vector<uint32_t> render() {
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
  p.f.render(64);
  AUD_CHECK(p.held() == 0);
  // The four that waited and one note off for 62.
  AUD_CHECK(g_lastPreset->events == before + 5);
}

// ############################################################################
// The order of what waited for a parked node

AUD_TEST(events_wait_for_a_parked_node_in_the_order_of_their_times) {
  using Words = std::vector<uint32_t>;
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
  using Words = std::vector<uint32_t>;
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
  using Words = std::vector<uint32_t>;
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
  using Words = std::vector<uint32_t>;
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
  using Words = std::vector<uint32_t>;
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
  using Words = std::vector<uint32_t>;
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
// The call that closes an input

AUD_TEST(close_notes_ends_the_notes_of_one_input) {
  InputsFixture i;
  i.send(noteOn(60, 100, 1));
  i.send(noteOn(60, 100, 2));
  i.send(noteOn(64, 100, 2));
  i.render();
  AUD_CHECK(aud_graph_close_notes(i.f.graph, i.node, 2) == AUD_OK);
  AUD_CHECK(i.render() == Arrived({{2, off(60)}, {2, off(64)}}));
  // Once: nothing runs there any more.
  AUD_CHECK(aud_graph_close_notes(i.f.graph, i.node, 2) == AUD_OK);
  AUD_CHECK(i.render().empty());
  // Input 1 still holds its note.
  AUD_CHECK(aud_graph_close_notes(i.f.graph, i.node, 1) == AUD_OK);
  AUD_CHECK(i.render() == Arrived({{1, off(60)}}));
}

AUD_TEST(close_notes_works_at_every_node) {
  Fixture f;
  const int32_t recorder = f.node("aud.test.recorder");
  f.commit([&] { f.connect(recorder, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  const AudEvent played = noteOn(60);
  aud_graph_send_event(f.graph, recorder, &played, nullptr, 0);
  f.render(64);
  AUD_CHECK(aud_graph_close_notes(f.graph, recorder, 0) == AUD_OK);
  f.render(64);
  AUD_CHECK(g_records.size() == 2 && g_records[1].word0 == off(60));
}

AUD_TEST(close_notes_has_its_place_among_the_events) {
  InputsFixture i;
  const auto close = [&] {
    AUD_CHECK(aud_graph_close_notes(i.f.graph, i.node, 3) == AUD_OK);
  };
  // All in one block: what was sent before the call ends, what comes after it
  // goes on, and another input is left alone.
  i.send(noteOn(60, 100, 3));
  i.send(noteOn(60, 100, 4));
  close();
  i.send(noteOn(64, 100, 3));
  AUD_CHECK(i.render() ==
            Arrived({{3, on(60)}, {3, off(60)}, {4, on(60)}, {3, on(64)}}));
  // A running note that is struck again before the call ends behind that.
  i.send(noteOff(64, 3));
  i.send(noteOn(64, 100, 3));
  close();
  AUD_CHECK(i.render() ==
            Arrived({{3, off(64)}, {3, on(64)}, {3, off(64)}}));
  // One that ends before the call gets no second note off.
  i.send(noteOn(65, 100, 3));
  i.render();
  i.send(noteOff(65, 3));
  close();
  AUD_CHECK(i.render() == Arrived({{3, off(65)}}));
  i.send(noteOn(66, 100, 3));
  i.send(noteOff(66, 3));
  close();
  AUD_CHECK(i.render() == Arrived({{3, on(66)}, {3, off(66)}}));
  // The call is followed by the same note.
  i.send(noteOn(67, 100, 3));
  i.render();
  close();
  i.send(noteOn(67, 100, 3));
  AUD_CHECK(i.render() == Arrived({{3, off(67)}, {3, on(67)}}));
}

AUD_TEST(close_notes_leaves_what_waits) {
  InputsFixture i;
  // The blocks begin at 64, 128 and 192.
  const AudTimestamp inBlock = atSample(80);
  const AudTimestamp later = atSample(200);
  i.send(noteOn(60, 100, 3), &inBlock);
  i.send(noteOn(62, 100, 3), &later, 7);
  i.send(noteOn(64, 100, 3), &later);
  AUD_CHECK(aud_graph_close_notes(i.f.graph, i.node, 3) == AUD_OK);
  AUD_CHECK(i.render() == Arrived({{3, on(60)}}));
  // What waits is taken back by its id; the call ends what sounds.
  AUD_CHECK(aud_graph_cancel(i.f.graph, i.node, 7) == AUD_OK);
  AUD_CHECK(aud_graph_close_notes(i.f.graph, i.node, 3) == AUD_OK);
  AUD_CHECK(i.render() == Arrived({{3, off(60)}}));
  AUD_CHECK(i.render() == Arrived({{3, on(64)}}));
}

AUD_TEST(close_notes_refuses_what_it_cannot_close) {
  Fixture f(0, 1, 256, [](AudGraphConfig& c) { c.event_queue_capacity = 4; });
  const int32_t node = f.node("aud.test.inputs");
  AUD_CHECK(aud_graph_close_notes(nullptr, node, 0) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_close_notes(f.graph, AUD_GRAPH_NODE, 0) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_close_notes(f.graph, 42, 0) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_graph_close_notes(f.graph, node, 0) == AUD_ERROR_STATE);
  f.commit([] {});
  AUD_CHECK(aud_graph_close_notes(f.graph, node, 8) == AUD_ERROR_INVALID_ARGUMENT);
  int32_t result = AUD_OK;
  for (int n = 0; n < 100 && result == AUD_OK; ++n) {
    result = aud_graph_close_notes(f.graph, node, 7);
  }
  AUD_CHECK(result == AUD_ERROR_QUEUE_FULL);
  aud_graph_start(f.graph);
  f.render(64);
  f.commit([&] { aud_graph_remove_node(f.graph, node); });
  AUD_CHECK(aud_graph_close_notes(f.graph, node, 0) == AUD_ERROR_RETIRED);
}

AUD_TEST(close_notes_closes_what_a_parked_node_waits_for) {
  ParkedFixture p;
  p.sendWhileParked(p.node, {noteOn(60), noteOn(62)});
  AUD_CHECK(aud_graph_close_notes(p.f.graph, p.node, 0) == AUD_OK);
  p.f.render(64);
  AUD_CHECK(p.held() == 0 && g_lastPreset->events == 4);
}
