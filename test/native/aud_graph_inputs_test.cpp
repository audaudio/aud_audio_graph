// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of a node with several event inputs: the engine keeps the
// notes of each input apart, delivers, orders and takes back events there,
// and closes the notes of one input without those of another.

#include <algorithm>
#include <cstdint>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_graph_internal.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

// What a record says in the words of a test.
struct Seen {
  uint32_t port;
  uint32_t offset;
  bool on;
  uint32_t note;

  bool operator==(const Seen& other) const {
    return port == other.port && offset == other.offset && on == other.on &&
           note == other.note;
  }
};

// The records of one recorder, those of the notes only.
std::vector<Seen> notesOf(const void* recorder) {
  std::vector<Seen> seen;
  for (const Record& r : g_records) {
    if (r.node != recorder || r.type != AUD_EVENT_UMP) continue;
    const bool on = aud_ump_is_note_on(r.word0, r.word1) != 0;
    if (!on && !aud_ump_is_note_off(r.word0, r.word1)) continue;
    seen.push_back({r.port, r.offset, on, aud_ump_note(r.word0)});
  }
  return seen;
}

// Sorted by input and note, for note offs whose order says nothing.
std::vector<Seen> sorted(std::vector<Seen> seen) {
  std::sort(seen.begin(), seen.end(), [](const Seen& a, const Seen& b) {
    return a.port < b.port || (a.port == b.port && a.note < b.note);
  });
  return seen;
}

// A node with eight event inputs that plays into the output of the graph.
struct InputsFixture {
  Fixture f;
  int32_t node;
  const void* recorder;

  InputsFixture() {
    node = f.node("aud.test.inputs");
    recorder = g_recorders.back();
    f.commit([&] { f.connect(node, AUD_GRAPH_NODE); });
    aud_graph_start(f.graph);
    f.render(64);
  }

  int32_t send(const AudEvent& event, const AudTimestamp* at = nullptr,
               uint32_t id = 0) {
    return aud_graph_send_event(f.graph, node, &event, at, id);
  }

  // Renders blocks and returns the notes that arrived in them.
  std::vector<Seen> render(uint32_t frames = 64, uint32_t blocks = 1) {
    g_records.clear();
    for (uint32_t i = 0; i < blocks; ++i) f.render(frames);
    return notesOf(recorder);
  }
};

using Notes = std::vector<Seen>;

}  // namespace

// ############################################################################
// What the engine keeps by input

AUD_TEST(inputs_keep_the_same_note_apart) {
  InputsFixture s;
  AUD_CHECK(s.send(noteOn(60, 100, 0)) == AUD_OK);
  AUD_CHECK(s.send(noteOn(60, 100, 3)) == AUD_OK);
  AUD_CHECK(s.send(noteOn(60, 100, kTestInputs)) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(s.render() == Notes({{0, 0, true, 60}, {3, 0, true, 60}}));
  // The note off of one input leaves the note of the other: the stop closes
  // that one alone, at its input.
  s.send(noteOff(60, 0));
  AUD_CHECK(s.render() == Notes({{0, 0, false, 60}}));
  aud_graph_stop(s.f.graph);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.render() == Notes({{3, 0, false, 60}}));
  AUD_CHECK(s.render().empty());
}

AUD_TEST(inputs_close_their_notes_at_a_stop_and_with_their_node) {
  InputsFixture s;
  for (const uint32_t port : {0u, 3u, 7u}) s.send(noteOn(60, 100, port));
  s.render();
  aud_graph_stop(s.f.graph);
  aud_graph_start(s.f.graph);
  const Notes offs({{0, 0, false, 60}, {3, 0, false, 60}, {7, 0, false, 60}});
  AUD_CHECK(sorted(s.render()) == offs);
  for (const uint32_t port : {0u, 3u, 7u}) s.send(noteOn(60, 100, port));
  s.render();
  s.f.commit([&] { aud_graph_remove_node(s.f.graph, s.node); });
  AUD_CHECK(sorted(s.render()) == offs);
}

