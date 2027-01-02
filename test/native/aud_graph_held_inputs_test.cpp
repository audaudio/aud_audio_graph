// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of what a node holds of the connections that lead to it: the
// notes and the pedals that came over one end when it goes, alone or with the
// node it came from, each once and only those nobody else holds at that input.

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_graph_held_fixture.hpp"
#include "aud_graph_internal.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

void emit(const AudHostApi* host, void* instance, AudEvent event,
          uint32_t port = 0) {
  event.port = port;
  host->emit_event(host->host, instance, &event);
}

// Begins note 70 in its first block and never ends it.
struct Forgetful {
  const AudHostApi* host;
  bool began = false;
};

const AudNodeDescriptor* forgetful() {
  static const AudNodeVTable vtable = [] {
    AudNodeVTable v = kEmitterVTable;
    v.create = [](const AudNodeDescriptor*, const AudHostApi* host) -> void* {
      return new Forgetful{host};
    };
    v.destroy = [](void* instance) { delete static_cast<Forgetful*>(instance); };
    v.process = [](void* instance, const AudProcessContext*) {
      auto* self = static_cast<Forgetful*>(instance);
      if (!self->began) emit(self->host, instance, noteOn(70));
      self->began = true;
    };
    return v;
  }();
  static const AudNodeDescriptor descriptor =
      emitterWith("aud.test.forgetful", &vtable);
  return &descriptor;
}

// Plays note 72 on and off with every block, and for a tail of a tenth of a
// second.
const AudNodeDescriptor* playsItsTail() {
  static const AudNodeVTable vtable = [] {
    AudNodeVTable v = kEmitterVTable;
    v.process = [](void* instance, const AudProcessContext* context) {
      const bool begins = context->sample_position / 256 % 2 == 0;
      emit(static_cast<Emitter*>(instance)->host, instance,
           begins ? noteOn(72) : noteOff(72));
    };
    v.get_tail = [](void*) { return 4800u; };
    return v;
  }();
  static const AudNodeDescriptor descriptor = [] {
    AudNodeDescriptor d = emitterWith("aud.test.plays_its_tail", &vtable);
    d.capabilities |= AUD_NODE_CAP_TAIL;
    return d;
  }();
  return &descriptor;
}

// Emits every event it receives on both of its outputs.
const AudNodeDescriptor* twice() {
  static const AudNodeVTable vtable = [] {
    AudNodeVTable v = kEmitterVTable;
    v.process = [](void* instance, const AudProcessContext* context) {
      const AudHostApi* host = static_cast<Emitter*>(instance)->host;
      for (uint32_t i = 0; i < context->num_events; ++i) {
        emit(host, instance, context->events[i], 0);
        emit(host, instance, context->events[i], 1);
      }
    };
    return v;
  }();
  static const AudNodeDescriptor descriptor =
      emitterWith("aud.test.twice", &vtable);
  return &descriptor;
}

// A recorder the transport does not reset.
const AudNodeDescriptor* steadyRecorder() {
  static const AudNodeDescriptor descriptor = [] {
    AudNodeDescriptor d = kRecorderDescriptor;
    d.type_id = "aud.test.steady_recorder";
    d.capabilities &= ~kResets;
    return d;
  }();
  return &descriptor;
}

// A recorder, and the nodes that play it at its one event input.
struct BehindFixture {
  Fixture f;
  int32_t recorder = 0;
  const void* heardBy = nullptr;

  explicit BehindFixture(std::function<void(AudGraphConfig&)> tweak = nullptr)
      : f(0, 1, 256, std::move(tweak)) {
    recorder = f.node(registered(steadyRecorder()));
    heardBy = g_recorders.back();
  }

  // Registers a node type of these tests and returns its id.
  const char* registered(const AudNodeDescriptor* type) {
    const AudHostApi* host = aud_graph_host_api(f.graph);
    AUD_CHECK(host->register_node_type(host->host, type) == AUD_OK);
    return type->type_id;
  }

  // A node in front of the recorder.
  int32_t front(const char* type = "aud.test.emitter") {
    const int32_t node = f.node(type);
    connect(node, recorder);
    return node;
  }

  int32_t front(const AudNodeDescriptor* type) {
    return front(registered(type));
  }

  void connect(int32_t from, int32_t to, uint32_t port = 0) {
    f.commit([&] {
      AUD_CHECK(aud_graph_connect_events(f.graph, from, port, to, 0) == AUD_OK);
    });
  }

  void disconnect(int32_t from, uint32_t port = 0) {
    f.commit([&] {
      AUD_CHECK(aud_graph_disconnect_events(f.graph, from, port, recorder, 0) ==
                AUD_OK);
    });
  }

  void remove(int32_t node) {
    f.commit([&] {
      AUD_CHECK(aud_graph_remove_node(f.graph, node) == AUD_OK);
    });
  }

