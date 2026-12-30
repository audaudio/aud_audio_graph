// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of notes at several event inputs of one node: each input
// has its running notes, so the same key at two inputs is two notes. They are
// delivered, ranked, taken back and closed input by input.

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