AUD_TEST(inputs_rank_a_note_off_by_the_notes_of_their_own) {
  InputsFixture s;
  s.send(noteOn(60, 100, 3));
  s.render();
  // Input 3 holds the note: its note off comes before the note on that was
  // sent first, and the note sounds again.
  const AudTimestamp at = atSample(64 * 2 + 10);
  s.send(noteOn(60, 100, 3), &at);
  s.send(noteOff(60, 3), &at);
  AUD_CHECK(s.render() == Notes({{3, 10, false, 60}, {3, 10, true, 60}}));
  // Input 5 holds nothing: its note off keeps its place behind the note on,
  // whatever input 3 holds.
  const AudTimestamp later = atSample(64 * 3 + 10);
  s.send(noteOn(60, 100, 5), &later);
  s.send(noteOff(60, 5), &later);
  AUD_CHECK(s.render() == Notes({{5, 10, true, 60}, {5, 10, false, 60}}));
}

AUD_TEST(inputs_take_events_with_a_time_and_give_them_back) {
  InputsFixture s;
  const AudTimestamp at = atSample(64 * 2 + 20);
  AUD_CHECK(s.send(noteOn(60, 100, 3), &at, 7) == AUD_OK);
  AUD_CHECK(s.send(noteOn(62, 100, 4), &at, 8) == AUD_OK);
  AUD_CHECK(aud_graph_cancel(s.f.graph, s.node, 7) == AUD_OK);
  AUD_CHECK(s.render(64, 3) == Notes({{4, 20, true, 62}}));
}

AUD_TEST(a_cancellation_reaches_what_came_with_it_in_one_block) {
  // Both are sent before the next block, and the time lies in that block: the
  // events never wait in the scheduler.
  InputsFixture s;
  const AudTimestamp at = atSample(64 + 20);
  s.send(noteOn(60, 100, 3), &at, 7);
  s.send(noteOn(62, 100, 3), &at, 8);
  s.send(noteOn(64, 100, 4), nullptr, 7);
  AUD_CHECK(aud_graph_cancel(s.f.graph, s.node, 7) == AUD_OK);
  // What is sent behind it with the same id stays, in its order.
  s.send(noteOn(65, 100, 3), &at, 7);
  s.send(noteOn(66, 100, 3), &at, 7);
  AUD_CHECK(s.render() == Notes({{4, 0, true, 64},
                                 {3, 20, true, 62},
                                 {3, 20, true, 65},
                                 {3, 20, true, 66}}));
  // All of a node, and everything.
  const AudTimestamp later = atSample(2 * 64 + 20);
  s.send(noteOn(70, 100, 3), &later, 1);
  aud_graph_cancel(s.f.graph, s.node, 0);
  s.send(noteOn(71, 100, 3), &later, 0);
  aud_graph_cancel(s.f.graph, AUD_GRAPH_NODE, 0);
  AUD_CHECK(s.render(64, 3).empty());
  AUD_CHECK(s.f.stats().scheduled == 0);
}

AUD_TEST(a_range_of_ids_is_taken_back_at_once) {
  InputsFixture s;
  const AudTimestamp soon = atSample(64 + 20);
  const AudTimestamp later = atSample(5 * 64);
  for (uint32_t id = 9; id < 14; ++id) {
    s.send(noteOn(60 + id, 100, 3), id % 2 == 0 ? &soon : &later, id);
  }
  s.send(noteOn(60, 100, 3), &later, 0);
  AUD_CHECK(aud_graph_cancel_ids(s.f.graph, s.node, 10, 12) == AUD_OK);
  AUD_CHECK(s.render(64, 6) == Notes({{3, 0, true, 69},
                                      {3, 0, true, 73},
                                      {3, 0, true, 60}}));
  AUD_CHECK(aud_graph_cancel_ids(s.f.graph, AUD_GRAPH_NODE, 1, UINT32_MAX) ==
            AUD_OK);
  AUD_CHECK(aud_graph_cancel_ids(s.f.graph, s.node, 0, 5) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_cancel_ids(s.f.graph, s.node, 5, 4) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_cancel_ids(s.f.graph, 4711, 1, 4) ==
            AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_graph_cancel_ids(nullptr, s.node, 1, 4) ==
            AUD_ERROR_INVALID_ARGUMENT);
}