  // Sends events to a node and returns what the recorder hears in the block.
  Words send(int32_t node, const Events& events) {
    for (const AudEvent& event : events) {
      AUD_CHECK(aud_graph_send_event(f.graph, node, &event, nullptr, 0) ==
                AUD_OK);
    }
    return hear();
  }

  // Renders some blocks, the events of the host in the first one, and returns
  // what the recorder hears in all of them.
  Words hear(int blocks = 1, const Events& played = {}) {
    g_records.clear();
    f.render(256, nullptr, played.data(), static_cast<uint32_t>(played.size()));
    for (int i = 1; i < blocks; ++i) f.render(256);
    Words words;
    for (const Record& record : g_records) {
      if (record.node == heardBy) words.push_back(record.word0);
    }
    return words;
  }

  // What the recorder holds.
  const aud::HeldInputs& held() {
    return aud::instanceOf(f.graph, recorder)->heldInputs;
  }
};

// The two ways a connection goes.
void forEachWay(
    const std::function<void(BehindFixture&,
                             const std::function<void(int32_t)>&)>& body) {
  for (const bool removes : {true, false}) {
    BehindFixture s;
    body(s, [&s, removes](int32_t node) {
      if (removes) {
        s.remove(node);
      } else {
        s.disconnect(node);
      }
    });
  }
}

}  // namespace

// ############################################################################

AUD_TEST(a_note_a_node_began_itself_ends_behind_it) {
  forEachWay([](BehindFixture& s, const std::function<void(int32_t)>& goes) {
    const int32_t node = s.front(forgetful());
    aud_graph_start(s.f.graph);
    AUD_CHECK(s.hear() == Words({on(70)}));
    goes(node);
    // In the block that adopts the change, once.
    AUD_CHECK(s.hear() == Words({off(70)}));
    AUD_CHECK(s.hear(10).empty());
    AUD_CHECK(s.held().count == 0);
  });
}

AUD_TEST(a_note_a_node_passed_on_ends_outside_too) {
  Fixture f;
  const AudHostApi* host = aud_graph_host_api(f.graph);
  AUD_CHECK(host->register_node_type(host->host, forgetful()) == AUD_OK);
  const int32_t first = f.node(forgetful()->type_id);
  const int32_t second = f.node("aud.test.emitter");
  f.commit([&] {
    aud_graph_connect_events(f.graph, first, 0, second, 0);
    aud_graph_connect_events(f.graph, second, 0, kGraph, 0);
  });
  aud_graph_start(f.graph);
  AUD_CHECK(handedOut(f, {}, 64) == Words({on(70)}));
  f.commit([&] { aud_graph_remove_node(f.graph, first); });
  AUD_CHECK(handedOut(f, {}, 64) == Words({off(70)}));
  for (int i = 0; i < 10; ++i) AUD_CHECK(handedOut(f, {}, 64).empty());
}

AUD_TEST(what_a_node_handed_on_ends_once_with_its_pedals) {
  forEachWay([](BehindFixture& s, const std::function<void(int32_t)>& goes) {
    const int32_t node = s.front();
    aud_graph_start(s.f.graph);
    AUD_CHECK(s.send(node, {pedal(64, 127), pedal(66, 1), pedal(67, 127),
                            noteOn(60), noteOn(62), noteOff(62)})
                  .size() == 6);
    goes(node);
    // The node gets the note off of its note too and hands it on to nobody.
    AUD_CHECK(sorted(s.hear()) ==
              sorted({off(60), ccWord(64, 0), ccWord(66, 0)}));
    AUD_CHECK(s.hear(10).empty());
    AUD_CHECK(s.held().count == 0);
  });
}

AUD_TEST(what_came_as_midi_2_ends_as_midi_2) {
  BehindFixture s;
  const int32_t node = s.front();
  aud_graph_start(s.f.graph);
  s.send(node, {midi2(AUD_UMP_STATUS_NOTE_ON, 60, 0x80000000u),
                midi2(AUD_UMP_STATUS_CONTROL_CHANGE, 64, 0xFFFFFFFFu)});
  s.remove(node);
  AUD_CHECK(s.hear().size() == 2);
  for (const Record& record : g_records) {
    AUD_CHECK(aud_ump_message_type(record.word0) ==
              AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE);
    AUD_CHECK(aud_ump_group(record.word0) == 1);
    AUD_CHECK(aud_ump_channel(record.word0) == 3);
    const bool isPedal = aud_ump_status(record.word0) ==
                         AUD_UMP_STATUS_CONTROL_CHANGE;
    AUD_CHECK(aud_ump_note(record.word0) == (isPedal ? 64u : 60u));
    AUD_CHECK(isPedal ? record.word1 == 0
                      : aud_ump_is_note_off(record.word0, record.word1));
  }
}

AUD_TEST(what_others_play_at_the_same_input_goes_on) {
  forEachWay([](BehindFixture& s, const std::function<void(int32_t)>& goes) {
    const int32_t node = s.front(forgetful());
    const int32_t other = s.front();
    aud_graph_start(s.f.graph);
    AUD_CHECK(s.send(other, {noteOn(64), pedal(64, 127)}).size() == 3);
    // A note sent to the node itself came over no connection.
    AUD_CHECK(s.send(s.recorder, {noteOn(50)}) == Words({on(50)}));
    goes(node);
    AUD_CHECK(s.hear(10) == Words({off(70)}));
    AUD_CHECK(s.send(other, {noteOff(64), pedal(64, 0)}).size() == 2);
    AUD_CHECK(s.send(s.recorder, {noteOff(50)}) == Words({off(50)}));
    AUD_CHECK(s.held().count == 0);
  });
}

AUD_TEST(a_note_and_a_pedal_two_of_them_hold_end_with_the_last) {
  for (const bool goesFirst : {true, false}) {
    forEachWay([&](BehindFixture& s, const std::function<void(int32_t)>& goes) {
      const int32_t node = s.front();
      const int32_t other = s.front();
      aud_graph_start(s.f.graph);
      const Events played = {noteOn(60), pedal(64, 127)};
      s.send(goesFirst ? node : other, played);
      s.send(goesFirst ? other : node, played);
      goes(node);
      AUD_CHECK(s.hear(10).empty());
      goes(other);
      AUD_CHECK(sorted(s.hear()) == sorted({off(60), ccWord(64, 0)}));
      AUD_CHECK(s.hear(10).empty());
    });
  }
}

AUD_TEST(two_that_go_together_end_what_both_hold_once) {
  BehindFixture s;
  const int32_t first = s.front();
  const int32_t second = s.front();
  aud_graph_start(s.f.graph);
  for (const int32_t node : {first, second}) {
    s.send(node, {noteOn(60), pedal(64, 127)});
  }
  s.f.commit([&] {
    aud_graph_remove_node(s.f.graph, first);
    aud_graph_remove_node(s.f.graph, second);
  });
  AUD_CHECK(sorted(s.hear()) == sorted({off(60), ccWord(64, 0)}));
  AUD_CHECK(s.hear(10).empty());
}

AUD_TEST(a_note_that_ended_for_one_ended_for_all) {
  // The first note off of a pitch ends it, as on any input; the node that goes
  // later holds nothing any more.
  BehindFixture s;
  const int32_t node = s.front();
  const int32_t other = s.front();
  aud_graph_start(s.f.graph);
  s.send(node, {noteOn(60)});
  s.send(other, {noteOn(60)});
  AUD_CHECK(s.send(other, {noteOff(60)}) == Words({off(60)}));
  s.remove(node);
  AUD_CHECK(s.hear(10).empty());
}

AUD_TEST(the_graph_keeps_a_note_it_plays_past_the_node_that_goes) {
  BehindFixture s;
  const int32_t node = s.front();
  s.connect(kGraph, node);
  s.connect(kGraph, s.recorder);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.hear(1, {noteOn(60)}) == Words({on(60), on(60)}));
  s.remove(node);
  AUD_CHECK(s.hear(10).empty());
  AUD_CHECK(s.hear(1, {noteOff(60)}) == Words({off(60)}));
}

AUD_TEST(a_connection_ends_what_came_over_it_and_not_over_its_twin) {
  BehindFixture s;
  const int32_t node = s.front(twice());
  s.connect(node, s.recorder, 1);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.send(node, {noteOn(60)}) == Words({on(60), on(60)}));
  s.disconnect(node, 0);
  AUD_CHECK(s.hear(10).empty());
  s.disconnect(node, 1);
  AUD_CHECK(s.hear(10) == Words({off(60)}));
}

AUD_TEST(a_removed_node_plays_its_tail_for_nobody) {
  BehindFixture s;
  const int32_t node = s.front(playsItsTail());
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.hear() == Words({on(72)}));
  s.remove(node);
  AUD_CHECK(s.hear() == Words({off(72)}));
  AUD_CHECK(s.f.countNotifications(AUD_NOTIFY_NODE_DONE) == 0);
  AUD_CHECK(s.hear(40).empty());
  AUD_CHECK(s.f.countNotifications(AUD_NOTIFY_NODE_DONE) == 1);
}

AUD_TEST(a_node_that_was_not_removed_after_all_ends_nothing) {
  BehindFixture s;
  const int32_t node = s.front();
  const int32_t other = s.front();
  aud_graph_start(s.f.graph);
  s.send(node, {noteOn(60), pedal(64, 127)});
  aud_graph_begin(s.f.graph);
  aud_graph_remove_node(s.f.graph, node);
  aud_graph_rollback(s.f.graph);
  s.f.commit([] {});
  AUD_CHECK(s.hear(3).empty());
  const int32_t failed = s.f.commit([&] {
    aud_graph_remove_node(s.f.graph, node);
    const int32_t third = s.f.node("aud.test.emitter");
    aud_graph_connect_events(s.f.graph, other, 0, third, 0);
    aud_graph_connect_events(s.f.graph, third, 0, other, 0);
  });
  AUD_CHECK(failed == AUD_ERROR_CYCLE);
  aud_graph_rollback(s.f.graph);
  AUD_CHECK(s.hear(3).empty());
  AUD_CHECK(s.send(node, {noteOff(60), pedal(64, 0)}).size() == 2);
}