AUD_TEST(a_note_is_one_in_both_kinds_of_midi) {
  InputsFixture s;
  uint32_t words[2];
  aud_ump_midi2_note(0, 0, 1, 60, 0x9000, 0, 0, words);
  const AudEvent on2 = aud_event_ump(words, 2, 0, 3);
  aud_ump_midi2_note(0, 0, 0, 60, 0x9000, 0, 0, words);
  const AudEvent off2 = aud_event_ump(words, 2, 0, 3);
  // Begun in one kind and ended in the other, it is closed: a stop has nothing
  // left to end.
  s.send(on2);
  s.send(noteOff(60, 3));
  s.send(noteOn(62, 100, 3));
  AUD_CHECK(s.render().size() == 3);
  s.send(on2);
  s.render();
  // Its note off comes before a note on of the same frame, as in one kind.
  s.send(noteOn(60, 100, 3));
  s.send(off2);
  AUD_CHECK(s.render() == Notes({{3, 0, false, 60}, {3, 0, true, 60}}));
  // What the engine closes, it closes in the kind of the last note on.
  s.send(on2);
  s.render();
  aud_graph_stop(s.f.graph);
  aud_graph_start(s.f.graph);
  AUD_CHECK(sorted(s.render()) ==
            Notes({{3, 0, false, 60}, {3, 0, false, 62}}));
  for (const Record& r : g_records) {
    AUD_CHECK(aud_ump_message_type(r.word0) ==
              (aud_ump_note(r.word0) == 60 ? AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE
                                           : AUD_UMP_TYPE_MIDI1_CHANNEL_VOICE));
  }
}

AUD_TEST(inputs_share_the_limit_of_running_notes) {
  InputsFixture s;
  // Two inputs with 128 notes each fill the tracker of the node.
  for (uint32_t note = 0; note < 128; ++note) {
    s.send(noteOn(note, 100, 1));
    s.send(noteOn(note, 100, 2));
  }
  s.send(noteOn(60, 100, 3));
  AUD_CHECK(s.render().size() == 256);
  uint32_t refused = 0;
  for (const AudGraphNotification& n : s.f.takeAll()) {
    if (n.type == AUD_NOTIFY_DIAGNOSTIC && n.node == s.node) refused += n.count;
  }
  AUD_CHECK(refused == 1);
  aud_graph_stop(s.f.graph);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.render().size() == 256);
}

AUD_TEST(inputs_get_what_other_nodes_and_the_host_play) {
  Fixture f;
  const int32_t emitter = f.node("aud.test.emitter");
  const int32_t node = f.node("aud.test.inputs");
  const void* recorder = g_recorders.back();
  f.commit([&] {
    f.connect(node, AUD_GRAPH_NODE);
    AUD_CHECK(aud_graph_connect_events(f.graph, emitter, 0, node, 5) == AUD_OK);
    AUD_CHECK(aud_graph_connect_events(f.graph, AUD_GRAPH_NODE, 0, node, 6) ==
              AUD_OK);
    AUD_CHECK(aud_graph_connect_events(f.graph, emitter, 0, node,
                                       kTestInputs) ==
              AUD_ERROR_INVALID_ARGUMENT);
  });
  aud_graph_start(f.graph);
  const AudEvent emitted = noteOn(60);
  aud_graph_send_event(f.graph, emitter, &emitted, nullptr, 0);
  AudEvent host = noteOn(61);
  host.sample_offset = 9;
  f.render(64, nullptr, &host, 1);
  AUD_CHECK(notesOf(recorder) == Notes({{5, 0, true, 60}, {6, 9, true, 61}}));
  // The emitter goes: the note off it hands on arrives at input 5.
  g_records.clear();
  f.commit([&] { aud_graph_remove_node(f.graph, emitter); });
  f.render(64);
  AUD_CHECK(notesOf(recorder) == Notes({{5, 0, false, 60}}));
}

// ############################################################################
// A source that goes

AUD_TEST(a_released_source_closes_the_notes_of_its_input_only) {
  InputsFixture s;
  AudEventSource* source = makeSource(
      s.f, s.node, AUD_SOURCE_TIMING_IMMEDIATE, 0, 0, 3);
  AUD_CHECK(source != nullptr);
  s.send(noteOn(60, 100, 0));
  s.send(noteOn(64, 100, 2));
  pushWord(source, noteOn(60).words[0]);
  pushWord(source, noteOn(62).words[0]);
  pushWord(source, ccWord(64, 127));
  AUD_CHECK(sorted(s.render()) == Notes({{0, 0, true, 60},
                                         {2, 0, true, 64},
                                         {3, 0, true, 60},
                                         {3, 0, true, 62}}));
  aud_event_source_release(source);
  AUD_CHECK(sorted(s.render()) ==
            Notes({{3, 0, false, 60}, {3, 0, false, 62}}));
  // The pedal lifts at the same input.
  AUD_CHECK(g_records.size() == 3 && g_records.back().port == 3 &&
            g_records.back().word0 == ccWord(64, 0));
  // Its retirement closes what it plays afterwards; the other inputs go on
  // until the stop.
  pushWord(source, noteOn(65).words[0]);
  s.render();
  AUD_CHECK(aud_graph_destroy_event_source(s.f.graph, source) == AUD_OK);
  AUD_CHECK(s.render() == Notes({{3, 0, false, 65}}));
  aud_graph_stop(s.f.graph);
  aud_graph_start(s.f.graph);
  AUD_CHECK(sorted(s.render()) ==
            Notes({{0, 0, false, 60}, {2, 0, false, 64}}));
}