AUD_TEST(a_note_that_is_closed_in_the_same_block_gets_one_note_off) {
  // By a stop of the graph, by the call that closes the input, and by the
  // release of an event source there.
  for (const int by : {0, 1, 2}) {
    BehindFixture s;
    const int32_t node = s.front(forgetful());
    aud_graph_start(s.f.graph);
    AUD_CHECK(s.hear() == Words({on(70)}));
    AudEventSource* source = makeSource(s.f, s.recorder);
    if (by == 0) aud_graph_stop(s.f.graph);
    s.remove(node);
    if (by == 0) aud_graph_start(s.f.graph);
    if (by == 1) aud_graph_close_notes(s.f.graph, s.recorder, 0);
    if (by == 2) aud_event_source_release(source);
    AUD_CHECK(s.hear(3) == Words({off(70)}));
  }
}

AUD_TEST(every_note_of_a_block_keeps_the_one_who_plays_it) {
  // The node plays at the start of the block and the graph behind it, though the
  // events of the graph are in the block first.
  BehindFixture s;
  const int32_t node = s.front();
  s.connect(kGraph, s.recorder);
  aud_graph_start(s.f.graph);
  const AudEvent played = noteOn(60);
  aud_graph_send_event(s.f.graph, node, &played, nullptr, 0);
  AudEvent later = noteOn(50);
  later.sample_offset = 100;
  AUD_CHECK(s.hear(1, {later}) == Words({on(60), on(50)}));
  s.remove(node);
  AUD_CHECK(s.hear(3) == Words({off(60)}));
  s.disconnect(kGraph);
  AUD_CHECK(s.hear(3) == Words({off(50)}));
}

AUD_TEST(a_node_that_passes_events_on_holds_no_note_after_a_stop) {
  // The nodes behind it close their notes themselves, so it gets no note off:
  // what it held before the stop keeps no later note alive.
  Fixture f;
  const int32_t node = f.node("aud.test.emitter");
  const int32_t split = f.node(AUD_GRAPH_CHANNEL_SPLIT_TYPE_ID);
  f.commit([&] {
    aud_graph_connect_events(f.graph, kGraph, 0, split, 0);
    aud_graph_connect_events(f.graph, node, 0, split, 0);
  });
  const auto& held = aud::instanceOf(f.graph, split)->heldInputs;
  aud_graph_start(f.graph);
  const AudEvent played[] = {noteOn(60), pedal(64, 127)};
  f.render(256, nullptr, played, 2);
  AUD_CHECK(held.count == 2);
  aud_graph_stop(f.graph);
  aud_graph_start(f.graph);
  f.render(256);
  AUD_CHECK(held.count == 1);  // the pedal is still down
  aud_graph_send_event(f.graph, node, &played[0], nullptr, 0);
  f.render(256);
  AUD_CHECK(aud::instanceOf(f.graph, split)->notes.count == 1);
  f.commit([&] { aud_graph_remove_node(f.graph, node); });
  f.render(256);
  AUD_CHECK(aud::instanceOf(f.graph, split)->notes.count == 0);
  AUD_CHECK(held.count == 1);
}

AUD_TEST(an_input_beyond_those_a_note_key_tells_apart_loses_nothing) {
  constexpr uint32_t kInputs = 300;
  static const std::vector<AudEventPortDescriptor> inputs(kInputs, kEventIn[0]);
  static const AudNodeDescriptor many = [] {
    AudNodeDescriptor d = kRecorderDescriptor;
    d.type_id = "aud.test.many_inputs";
    d.num_event_inputs = kInputs;
    d.event_inputs = inputs.data();
    return d;
  }();
  Fixture f;
  const AudHostApi* host = aud_graph_host_api(f.graph);
  AUD_CHECK(host->register_node_type(host->host, &many) == AUD_OK);
  const int32_t emitter = f.node("aud.test.emitter");
  const int32_t node = f.node(many.type_id);
  const int32_t other = f.node("aud.test.emitter");
  f.commit([&] {
    AUD_CHECK(aud_graph_connect_events(f.graph, emitter, 0, node, kInputs - 1) ==
              AUD_OK);
  });
  aud_graph_start(f.graph);
  const AudEvent played = noteOn(60);
  aud_graph_send_event(f.graph, emitter, &played, nullptr, 0);
  f.render(256);
  AUD_CHECK(g_records.size() == 1);
  f.commit([&] { aud_graph_remove_node(f.graph, other); });
  f.render(256);
  AUD_CHECK(g_records.size() == 1);
}

// ############################################################################
// What a node holds of one that is reset

namespace {

// A playing transport, and a soloist it resets in front of the recorder, which
// it does not reset.
struct ResetFixture : BehindFixture {
  int32_t node = 0;