AUD_TEST(a_release_beyond_the_table_keeps_the_notes_of_every_input) {
  // The table of a block holds 816 events here.
  Fixture f(0, 1, 64, [](AudGraphConfig& c) { c.max_events_per_block = 16; });
  const int32_t node = f.node("aud.test.inputs");
  const void* recorder = g_recorders.back();
  f.commit([&] { f.connect(node, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  f.render(64);
  AudEventSource* source =
      makeSource(f, node, AUD_SOURCE_TIMING_IMMEDIATE, 0, 4096, 1);
  const AudEvent other = noteOn(5, 100, 2);
  aud_graph_send_event(f.graph, node, &other, nullptr, 0);
  for (uint32_t note = 0; note < 100; ++note) {
    pushWord(source, noteOn(note).words[0]);
  }
  for (int i = 0; i < 10; ++i) f.render(64);
  AUD_CHECK(notesOf(recorder).size() == 101);
  g_records.clear();
  // 780 controllers take the table of the block in which the release begins,
  // so that the notes close in the next one.
  for (int i = 0; i < 780; ++i) pushWord(source, ccWord(7, 1));
  aud_event_source_release(source);
  f.render(64);
  const size_t first = notesOf(recorder).size();
  AUD_CHECK(first < 100);
  for (int i = 0; i < 3; ++i) f.render(64);
  const std::vector<Seen> closed = notesOf(recorder);
  AUD_CHECK(closed.size() == 100);
  for (const Seen& s : closed) AUD_CHECK(!s.on && s.port == 1);
  g_records.clear();
  aud_graph_stop(f.graph);
  aud_graph_start(f.graph);
  f.render(64);
  AUD_CHECK(notesOf(recorder) == Notes({{2, 0, false, 5}}));
}

// ############################################################################
// A connection that goes

namespace {

// Two emitters that play inputs of their own of one node.
struct EmittersFixture {
  Fixture f;
  int32_t emitters[2];
  int32_t node;
  const void* recorder;

  explicit EmittersFixture(uint32_t secondPort = 4) {
    emitters[0] = f.node("aud.test.emitter");
    emitters[1] = f.node("aud.test.emitter");
    node = f.node("aud.test.inputs");
    recorder = g_recorders.back();
    f.commit([&] {
      f.connect(node, AUD_GRAPH_NODE);
      aud_graph_connect_events(f.graph, emitters[0], 0, node, 2);
      aud_graph_connect_events(f.graph, emitters[1], 0, node, secondPort);
    });
    aud_graph_start(f.graph);
  }

  void play(uint32_t emitter, const AudEvent& event) {
    AUD_CHECK(aud_graph_send_event(f.graph, emitters[emitter], &event, nullptr,
                                   0) == AUD_OK);
  }

  int32_t disconnect(uint32_t emitter, uint32_t port) {
    return f.commit([&] {
      AUD_CHECK(aud_graph_disconnect_events(f.graph, emitters[emitter], 0,
                                            node, port) == AUD_OK);
    });
  }

  int32_t connect(uint32_t emitter, uint32_t port) {
    return f.commit([&] {
      AUD_CHECK(aud_graph_connect_events(f.graph, emitters[emitter], 0, node,
                                         port) == AUD_OK);
    });
  }

  std::vector<Seen> render(uint32_t blocks = 1) {
    g_records.clear();
    for (uint32_t i = 0; i < blocks; ++i) f.render(64);
    return notesOf(recorder);
  }
};

}  // namespace

AUD_TEST(a_removed_connection_closes_the_notes_of_its_input) {
  EmittersFixture s;
  s.play(0, noteOn(60));
  s.play(0, noteOn(62));
  s.play(1, noteOn(60));
  AUD_CHECK(s.render().size() == 3);
  s.disconnect(0, 2);
  // In the block that adopts the change, at its input only, once.
  AUD_CHECK(sorted(s.render()) ==
            Notes({{2, 0, false, 60}, {2, 0, false, 62}}));
  AUD_CHECK(s.render(3).empty());
  // What the emitter plays afterwards goes nowhere; the other plays on.
  s.play(0, noteOff(60));
  s.play(1, noteOff(60));
  AUD_CHECK(s.render() == Notes({{4, 0, false, 60}}));
}

AUD_TEST(a_connection_that_stays_closes_nothing) {
  EmittersFixture s;
  s.play(0, noteOn(60));
  s.render();
  // Taken away and made again in one transaction, it was never gone.
  s.f.commit([&] {
    aud_graph_disconnect_events(s.f.graph, s.emitters[0], 0, s.node, 2);
    aud_graph_connect_events(s.f.graph, s.emitters[0], 0, s.node, 2);
  });
  AUD_CHECK(s.render(2).empty());
  // A transaction that is rolled back removes nothing.
  aud_graph_begin(s.f.graph);
  aud_graph_disconnect_events(s.f.graph, s.emitters[0], 0, s.node, 2);
  aud_graph_rollback(s.f.graph);
  s.f.commit([] {});
  AUD_CHECK(s.render(2).empty());
  s.play(0, noteOff(60));
  AUD_CHECK(s.render() == Notes({{2, 0, false, 60}}));
}

AUD_TEST(removed_connections_close_when_their_program_is_skipped) {
  EmittersFixture s;
  s.play(0, noteOn(60));
  s.play(1, noteOn(64));
  s.render();
  // Three programs before the next block: the audio thread sees the last one
  // only, which also closes what the first ones disconnected.
  s.disconnect(0, 2);
  s.disconnect(1, 4);
  s.f.commit([] {});
  AUD_CHECK(sorted(s.render()) ==
            Notes({{2, 0, false, 60}, {4, 0, false, 64}}));
  // A connection made again plays, and no later program closes it.
  s.connect(0, 2);
  s.play(0, noteOn(65));
  AUD_CHECK(s.render() == Notes({{2, 0, true, 65}}));
  s.f.commit([] {});
  AUD_CHECK(s.render(2).empty());
}

AUD_TEST(a_connection_made_again_before_the_next_block_was_never_gone) {
  EmittersFixture s;
  s.play(0, noteOn(60));
  s.render();
  s.disconnect(0, 2);
  s.connect(0, 2);
  AUD_CHECK(s.render(2).empty());
  s.play(0, noteOff(60));
  AUD_CHECK(s.render() == Notes({{2, 0, false, 60}}));
  // Removed once more behind that, it is gone.
  s.play(0, noteOn(62));
  s.render();
  s.disconnect(0, 2);
  s.connect(0, 2);
  s.disconnect(0, 2);
  AUD_CHECK(s.render() == Notes({{2, 0, false, 62}}));
  // With a block in between it was gone, and nothing closes twice.
  s.connect(0, 2);
  s.play(0, noteOn(64));
  s.render();
  s.disconnect(0, 2);
  AUD_CHECK(s.render() == Notes({{2, 0, false, 64}}));
  s.connect(0, 2);
  AUD_CHECK(s.render(2).empty());
}

AUD_TEST(a_connection_made_again_hides_no_other_that_went) {
  EmittersFixture s(2);
  s.play(0, noteOn(60));
  s.play(1, noteOn(64));
  s.render();
  // Both lead into one input; only one of them comes back.
  s.disconnect(0, 2);
  s.disconnect(1, 2);
  s.connect(0, 2);
  AUD_CHECK(sorted(s.render()) ==
            Notes({{2, 0, false, 60}, {2, 0, false, 64}}));
}

AUD_TEST(removed_connections_do_not_pile_up_without_a_block) {
  // No block renders, so that no program is ever adopted.
  EmittersFixture s;
  for (int i = 0; i < 50; ++i) {
    s.disconnect(0, 2);
    s.connect(0, 2);
  }
  AUD_CHECK(s.f.graph->disconnected.empty());
  // Emitters that come and go leave one entry at the input they led to.
  for (int i = 0; i < 50; ++i) {
    const int32_t emitter = s.f.node("aud.test.emitter");
    const auto route = [&](bool connect) {
      const auto call =
          connect ? aud_graph_connect_events : aud_graph_disconnect_events;
      s.f.commit([&] { call(s.f.graph, emitter, 0, s.node, 4); });
    };
    route(true);
    route(false);
    s.f.commit([&] { aud_graph_remove_node(s.f.graph, emitter); });
  }
  AUD_CHECK(s.f.graph->disconnected.size() == 1);
  s.disconnect(0, 2);
  AUD_CHECK(s.f.graph->disconnected.size() == 2);
  s.render();
  s.f.commit([] {});
  AUD_CHECK(s.f.graph->disconnected.empty());
}

AUD_TEST(a_removed_connection_closes_the_input_it_shared) {
  // The tracker knows the input and not who plays it: the note of the other
  // connection closes too, its next one sounds.
  EmittersFixture s(2);
  s.play(0, noteOn(60));
  s.play(1, noteOn(64));
  s.render();
  s.disconnect(0, 2);
  AUD_CHECK(sorted(s.render()) ==
            Notes({{2, 0, false, 60}, {2, 0, false, 64}}));
  s.play(1, noteOn(65));
  AUD_CHECK(s.render() == Notes({{2, 0, true, 65}}));
}

AUD_TEST(a_removed_connection_of_the_graph_closes_what_the_host_played) {
  InputsFixture s;
  s.f.commit([&] {
    aud_graph_connect_events(s.f.graph, AUD_GRAPH_NODE, 0, s.node, 6);
  });
  const AudEvent on = noteOn(60);
  s.f.render(64, nullptr, &on, 1);
  s.f.commit([&] {
    aud_graph_disconnect_events(s.f.graph, AUD_GRAPH_NODE, 0, s.node, 6);
  });
  AUD_CHECK(s.render() == Notes({{6, 0, false, 60}}));
}

AUD_TEST(a_removed_connection_closes_a_note_a_parked_node_waits_for) {
  // While a state call runs the node gets no events: a note on that came over
  // the connection meanwhile is postponed, and closes behind itself.
  Fixture f;
  const int32_t emitter = f.node("aud.test.emitter");
  const int32_t preset = f.node("aud.test.preset");
  f.commit([&] {
    f.connect(preset, AUD_GRAPH_NODE);
    aud_graph_connect_events(f.graph, emitter, 0, preset, 0);
  });
  aud_graph_start(f.graph);
  f.render(64);
  g_lastPreset->duringStateCall = [&f, emitter] {
    const AudEvent on = noteOn(60);
    aud_graph_send_event(f.graph, emitter, &on, nullptr, 0);
    f.render(64);
  };
  uint8_t state[16];
  size_t size = 0;
  AUD_CHECK(aud_graph_node_save_state(f.graph, preset, state, sizeof(state),
                                      &size) == AUD_OK);
  g_lastPreset->duringStateCall = nullptr;
  AUD_CHECK(g_lastPreset->events == 0);
  f.commit([&] {
    aud_graph_disconnect_events(f.graph, emitter, 0, preset, 0);
  });
  f.render(64);
  AUD_CHECK(g_lastPreset->events == 2 && g_lastPreset->held() == 0);
}

// ############################################################################
// The call that closes an input

AUD_TEST(close_notes_ends_the_notes_of_one_input) {
  InputsFixture s;
  s.send(noteOn(60, 100, 1));
  s.send(noteOn(60, 100, 2));
  s.send(noteOn(64, 100, 2));
  s.render();
  AUD_CHECK(aud_graph_close_notes(s.f.graph, s.node, 2) == AUD_OK);
  AUD_CHECK(sorted(s.render()) ==
            Notes({{2, 0, false, 60}, {2, 0, false, 64}}));
  // Nothing is left to close there; input 1 goes on.
  AUD_CHECK(aud_graph_close_notes(s.f.graph, s.node, 2) == AUD_OK);
  AUD_CHECK(s.render(64, 2).empty());
  s.send(noteOff(60, 1));
  AUD_CHECK(s.render() == Notes({{1, 0, false, 60}}));
}

AUD_TEST(close_notes_keeps_its_place_among_the_events) {
  InputsFixture s;
  s.send(noteOn(60, 100, 2));
  s.render();
  // In one block: a running note its own note off ends, a note that is struck
  // again, a new one, one that begins and ends, then the call, then a note on
  // of the same pitch.
  s.send(noteOn(61, 100, 2));
  s.render();
  s.send(noteOff(60, 2));
  s.send(noteOn(61, 100, 2));
  s.send(noteOn(62, 100, 2));
  s.send(noteOn(63, 100, 2));
  s.send(noteOff(63, 2));
  s.send(noteOn(62, 100, 3));
  AUD_CHECK(aud_graph_close_notes(s.f.graph, s.node, 2) == AUD_OK);
  s.send(noteOn(62, 100, 2));
  const std::vector<Seen> seen = s.render();
  std::vector<bool> at[128];
  for (const Seen& note : seen) {
    if (note.port == 2) at[note.note].push_back(note.on);
  }
  using Life = std::vector<bool>;
  AUD_CHECK(at[60] == Life({false}));
  AUD_CHECK(at[61] == Life({false, true, false}));
  AUD_CHECK(at[62] == Life({true, false, true}));
  AUD_CHECK(at[63] == Life({true, false}));
  // What sounds now is the note behind the call and that of input 3.
  aud_graph_stop(s.f.graph);
  aud_graph_start(s.f.graph);
  AUD_CHECK(sorted(s.render()) ==
            Notes({{2, 0, false, 62}, {3, 0, false, 62}}));
}

AUD_TEST(close_notes_keeps_the_end_a_cancellation_would_take) {
  // The note off is due at the start of the block, so the closing counts on it;
  // the cancellation behind the closing comes too late.
  InputsFixture s;
  s.send(noteOn(60, 100, 2));
  s.render();
  const AudTimestamp start = atSample(2 * 64);
  s.send(noteOff(60, 2), &start, 7);
  s.send(noteOn(61, 100, 2));
  s.send(noteOff(61, 2), &start, 7);
  aud_graph_close_notes(s.f.graph, s.node, 2);
  aud_graph_cancel(s.f.graph, s.node, 7);
  AUD_CHECK(s.render() == Notes({{2, 0, false, 60},
                                 {2, 0, true, 61},
                                 {2, 0, false, 61}}));
}

AUD_TEST(close_notes_leaves_what_waits_for_its_time) {
  InputsFixture s;
  const AudTimestamp sameBlock = atSample(64 + 9);
  const AudTimestamp later = atSample(3 * 64 + 5);
  s.send(noteOn(60, 100, 2), &sameBlock);
  s.send(noteOn(62, 100, 2), &later);
  aud_graph_close_notes(s.f.graph, s.node, 2);
  AUD_CHECK(s.render() == Notes({{2, 9, true, 60}}));
  AUD_CHECK(s.render(64, 2) == Notes({{2, 5, true, 62}}));
}

AUD_TEST(close_notes_refuses_what_has_no_such_input) {
  InputsFixture s;
  AUD_CHECK(aud_graph_close_notes(nullptr, s.node, 0) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_close_notes(s.f.graph, s.node, kTestInputs) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_close_notes(s.f.graph, 4711, 0) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_graph_close_notes(s.f.graph, AUD_GRAPH_NODE, 0) ==
            AUD_ERROR_INVALID_ARGUMENT);
  const int32_t loose = s.f.node("aud.test.recorder");
  AUD_CHECK(aud_graph_close_notes(s.f.graph, loose, 0) == AUD_ERROR_STATE);
  // A call for a node that goes before the block takes it does no harm.
  s.send(noteOn(60, 100, 2));
  s.render();
  AUD_CHECK(aud_graph_close_notes(s.f.graph, s.node, 2) == AUD_OK);
  s.f.commit([&] { aud_graph_remove_node(s.f.graph, s.node); });
  AUD_CHECK(aud_graph_close_notes(s.f.graph, s.node, 2) == AUD_ERROR_RETIRED);
  AUD_CHECK(s.render() == Notes({{2, 0, false, 60}}));
}