  explicit ResetFixture(const AudNodeDescriptor* type = soloist(false),
                        std::function<void(AudGraphConfig&)> tweak = nullptr)
      : BehindFixture(std::move(tweak)) {
    node = front(type);
  }

  void start() {
    AUD_CHECK(aud_graph_start(f.graph) == AUD_OK);
    AUD_CHECK(f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
    AUD_CHECK(hear().empty());
  }

  // The next block brings the reset.
  void reset(Reset kind) { resetBy(f, kind); }

  void whileParked(int32_t parked, const std::function<void()>& body) {
    whileSaved(f, parked, body);
  }
};

// Passes its events on by the terms of the ABI, on both of its outputs: the
// engine forgets its notes at a reset and gives it no note off.
const AudNodeDescriptor* passesTwice() {
  static const AudNodeDescriptor descriptor = [] {
    AudNodeDescriptor d = emitterWith("aud.test.passes_twice", twice()->vtable);
    d.capabilities |= kResets | AUD_NODE_CAP_PASSES_EVENTS;
    return d;
  }();
  return &descriptor;
}

}  // namespace

AUD_TEST(a_note_a_node_forgot_at_a_reset_ends_behind_it) {
  for (const Reset kind : kTransportResets) {
    ResetFixture s;
    s.start();
    AUD_CHECK(s.send(s.node, {begins(70), begins(71), ends(71)}) ==
              Words({on(70), on(71), off(71)}));
    s.reset(kind);
    // The node has a block to end it itself, then the graph does, once.
    AUD_CHECK(s.hear().empty());
    AUD_CHECK(s.hear() == Words({off(70)}));
    AUD_CHECK(s.hear(8).empty());
    AUD_CHECK(s.held().count == 0);
  }
  // A stop or a prepare of the graph closes the input of every node at once.
  for (const Reset kind : kGraphResets) {
    ResetFixture s;
    s.start();
    s.send(s.node, {begins(70)});
    s.reset(kind);
    AUD_CHECK(s.hear() == Words({off(70)}));
    AUD_CHECK(s.hear(8).empty());
    AUD_CHECK(s.held().count == 0);
  }
}

AUD_TEST(a_note_a_node_forgot_at_a_reset_ends_in_every_node_and_outside) {
  for (const Reset kind : kTransportResets) {
    ResetFixture s;
    // A node between, that passes the note to the recorder and outside.
    const int32_t between = s.front(steadySoloist());
    s.connect(s.node, between);
    s.connect(between, kGraph);
    s.start();
    AUD_CHECK(handedOut(s.f, {}, 64).empty());
    const AudEvent event = begins(70);
    aud_graph_send_event(s.f.graph, s.node, &event, nullptr, 0);
    g_records.clear();
    AUD_CHECK(handedOut(s.f, {}, 64) == Words({on(70)}));
    AUD_CHECK(g_records.size() == 2);
    s.reset(kind);
    g_records.clear();
    AUD_CHECK(handedOut(s.f, {}, 64).empty());
    AUD_CHECK(handedOut(s.f, {}, 64) == Words({off(70)}));
    for (int i = 0; i < 8; ++i) AUD_CHECK(handedOut(s.f, {}, 64).empty());
    // The recorder held it twice, of the node and of the one between.
    AUD_CHECK(s.held().count == 0);
    AUD_CHECK(!g_records.empty() && g_records.back().word0 == off(70));
  }
}

AUD_TEST(what_a_node_ends_itself_at_a_reset_ends_once_behind_it) {
  for (const Reset kind : kTransportResets) {
    ResetFixture s(soloist(true));
    s.start();
    s.send(s.node, {begins(70), noteOn(60)});
    s.reset(kind);
    // Its own one, and the one it passed on by the note off it gets.
    AUD_CHECK(s.hear() == Words({off(70), off(60)}));
    AUD_CHECK(s.hear(8).empty());
    AUD_CHECK(s.held().count == 0);
  }
}

AUD_TEST(what_a_node_plays_after_its_reset_goes_on_behind_it) {
  for (const Reset kind : kTransportResets) {
    for (const bool isTidy : {false, true}) {
      ResetFixture s(soloist(isTidy));
      s.start();
      s.send(s.node, {begins(70), begins(71)});
      s.reset(kind);
      // A new note and one it forgot and strikes again, in the block of the
      // reset.
      Words begun = {on(72), on(70)};
      if (isTidy) begun = {off(70), off(71), on(72), on(70)};
      AUD_CHECK(s.send(s.node, {begins(72), begins(70)}) == begun);
      AUD_CHECK(s.hear(8) == (isTidy ? Words() : Words({off(71)})));
      AUD_CHECK(s.send(s.node, {ends(72), ends(70)}) ==
                Words({off(72), off(70)}));
      AUD_CHECK(s.held().count == 0);
    }
  }
}

AUD_TEST(a_note_struck_again_behind_a_reset_ends_first) {
  ResetFixture s;
  s.start();
  s.send(s.node, {begins(70)});
  s.reset(Reset::transportStop);
  AUD_CHECK(s.hear().empty());
  AUD_CHECK(s.send(s.node, {begins(70)}) == Words({off(70), on(70)}));
  AUD_CHECK(s.hear(8).empty());
  AUD_CHECK(s.send(s.node, {ends(70)}) == Words({off(70)}));
}

AUD_TEST(every_reset_ends_behind_a_node_what_came_before_it) {
  ResetFixture s;
  s.start();
  // A reset with every block, and a note with every one of them.
  for (uint32_t i = 0; i < 6; ++i) {
    s.reset(Reset::transportSeek);
    Words expected = {on(60 + i)};
    if (i > 1) expected.insert(expected.begin(), off(60 + i - 2));
    AUD_CHECK(s.send(s.node, {begins(60 + i)}) == expected);
  }
  AUD_CHECK(s.hear(8) == Words({off(64)}));
  AUD_CHECK(s.held().count == 1);
}

AUD_TEST(what_others_play_goes_on_past_a_reset) {
  for (const Reset kind : kTransportResets) {
    for (const bool isFirst : {true, false}) {
      ResetFixture s;
      const int32_t other = s.front(steadySoloist());
      s.start();
      AUD_CHECK(s.send(s.recorder, {noteOn(50)}) == Words({on(50)}));
      // Both play note 70.
      s.send(isFirst ? s.node : other, {begins(70)});
      s.send(isFirst ? other : s.node, {begins(70)});
      s.send(s.node, {begins(71)});
      s.send(other, {noteOn(64)});
      s.reset(kind);
      AUD_CHECK(s.hear(10) == Words({off(71)}));
      // A note off goes before the controller that has the node play one.
      AUD_CHECK(s.send(other, {ends(70), noteOff(64)}) ==
                Words({off(64), off(70)}));
      AUD_CHECK(s.send(s.recorder, {noteOff(50)}) == Words({off(50)}));
      AUD_CHECK(s.held().count == 0);
    }
  }
}

AUD_TEST(two_that_are_reset_end_a_note_both_forgot_once) {
  for (const Reset kind : kTransportResets) {
    ResetFixture s;
    const int32_t other = s.f.node(soloist(false)->type_id);
    s.connect(other, s.recorder);
    s.start();
    s.send(s.node, {begins(70)});
    s.send(other, {begins(70)});
    s.reset(kind);
    AUD_CHECK(s.hear(10) == Words({off(70)}));
    AUD_CHECK(s.held().count == 0);
  }
}

AUD_TEST(a_fixed_block_of_a_reset_node_comes_before_the_end_behind_it) {
  for (const Reset kind : kTransportResets) {
    for (const bool isTidy : {false, true}) {
      // The node gets every fourth block of the graph one of its own.
      ResetFixture s(fixedSoloist(isTidy), [](AudGraphConfig& config) {
        config.max_frames = 4 * 256;
      });
      s.start();
      AUD_CHECK(s.hear(3).empty());
      AUD_CHECK(s.send(s.node, {begins(70)}).empty());
      AUD_CHECK(s.hear(3) == Words({on(70)}));
      s.reset(kind);
      AUD_CHECK(s.hear(3).empty());
      AUD_CHECK(s.hear() == (isTidy ? Words({off(70)}) : Words()));
      AUD_CHECK(s.hear() == (isTidy ? Words() : Words({off(70)})));
      AUD_CHECK(s.hear(12).empty());
      AUD_CHECK(s.held().count == 0);
    }
  }
}

AUD_TEST(a_reset_that_waits_for_its_node_ends_what_it_forgets_behind_it) {
  for (const Reset kind : kTransportResets) {
    for (const bool isTidy : {false, true}) {
      ResetFixture s(soloist(isTidy));
      s.start();
      s.send(s.node, {begins(70)});
      s.whileParked(s.node, [&] {
        s.reset(kind);
        AUD_CHECK(s.hear(3).empty());
      });
      AUD_CHECK(s.hear() == (isTidy ? Words({off(70)}) : Words()));
      AUD_CHECK(s.hear() == (isTidy ? Words() : Words({off(70)})));
      AUD_CHECK(s.hear(8).empty());
      AUD_CHECK(s.held().count == 0);
    }
  }
}

AUD_TEST(a_node_that_waits_gets_the_end_of_what_was_forgotten_before_it) {
  // A node between them waits, and hands on what it gets then.
  for (const Reset kind : kTransportResets) {
    for (const bool isTidy : {false, true}) {
      for (const bool beganBefore : {false, true}) {
        ResetFixture s(steadySoloist());
        const int32_t waits = s.node;
        const int32_t first = s.f.node(s.registered(soloist(isTidy)));
        s.connect(first, waits);
        s.start();
        if (beganBefore) {
          AUD_CHECK(s.send(first, {begins(70)}) == Words({on(70)}));
        }
        s.whileParked(waits, [&] {
          if (!beganBefore) s.send(first, {begins(70)});
          s.send(first, {pedal(64, 127)});
          s.reset(kind);
          AUD_CHECK(s.hear(3).empty());
        });
        Words heard = {ccWord(64, 127)};
        if (!beganBefore) heard.insert(heard.begin(), on(70));
        if (isTidy) heard.push_back(off(70));
        AUD_CHECK(s.hear() == heard);
        AUD_CHECK(sorted(s.hear()) ==
                  (isTidy ? Words({ccWord(64, 0)})
                          : sorted({off(70), ccWord(64, 0)})));
        AUD_CHECK(s.hear(8).empty());
        AUD_CHECK(s.held().count == 0);
        AUD_CHECK(aud::instanceOf(s.f.graph, waits)->heldInputs.count == 0);
      }
    }
  }
}

AUD_TEST(what_a_node_plays_after_its_reset_waits_and_goes_on) {
  for (const Reset kind : kTransportResets) {
    for (const int blocks : {0, 1}) {
      ResetFixture s(steadySoloist());
      const int32_t waits = s.node;
      const int32_t first = s.f.node(s.registered(soloist(false)));
      s.connect(first, waits);
      s.start();
      s.whileParked(waits, [&] {
        s.send(first, {begins(70), begins(71)});
        s.reset(kind);
        for (int i = 0; i < blocks; ++i) s.hear();
        s.send(first, {begins(70)});
      });
      AUD_CHECK(s.hear(8) == Words({on(70), on(71), on(70), off(71)}));
      AUD_CHECK(s.send(first, {ends(70)}) == Words({off(70)}));
      AUD_CHECK(s.hear(8).empty());
      AUD_CHECK(s.held().count == 0);
    }
  }
}

AUD_TEST(a_reset_lifts_the_pedals_a_node_passed_on) {
  for (const Reset kind : kEveryReset) {
    ResetFixture s;
    s.start();
    s.send(s.node, {pedal(64, 127), pedal(66, 127), pedal(64, 127, 2),
                    pedal(67, 127), noteOn(60)});
    s.reset(kind);
    // One that the player lifts in the block of the reset and one that goes
    // down there again.
    const Words words = s.send(s.node, {pedal(66, 0), pedal(64, 90, 2)});
    const Words played = {ccWord(66, 0), ccWord(64, 90, 2)};
    AUD_CHECK(words.size() > 2 && words.front() == off(60));
    AUD_CHECK(Words(words.end() - 2, words.end()) == played);
    AUD_CHECK(s.hear() == Words({ccWord(64, 0)}));
    AUD_CHECK(s.hear(8).empty());
    AUD_CHECK(s.send(s.node, {pedal(64, 0, 2)}) == Words({ccWord(64, 0, 2)}));
    AUD_CHECK(s.held().count == 0);
  }
}

AUD_TEST(a_pedal_somebody_else_holds_stays_down_past_a_reset) {
  for (const Reset kind : kTransportResets) {
    ResetFixture s;
    const int32_t other = s.front(steadySoloist());
    s.start();
    s.send(s.node, {pedal(64, 127), pedal(66, 127)});
    s.send(other, {pedal(64, 127)});
    s.send(s.recorder, {pedal(66, 127)});
    s.reset(kind);
    AUD_CHECK(s.hear(10).empty());
    AUD_CHECK(s.send(other, {pedal(64, 0)}) == Words({ccWord(64, 0)}));
    AUD_CHECK(s.send(s.recorder, {pedal(66, 0)}) == Words({ccWord(66, 0)}));
    AUD_CHECK(s.held().count == 0);
  }
}

AUD_TEST(a_node_that_passes_events_on_ends_its_notes_behind_it_at_a_reset) {
  for (const Reset kind : kTransportResets) {
    for (const uint32_t port : {0u, 1u}) {
      ResetFixture s(passesTwice());
      if (port == 1) {
        s.connect(s.node, s.recorder, 1);
        s.disconnect(s.node, 0);
      }
      s.start();
      AUD_CHECK(s.send(s.node, {noteOn(60)}) == Words({on(60)}));
      s.reset(kind);
      AUD_CHECK(s.hear(10) == Words({off(60)}));
      AUD_CHECK(s.held().count == 0);
    }
  }
}

AUD_TEST(a_node_that_goes_after_its_reset_ends_its_notes_once_behind_it) {
  for (const Reset kind : kTransportResets) {
    for (const int blocks : {0, 1, 2}) {
      ResetFixture s;
      s.start();
      s.send(s.node, {begins(70)});
      s.reset(kind);
      Words ended = blocks == 0 ? Words() : s.hear(blocks);
      s.remove(s.node);
      const Words rest = s.hear(8);
      ended.insert(ended.end(), rest.begin(), rest.end());
      AUD_CHECK(ended == Words({off(70)}));
      AUD_CHECK(s.held().count == 0);
    }
  }
}

// ############################################################################
// A node that waits while its state is saved

namespace {

// A preset two emitters play, that gets nothing while its state is saved.
struct ParkedFixture {
  Fixture f;
  int32_t preset = 0;
  int32_t emitters[2] = {};

  ParkedFixture() {
    preset = f.node("aud.test.preset");
    for (int32_t& emitter : emitters) emitter = f.node("aud.test.emitter");
    f.commit([&] {
      f.connect(preset, kGraph);
      for (const int32_t emitter : emitters) {
        aud_graph_connect_events(f.graph, emitter, 0, preset, 0);
      }
    });
    aud_graph_start(f.graph);
    f.render(64);
  }

  void play(int which, const AudEvent& event) {
    aud_graph_send_event(f.graph, emitters[which], &event, nullptr, 0);
    f.render(64);
  }

  void whileParked(std::function<void()> body) {
    g_lastPreset->duringStateCall = std::move(body);
    uint8_t state[16];
    size_t size = 0;
    AUD_CHECK(aud_graph_node_save_state(f.graph, preset, state, sizeof(state),
                                        &size) == AUD_OK);
    g_lastPreset->duringStateCall = nullptr;
  }

  // What the preset heard since the last call, over some blocks.
  size_t heard(int blocks = 4) {
    for (int i = 0; i < blocks; ++i) f.render(64);
    const size_t count = g_lastPreset->events - before;
    before = g_lastPreset->events;
    return count;
  }

  size_t before = 0;
};

}  // namespace

AUD_TEST(a_note_that_waited_for_a_node_ends_behind_itself) {
  ParkedFixture s;
  s.whileParked([&s] { s.play(0, noteOn(60)); });
  s.f.commit([&] { aud_graph_remove_node(s.f.graph, s.emitters[0]); });
  AUD_CHECK(s.heard() == 2 && g_lastPreset->held() == 0);
}

AUD_TEST(a_note_off_that_waited_for_a_node_is_the_only_one) {
  ParkedFixture s;
  s.play(0, noteOn(60));
  AUD_CHECK(s.heard() == 1);
  s.whileParked([&s] { s.play(0, noteOff(60)); });
  s.f.commit([&] { aud_graph_remove_node(s.f.graph, s.emitters[0]); });
  AUD_CHECK(s.heard() == 1 && g_lastPreset->held() == 0);
}

AUD_TEST(a_note_another_one_began_while_the_node_waited_goes_on) {
  ParkedFixture s;
  s.play(0, noteOn(60));
  AUD_CHECK(s.heard() == 1);
  s.whileParked([&s] { s.play(1, noteOn(60)); });
  s.f.commit([&] { aud_graph_remove_node(s.f.graph, s.emitters[0]); });
  AUD_CHECK(s.heard() == 1 && g_lastPreset->held() == 1);
  s.play(1, noteOff(60));
  AUD_CHECK(s.heard() == 1 && g_lastPreset->held() == 0);
}

AUD_TEST(what_finds_no_room_in_the_block_ends_with_a_later_one) {
  // Another node waits with more events than the table of a block takes.
  BehindFixture s([](AudGraphConfig& config) {
    config.max_events_per_block = 64;
  });
  const int32_t node = s.front();
  const int32_t preset = s.f.node("aud.test.preset");
  s.connect(kGraph, preset);
  aud_graph_start(s.f.graph);
  s.send(node, {noteOn(60), pedal(64, 127)});
  const size_t table = s.f.graph->blockEvents.size();
  g_lastPreset->duringStateCall = [&] {
    const Events idle(64, pedal(1, 5));
    for (size_t sent = 0; sent < table; sent += idle.size()) s.hear(1, idle);
    s.remove(node);
    AUD_CHECK(s.hear().empty());
    AUD_CHECK(s.held().gone == 2);
    // The note off of the removed node itself took a place for one block only.
    AUD_CHECK(s.hear() == Words({ccWord(64, 0)}));
  };
  uint8_t state[16];
  size_t size = 0;
  AUD_CHECK(aud_graph_node_save_state(s.f.graph, preset, state, sizeof(state),
                                      &size) == AUD_OK);
  g_lastPreset->duringStateCall = nullptr;
  AUD_CHECK(s.hear(3) == Words({off(60)}));
  AUD_CHECK(s.held().count == 0);
}

// ############################################################################
// The table itself

AUD_TEST(held_inputs_take_as_many_as_they_have_room_for) {
  aud::HeldInputs held;
  const uint32_t capacity = aud::HeldInputs::kCapacity;
  for (uint32_t i = 0; i < capacity + 20; ++i) held.begin(i << 8, {7, 0});
  AUD_CHECK(held.count == capacity);
  // The same once more takes no place, and what was not held ends nothing.
  held.begin(0, {7, 0});
  held.end((capacity + 1) << 8);
  AUD_CHECK(held.count == capacity);
  held.end(5 << 8);
  AUD_CHECK(held.count == capacity - 1);
  held.begin(capacity << 8, {aud::EventOrigin::kGone, 0});
  AUD_CHECK(held.count == capacity && held.gone == 1);
  held.end(capacity << 8);
  AUD_CHECK(held.count == capacity - 1 && held.gone == 0);
}
