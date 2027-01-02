// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of what the graph holds outside: the notes and the pedals
// that left it over a connection end when that connection goes, alone or with
// the node it came from, and when that node is reset and does not end them
// itself, each once and only those, whoever takes the events and however little
// room there is.

#include <algorithm>
#include <atomic>
#include <functional>
#include <thread>
#include <utility>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_graph_internal.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

constexpr int32_t kGraph = AUD_GRAPH_NODE;

using Words = std::vector<uint32_t>;

uint32_t on(uint32_t note, uint32_t channel = 0) {
  return noteOn(note, 100, 0, channel).words[0];
}

uint32_t off(uint32_t note, uint32_t channel = 0) {
  return noteOff(note, 0, channel).words[0];
}

Words sorted(Words words) {
  std::sort(words.begin(), words.end());
  return words;
}

AudEvent pedal(uint32_t controller, uint32_t value, uint32_t channel = 0) {
  const uint32_t word = ccWord(controller, value, channel);
  return aud_event_ump(&word, 1, 0, 0);
}

// A MIDI 2.0 message of channel 3 in group 1, its value in the second word.
AudEvent midi2(uint32_t status, uint32_t index, uint32_t value) {
  const uint32_t words[2] = {aud_ump_midi2_word0(1, status, 3, index, 0),
                             value};
  return aud_event_ump(words, 2, 0, 0);
}

// Plays into the event output and takes what leaves, over connections the tests
// make and take away.
struct OutputsFixture {
  Fixture f;

  explicit OutputsFixture(
      std::function<void(AudGraphConfig&)> tweak = nullptr)
      : f(0, 1, 256, std::move(tweak)) {}

  // Registers a node type of these tests and returns its id.
  const char* registered(const AudNodeDescriptor* type) {
    const AudHostApi* host = aud_graph_host_api(f.graph);
    AUD_CHECK(host->register_node_type(host->host, type) == AUD_OK);
    return type->type_id;
  }

  void connect(int32_t from, int32_t to, uint32_t port = 0) {
    f.commit([&] {
      AUD_CHECK(aud_graph_connect_events(f.graph, from, port, to, 0) == AUD_OK);
    });
  }

  void disconnect(int32_t from, int32_t to, uint32_t port = 0) {
    f.commit([&] {
      AUD_CHECK(aud_graph_disconnect_events(f.graph, from, port, to, 0) ==
                AUD_OK);
    });
  }

  void remove(int32_t node) {
    f.commit([&] {
      AUD_CHECK(aud_graph_remove_node(f.graph, node) == AUD_OK);
    });
  }

  // An emitter the graph plays, which plays out of the graph.
  int32_t emitter() {
    const int32_t node = f.node("aud.test.emitter");
    connect(kGraph, node);
    connect(node, kGraph);
    return node;
  }

  Words play(const std::vector<AudEvent>& events = {},
             uint32_t capacity = 512) {
    return handedOut(f, events, capacity);
  }

  // Plays nothing for some blocks and takes what leaves in all of them.
  Words playBlocks(int blocks) {
    Words all;
    for (int i = 0; i < blocks; ++i) {
      const Words words = play();
      all.insert(all.end(), words.begin(), words.end());
    }
    return all;
  }
};

// An emitter with a process call of its own and two event outputs.
AudNodeDescriptor emitterWith(const char* typeId, const AudNodeVTable* vtable) {
  static const AudEventPortDescriptor outputs[] = {kEventOut[0], kEventOut[0]};
  AudNodeDescriptor descriptor = kEmitterDescriptor;
  descriptor.type_id = typeId;
  descriptor.vtable = vtable;
  descriptor.num_event_outputs = 2;
  descriptor.event_outputs = outputs;
  return descriptor;
}

AudNodeVTable processedBy(void (*process)(void*, const AudProcessContext*)) {
  AudNodeVTable vtable = kEmitterVTable;
  vtable.process = process;
  return vtable;
}

void emit(void* instance, AudEvent event, uint32_t port) {
  const AudHostApi* host = static_cast<Emitter*>(instance)->host;
  event.port = port;
  host->emit_event(host->host, instance, &event);
}

// Begins note 70 in its first block and never ends it.
const AudNodeDescriptor* beginner() {
  static const AudNodeVTable vtable =
      processedBy([](void* instance, const AudProcessContext* context) {
        if (context->sample_position == 0) emit(instance, noteOn(70), 0);
      });
  static const AudNodeDescriptor descriptor =
      emitterWith("aud.test.beginner", &vtable);
  return &descriptor;
}

// Plays note 72 on and off with every block, and for a tail of a tenth of a
// second.
constexpr uint32_t kPlayerTail = 4800;
const AudNodeDescriptor* player() {
  static const AudNodeVTable vtable = [] {
    AudNodeVTable v =
        processedBy([](void* instance, const AudProcessContext* context) {
          const bool begins = context->sample_position / 256 % 2 == 0;
          emit(instance, begins ? noteOn(72) : noteOff(72), 0);
        });
    v.get_tail = [](void*) { return kPlayerTail; };
    return v;
  }();
  static const AudNodeDescriptor descriptor = [] {
    AudNodeDescriptor d = emitterWith("aud.test.player", &vtable);
    d.capabilities |= AUD_NODE_CAP_TAIL;
    return d;
  }();
  return &descriptor;
}

// Emits every event it receives on both of its outputs.
const AudNodeDescriptor* doubler() {
  static const AudNodeVTable vtable =
      processedBy([](void* instance, const AudProcessContext* context) {
        for (uint32_t i = 0; i < context->num_events; ++i) {
          emit(instance, context->events[i], 0);
          emit(instance, context->events[i], 1);
        }
      });
  static const AudNodeDescriptor descriptor =
      emitterWith("aud.test.doubler", &vtable);
  return &descriptor;
}

// Controllers that have a soloist begin and end a note of its own, which is
// their value.
constexpr uint32_t kBegin = 20;
constexpr uint32_t kEnd = 21;

AudEvent begins(uint32_t note) { return pedal(kBegin, note); }
AudEvent ends(uint32_t note) { return pedal(kEnd, note); }

// What runs on the control thread while the state of a soloist is saved.
std::function<void()> g_whileSaved;

// Passes on what it receives and plays notes of its own. A reset has it forget
// them, unless it is a tidy one: that ends them in its next process call.
struct Soloist : Emitter {
  bool isTidy = false;
  bool wasReset = false;
  bool plays[128] = {};
};

template <bool isTidy>
void* soloistCreate(const AudNodeDescriptor*, const AudHostApi* host) {
  auto* soloist = new Soloist();
  soloist->host = host;
  soloist->isTidy = isTidy;
  return soloist;
}

void soloistReset(void* instance, uint32_t) {
  auto* soloist = static_cast<Soloist*>(instance);
  soloist->wasReset = true;
  if (!soloist->isTidy) std::fill_n(soloist->plays, 128, false);
}

void soloistProcess(void* instance, const AudProcessContext* context) {
  auto* soloist = static_cast<Soloist*>(instance);
  for (uint32_t note = 0; soloist->wasReset && note < 128; ++note) {
    if (soloist->plays[note]) emit(instance, noteOff(note), 0);
    soloist->plays[note] = false;
  }
  soloist->wasReset = false;
  for (uint32_t i = 0; i < context->num_events; ++i) {
    const AudEvent& event = context->events[i];
    const uint32_t word = event.words[0];
    const uint32_t note = aud_ump_midi1_data2(word);
    if (word == ccWord(kBegin, note)) {
      emit(instance, noteOn(note), 0);
      soloist->plays[note] = true;
    } else if (word == ccWord(kEnd, note)) {
      emit(instance, noteOff(note), 0);
      soloist->plays[note] = false;
    } else {
      emit(instance, event, 0);
    }
  }
}

template <bool isTidy>
const AudNodeVTable* soloistVTable() {
  static const AudNodeVTable vtable = [] {
    AudNodeVTable v = processedBy(soloistProcess);
    v.create = soloistCreate<isTidy>;
    v.destroy = [](void* instance) { delete static_cast<Soloist*>(instance); };
    v.reset = soloistReset;
    v.save_state = [](void*, void*, size_t, size_t* size) -> int32_t {
      if (g_whileSaved) g_whileSaved();
      *size = 0;
      return AUD_OK;
    };
    v.load_state = [](void*, const void*, size_t, uint32_t) -> int32_t {
      return AUD_OK;
    };
    return v;
  }();
  return &vtable;
}

constexpr uint32_t kResets =
    AUD_NODE_CAP_RESET_ON_STOP | AUD_NODE_CAP_RESET_ON_SEEK;

// A soloist the transport resets.
AudNodeDescriptor soloistWith(const char* typeId, bool isTidy) {
  AudNodeDescriptor d = emitterWith(
      typeId, isTidy ? soloistVTable<true>() : soloistVTable<false>());
  d.capabilities |= kResets | AUD_NODE_CAP_STATE;
  return d;
}

const AudNodeDescriptor* soloist(bool isTidy) {
  static const AudNodeDescriptor forgetful =
      soloistWith("aud.test.forgetful", false);
  static const AudNodeDescriptor tidy = soloistWith("aud.test.tidy", true);
  return isTidy ? &tidy : &forgetful;
}

// A soloist that needs blocks of the largest size.
const AudNodeDescriptor* fixedSoloist(bool isTidy) {
  const auto fixed = [](const char* typeId, bool tidy) {
    AudNodeDescriptor d = soloistWith(typeId, tidy);
    d.capabilities &= ~static_cast<uint32_t>(AUD_NODE_CAP_VARIABLE_BLOCK);
    return d;
  };
  static const AudNodeDescriptor forgetful =
      fixed("aud.test.fixed_forgetful", false);
  static const AudNodeDescriptor tidy = fixed("aud.test.fixed_tidy", true);
  return isTidy ? &tidy : &forgetful;
}

// A soloist the transport does not reset.
const AudNodeDescriptor* steadySoloist() {
  static const AudNodeDescriptor descriptor = [] {
    AudNodeDescriptor d = soloistWith("aud.test.steady", false);
    d.capabilities &= ~kResets;
    return d;
  }();
  return &descriptor;
}

// What resets a node.
enum class Reset { transportStop, transportSeek, graphStop, graphPrepare };

constexpr Reset kTransportResets[] = {Reset::transportStop,
                                      Reset::transportSeek};
constexpr Reset kGraphResets[] = {Reset::graphStop, Reset::graphPrepare};
constexpr Reset kEveryReset[] = {Reset::transportStop, Reset::transportSeek,
                                 Reset::graphStop, Reset::graphPrepare};

// A playing transport, soloists the graph plays, and what resets them.
struct ResetFixture : OutputsFixture {
  explicit ResetFixture(std::function<void(AudGraphConfig&)> tweak = nullptr)
      : OutputsFixture(std::move(tweak)) {}

  int32_t add(const AudNodeDescriptor* type) {
    const int32_t node = f.node(registered(type));
    connect(kGraph, node);
    connect(node, kGraph);
    return node;
  }

  void start() {
    AUD_CHECK(aud_graph_start(f.graph) == AUD_OK);
    AUD_CHECK(f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
    AUD_CHECK(play().empty());
  }

  // The next block brings the reset.
  void reset(Reset kind) {
    if (kind == Reset::transportStop) {
      AUD_CHECK(f.request(AUD_TRANSPORT_REQUEST_STOP) == AUD_OK);
    } else if (kind == Reset::transportSeek) {
      AUD_CHECK(f.request(AUD_TRANSPORT_REQUEST_SEEK, 0, AUD_BEAT_FACTOR) ==
                AUD_OK);
    } else {
      AUD_CHECK(aud_graph_stop(f.graph) == AUD_OK);
      if (kind == Reset::graphPrepare) {
        AUD_CHECK(aud_graph_prepare(f.graph, 0, 0) == AUD_OK);
      }
      AUD_CHECK(aud_graph_start(f.graph) == AUD_OK);
    }
  }

  // Runs the body while a state call keeps the node from its blocks.
  void whileParked(int32_t node, const std::function<void()>& body) {
    g_whileSaved = body;
    uint8_t state = 0;
    size_t size = 0;
    AUD_CHECK(aud_graph_node_save_state(f.graph, node, &state, sizeof(state),
                                        &size) == AUD_OK);
    g_whileSaved = nullptr;
  }
};

}  // namespace

// ############################################################################

AUD_TEST(a_removed_connection_ends_what_a_node_sent_out) {
  OutputsFixture s;
  const int32_t first = s.emitter();
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.play({noteOn(60), noteOn(62), noteOn(64), noteOff(62)}) ==
            Words({on(60), on(62), on(64), off(62)}));
  s.disconnect(first, kGraph);
  // In the block that adopts the change, once; the node plays on for nobody.
  AUD_CHECK(sorted(s.play()) == Words({off(60), off(64)}));
  AUD_CHECK(s.play().empty());
  AUD_CHECK(s.play({noteOff(60), noteOff(64)}).empty());
  AUD_CHECK(s.f.graph->held.count == 0);
}

AUD_TEST(a_removed_connection_ends_only_what_left_over_it) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  const int32_t node = s.emitter();
  aud_graph_start(s.f.graph);
  // The same note leaves twice, and each connection ends its own.
  AUD_CHECK(s.play({noteOn(60)}) == Words({on(60), on(60)}));
  s.disconnect(kGraph, kGraph);
  AUD_CHECK(s.play() == Words({off(60)}));
  AUD_CHECK(s.play({noteOff(60)}) == Words({off(60)}));
  AUD_CHECK(s.play({noteOn(62)}) == Words({on(62)}));
  s.disconnect(node, kGraph);
  AUD_CHECK(s.play() == Words({off(62)}));
}

AUD_TEST(a_removed_connection_ends_the_notes_of_its_output) {
  OutputsFixture s;
  const int32_t node = s.f.node(s.registered(doubler()));
  s.connect(kGraph, node);
  s.connect(node, kGraph, 0);
  s.connect(node, kGraph, 1);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.play({noteOn(60)}) == Words({on(60), on(60)}));
  s.disconnect(node, kGraph, 1);
  AUD_CHECK(s.play() == Words({off(60)}));
  AUD_CHECK(s.play({noteOff(60)}) == Words({off(60)}));
}

AUD_TEST(a_removed_connection_lifts_the_pedals_that_hold_notes) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  // Down: sustain, a little of it is enough, and sostenuto; up again: the one of
  // channel 2. Neither soft nor volume holds a note.
  s.play({pedal(64, 30), pedal(66, 127), pedal(64, 127, 2), pedal(64, 0, 2),
          pedal(67, 127), pedal(7, 100), noteOn(60), noteOff(60), noteOn(62)});
  s.disconnect(kGraph, kGraph);
  AUD_CHECK(sorted(s.play()) ==
            sorted({off(62), ccWord(64, 0), ccWord(66, 0)}));
  AUD_CHECK(s.play().empty());
}

AUD_TEST(a_removed_connection_ends_midi_2_in_its_own_kind) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  const auto control = AUD_UMP_STATUS_CONTROL_CHANGE;
  // A value below a 127th of the range is not up yet.
  s.play({midi2(AUD_UMP_STATUS_NOTE_ON, 60, 0x80000000u),
          midi2(control, 64, 0x00000001u), midi2(control, 66, 0xFFFFFFFFu),
          midi2(control, 66, 0)});
  s.disconnect(kGraph, kGraph);
  AudEvent out[4];
  AudHostRenderRequest request{};
  AUD_CHECK(s.f.renderHost(256, out, 4, &request) == AUD_OK);
  AUD_CHECK(request.num_output_events == 2);
  uint32_t ended = 0;
  for (uint32_t i = 0; i < request.num_output_events; ++i) {
    const uint32_t word = out[i].words[0];
    AUD_CHECK(aud_ump_message_type(word) == AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE);
    AUD_CHECK(aud_ump_group(word) == 1 && aud_ump_channel(word) == 3);
    if (aud_ump_is_note_off(word, out[i].words[1])) {
      AUD_CHECK(aud_ump_note(word) == 60);
      ended += 1;
    } else {
      AUD_CHECK(aud_ump_status(word) == control && aud_ump_note(word) == 64);
      AUD_CHECK(out[i].words[1] == 0);
      ended += 10;
    }
  }
  AUD_CHECK(ended == 11);
}

AUD_TEST(a_connection_out_made_again_before_the_next_block_was_never_gone) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  s.play({noteOn(60), pedal(64, 127)});
  s.disconnect(kGraph, kGraph);
  s.connect(kGraph, kGraph);
  AUD_CHECK(s.play().empty());
  // Nor by a transaction that takes it away and makes it again, or one that is
  // rolled back.
  s.f.commit([&] {
    aud_graph_disconnect_events(s.f.graph, kGraph, 0, kGraph, 0);
    aud_graph_connect_events(s.f.graph, kGraph, 0, kGraph, 0);
  });
  aud_graph_begin(s.f.graph);
  aud_graph_disconnect_events(s.f.graph, kGraph, 0, kGraph, 0);
  aud_graph_rollback(s.f.graph);
  s.f.commit([] {});
  AUD_CHECK(s.play().empty());
  AUD_CHECK(s.play({noteOff(60), pedal(64, 0)}) ==
            Words({off(60), ccWord(64, 0)}));
  // With a block in between it was gone, and no later program ends it twice.
  s.play({noteOn(62)});
  s.disconnect(kGraph, kGraph);
  AUD_CHECK(s.play() == Words({off(62)}));
  s.connect(kGraph, kGraph);
  AUD_CHECK(s.play({noteOn(64)}) == Words({on(64)}));
  s.f.commit([] {});
  AUD_CHECK(s.play().empty());
}

AUD_TEST(connections_out_end_when_their_program_is_skipped) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  const int32_t node = s.emitter();
  aud_graph_start(s.f.graph);
  s.play({noteOn(60)});
  // Three programs before the next block, and the node goes with the last one.
  s.disconnect(kGraph, kGraph);
  s.disconnect(node, kGraph);
  s.f.commit([&] { aud_graph_remove_node(s.f.graph, node); });
  AUD_CHECK(s.play() == Words({off(60), off(60)}));
  AUD_CHECK(s.play().empty());
}

AUD_TEST(what_finds_no_room_outside_ends_with_the_next_block) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  s.play({noteOn(60), noteOn(61), noteOn(62), noteOn(63), pedal(64, 127)});
  const uint64_t dropped = s.f.stats().events_dropped;
  s.disconnect(kGraph, kGraph);
  Words ended;
  for (const size_t count : {2, 2, 1, 0}) {
    const Words words = s.play({}, 2);
    AUD_CHECK(words.size() == count);
    ended.insert(ended.end(), words.begin(), words.end());
  }
  AUD_CHECK(sorted(ended) ==
            sorted({off(60), off(61), off(62), off(63), ccWord(64, 0)}));
  // Nothing was lost, so nothing counts as dropped.
  AUD_CHECK(s.f.stats().events_dropped == dropped);
}

AUD_TEST(what_finds_no_room_outside_outlives_the_node_that_sent_it) {
  for (const bool isDisconnected : {true, false}) {
    OutputsFixture s;
    const int32_t node = s.emitter();
    aud_graph_start(s.f.graph);
    s.play({noteOn(60), noteOn(61), noteOn(62), noteOn(63)});
    if (isDisconnected) s.disconnect(node, kGraph);
    s.remove(node);
    Words ended;
    for (int i = 0; i < 6; ++i) {
      const Words words = s.play({}, 1);
      ended.insert(ended.end(), words.begin(), words.end());
    }
    AUD_CHECK(s.f.countNotifications(AUD_NOTIFY_NODE_DONE) == 1);
    AUD_CHECK(sorted(ended) == Words({off(60), off(61), off(62), off(63)}));
    AUD_CHECK(s.f.stats().events_dropped == 0);
  }
}

AUD_TEST(a_note_that_begins_again_while_its_end_waits_goes_on) {
  aud::HeldEvents held;
  const auto note = [](uint32_t number, int32_t from) {
    aud::HeldEvent event;
    event.route.from = from;
    event.key = 0x20900000u | (number << 8);
    return event;
  };
  held.add(note(60, 1));
  held.add(note(61, 1));
  held.add(note(60, 2));
  held.endRoute(note(0, 1).route);
  held.endRoute(note(0, 1).route);
  AUD_CHECK(held.count == 3 && held.ending == 2);
  held.add(note(60, 1));
  AUD_CHECK(held.count == 3 && held.ending == 1);
  // The note off of one that waits is its end.
  held.remove(note(61, 1));
  held.remove(note(61, 1));
  AUD_CHECK(held.count == 2 && held.ending == 0);
}

AUD_TEST(a_connection_made_again_goes_on_while_its_old_notes_wait_for_room) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  s.play({noteOn(60), noteOn(61), noteOn(62)});
  s.disconnect(kGraph, kGraph);
  AUD_CHECK(s.play({}, 1).size() == 1);
  s.connect(kGraph, kGraph);
  // The two that waited end first, then the new one begins and stays.
  const Words words = s.play({noteOn(60)});
  AUD_CHECK(words.size() == 3 && words.back() == on(60));
  AUD_CHECK(s.play().empty());
  AUD_CHECK(s.f.graph->held.count == 1 && s.f.graph->held.ending == 0);
}

AUD_TEST(a_note_that_did_not_leave_is_not_ended) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.play({noteOn(60), noteOn(61)}, 1) == Words({on(60)}));
  // Neither does a note off that found no room end anything.
  AUD_CHECK(s.play({noteOn(62), noteOff(60)}, 1) == Words({on(62)}));
  s.disconnect(kGraph, kGraph);
  AUD_CHECK(sorted(s.play()) == Words({off(60), off(62)}));
}

AUD_TEST(what_left_as_a_notification_ends_as_one) {
  OutputsFixture s;
  const int32_t node = s.emitter();
  aud_graph_start(s.f.graph);
  const AudEvent played = noteOn(60);
  s.f.render(256, nullptr, &played, 1);
  s.f.takeAll();
  s.disconnect(node, kGraph);
  s.f.render(256);
  s.f.render(256);
  uint32_t ended = 0;
  for (const AudGraphNotification& n : s.f.takeAll()) {
    if (n.type != AUD_NOTIFY_EVENT) continue;
    AUD_CHECK(n.node == node && n.event.words[0] == off(60));
    ended += 1;
  }
  AUD_CHECK(ended == 1);
}

AUD_TEST(what_left_as_a_notification_waits_for_room_in_the_queue) {
  OutputsFixture s([](AudGraphConfig& config) {
    config.notification_capacity = 16;
  });
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  const AudEvent played = noteOn(60);
  s.f.render(256, nullptr, &played, 1);
  // Nobody takes the notifications until the queue is full.
  const AudEvent idle = pedal(1, 5);
  for (int i = 0; i < 40; ++i) s.f.render(256, nullptr, &idle, 1);
  const uint64_t dropped = s.f.stats().notifications_dropped;
  AUD_CHECK(dropped > 0);
  s.disconnect(kGraph, kGraph);
  s.f.render(256);
  const uint64_t after = s.f.stats().notifications_dropped;
  for (int i = 0; i < 5; ++i) s.f.render(256);
  // To wait is not to be dropped.
  AUD_CHECK(s.f.stats().notifications_dropped == after);
  s.f.takeAll();
  s.f.render(256);
  uint32_t ended = 0;
  for (const AudGraphNotification& n : s.f.takeAll()) {
    if (n.type == AUD_NOTIFY_EVENT && n.event.words[0] == off(60)) ended += 1;
  }
  AUD_CHECK(ended == 1);
}

AUD_TEST(notes_beyond_what_the_graph_can_hold_leave_all_the_same) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  // 300 notes on three channels, in blocks that take them.
  size_t left = 0;
  for (uint32_t i = 0; i < 300; ++i) {
    left += s.play({noteOn(i % 100, 100, 0, i / 100)}).size();
  }
  AUD_CHECK(left == 300);
  AUD_CHECK(s.f.graph->held.count == aud::HeldEvents::kCapacity);
  // One that is not held ends as always, and one that is makes room.
  AUD_CHECK(s.play({noteOff(99, 0, 2), noteOff(0)}).size() == 2);
  AUD_CHECK(s.f.graph->held.count == aud::HeldEvents::kCapacity - 1);
  s.disconnect(kGraph, kGraph);
  AUD_CHECK(s.play().size() == aud::HeldEvents::kCapacity - 1);
}

AUD_TEST(a_removed_node_ends_the_note_it_began_itself) {
  OutputsFixture s;
  const int32_t node = s.f.node(s.registered(beginner()));
  s.connect(node, kGraph);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.play() == Words({on(70)}));
  s.remove(node);
  AUD_CHECK(s.play() == Words({off(70)}));
  AUD_CHECK(s.playBlocks(8).empty());
  AUD_CHECK(s.f.graph->held.count == 0);
}

AUD_TEST(a_removed_node_ends_what_it_passed_on_once) {
  OutputsFixture s;
  const int32_t node = s.emitter();
  aud_graph_start(s.f.graph);
  s.play({pedal(64, 127), pedal(66, 127), pedal(67, 127), noteOn(60)});
  s.remove(node);
  // The node gets the note off of its note too and hands it on to nobody.
  AUD_CHECK(sorted(s.play()) ==
            sorted({off(60), ccWord(64, 0), ccWord(66, 0)}));
  AUD_CHECK(s.playBlocks(8).empty());
  AUD_CHECK(s.f.graph->held.count == 0);
}

AUD_TEST(a_removed_node_ends_only_what_left_through_it) {
  OutputsFixture s;
  s.connect(kGraph, kGraph);
  const int32_t stays = s.emitter();
  const int32_t goes = s.f.node(s.registered(doubler()));
  s.connect(kGraph, goes);
  s.connect(goes, kGraph, 0);
  s.connect(goes, kGraph, 1);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.play({noteOn(60)}) == Words(4, on(60)));
  s.remove(goes);
  AUD_CHECK(s.play() == Words(2, off(60)));
  AUD_CHECK(s.playBlocks(8).empty());
  AUD_CHECK(s.play({noteOff(60)}) == Words(2, off(60)));
  s.remove(stays);
  AUD_CHECK(s.playBlocks(8).empty());
}

AUD_TEST(a_removed_node_plays_its_tail_inside_the_graph_only) {
  OutputsFixture s;
  const int32_t node = s.f.node(s.registered(player()));
  const int32_t recorder = s.f.node("aud.test.recorder");
  s.connect(node, kGraph);
  s.connect(node, recorder);
  aud_graph_start(s.f.graph);
  AUD_CHECK(s.play() == Words({on(72)}));
  s.remove(node);
  // The note ends at once and not with the tail, and none begins after it.
  AUD_CHECK(s.play() == Words({off(72)}));
  AUD_CHECK(s.f.countNotifications(AUD_NOTIFY_NODE_DONE) == 0);
  const size_t heard = g_records.size();
  AUD_CHECK(s.playBlocks(kPlayerTail / 256 + 1).empty());
  AUD_CHECK(s.f.countNotifications(AUD_NOTIFY_NODE_DONE) == 1);
  // A node that stays hears the whole tail, as before.
  AUD_CHECK(g_records.size() > heard + 10);
}

AUD_TEST(a_node_whose_removal_is_taken_back_goes_on) {
  OutputsFixture s;
  const int32_t node = s.emitter();
  const int32_t second = s.emitter();
  aud_graph_start(s.f.graph);
  s.disconnect(kGraph, second);
  s.play({noteOn(60), pedal(64, 127)});
  aud_graph_begin(s.f.graph);
  aud_graph_remove_node(s.f.graph, node);
  aud_graph_rollback(s.f.graph);
  s.f.commit([] {});
  AUD_CHECK(s.playBlocks(3).empty());
  // Nor does a commit end anything that fails.
  const int32_t third = s.emitter();
  const int32_t failed = s.f.commit([&] {
    aud_graph_remove_node(s.f.graph, node);
    aud_graph_connect_events(s.f.graph, second, 0, third, 0);
    aud_graph_connect_events(s.f.graph, third, 0, second, 0);
  });
  AUD_CHECK(failed == AUD_ERROR_CYCLE);
  aud_graph_rollback(s.f.graph);
  AUD_CHECK(s.playBlocks(3).empty());
  s.remove(third);
  AUD_CHECK(s.play({noteOff(60), pedal(64, 0)}) ==
            Words({off(60), ccWord(64, 0)}));
}

AUD_TEST(a_node_that_is_gone_leaves_no_entry_behind) {
  OutputsFixture s;
  const int32_t node = s.f.node(s.registered(beginner()));
  s.connect(node, kGraph);
  s.connect(kGraph, kGraph);
  aud_graph_start(s.f.graph);
  AUD_CHECK(sorted(s.play({noteOn(60)})) == Words({on(60), on(70)}));
  AUD_CHECK(s.f.graph->held.count == 2);
  s.f.commit([&] { aud_graph_remove_node(s.f.graph, node); });
  for (int i = 0; i < 8; ++i) s.play();
  AUD_CHECK(s.f.graph->held.count == 1);
}

AUD_TEST(removed_connections_out_do_not_pile_up) {
  // No block renders, so that no program is ever adopted.
  OutputsFixture s;
  const int32_t node = s.emitter();
  for (int i = 0; i < 50; ++i) {
    s.disconnect(node, kGraph);
    s.connect(node, kGraph);
  }
  AUD_CHECK(s.f.graph->disconnected.empty());
  s.disconnect(node, kGraph);
  s.connect(kGraph, kGraph);
  s.disconnect(kGraph, kGraph);
  AUD_CHECK(s.f.graph->disconnected.size() == 2);
  aud_graph_start(s.f.graph);
  s.play();
  s.f.commit([] {});
  AUD_CHECK(s.f.graph->disconnected.empty());
}

// ############################################################################
// What a node began itself and forgot when it was reset

AUD_TEST(a_reset_ends_the_note_a_node_forgot) {
  for (const Reset kind : kEveryReset) {
    ResetFixture s;
    s.add(soloist(false));
    s.start();
    AUD_CHECK(s.play({begins(70), begins(71), ends(71)}) ==
              Words({on(70), on(71), off(71)}));
    s.reset(kind);
    // The node has a block to end it itself, then the graph does, once.
    AUD_CHECK(s.play().empty());
    AUD_CHECK(s.play() == Words({off(70)}));
    AUD_CHECK(s.playBlocks(8).empty());
    AUD_CHECK(s.f.graph->held.count == 0);
  }
}

AUD_TEST(a_node_that_ends_its_notes_at_a_reset_ends_them_once) {
  for (const Reset kind : kEveryReset) {
    ResetFixture s;
    s.add(soloist(true));
    s.start();
    s.play({begins(70), noteOn(60)});
    s.reset(kind);
    // Its own one, and the one it passed on by the note off it gets.
    AUD_CHECK(s.play() == Words({off(70), off(60)}));
    AUD_CHECK(s.playBlocks(8).empty());
    AUD_CHECK(s.f.graph->held.count == 0);
  }
}

AUD_TEST(what_a_node_begins_after_its_reset_goes_on) {
  for (const Reset kind : kEveryReset) {
    for (const bool isTidy : {false, true}) {
      ResetFixture s;
      s.add(soloist(isTidy));
      s.start();
      s.play({begins(70), begins(71)});
      s.reset(kind);
      // A new note and one it forgot and strikes again, in the block of the
      // reset.
      Words begun = {on(72), on(70)};
      if (isTidy) begun = {off(70), off(71), on(72), on(70)};
      AUD_CHECK(s.play({begins(72), begins(70)}) == begun);
      AUD_CHECK(s.playBlocks(8) == (isTidy ? Words() : Words({off(71)})));
      AUD_CHECK(s.play({ends(72), ends(70)}) == Words({off(72), off(70)}));
      AUD_CHECK(s.f.graph->held.count == 0);
    }
  }
}

AUD_TEST(every_reset_ends_what_came_before_it) {
  ResetFixture s;
  s.add(soloist(false));
  s.start();
  // A reset with every block, and a note with every one of them.
  for (uint32_t i = 0; i < 6; ++i) {
    s.reset(Reset::transportSeek);
    Words expected = {on(60 + i)};
    if (i > 1) expected.insert(expected.begin(), off(60 + i - 2));
    AUD_CHECK(s.play({begins(60 + i)}) == expected);
  }
  AUD_CHECK(s.playBlocks(8) == Words({off(64)}));
}

AUD_TEST(a_reset_of_the_transport_ends_nothing_else) {
  for (const Reset kind : kTransportResets) {
    ResetFixture s;
    s.connect(kGraph, kGraph);
    s.add(soloist(false));
    s.add(steadySoloist());
    s.start();
    s.play({begins(70), noteOn(60)});
    s.reset(kind);
    // The node that was reset ends the note it got.
    AUD_CHECK(s.play() == Words({off(60)}));
    AUD_CHECK(s.playBlocks(8) == Words({off(70)}));
    // The direct connection and the node that was not reset play on.
    AUD_CHECK(s.f.graph->held.count == 3);
  }
}

AUD_TEST(a_node_with_fixed_blocks_has_one_of_its_own_to_end_its_notes) {
  for (const Reset kind : kEveryReset) {
    for (const bool isTidy : {false, true}) {
      // The node gets every fourth block of the graph one of its own.
      ResetFixture s(
          [](AudGraphConfig& config) { config.max_frames = 4 * 256; });
      s.add(fixedSoloist(isTidy));
      s.start();
      AUD_CHECK(s.playBlocks(3).empty());
      AUD_CHECK(s.play({begins(70)}).empty());
      AUD_CHECK(s.playBlocks(3) == Words({on(70)}));
      s.reset(kind);
      AUD_CHECK(s.playBlocks(3).empty());
      AUD_CHECK(s.play() == (isTidy ? Words({off(70)}) : Words()));
      AUD_CHECK(s.play() == (isTidy ? Words() : Words({off(70)})));
      AUD_CHECK(s.playBlocks(12).empty());
      AUD_CHECK(s.f.graph->held.count == 0);
    }
  }
}

AUD_TEST(a_reset_that_waits_for_a_parked_node_ends_what_it_forgets) {
  for (const Reset kind : kTransportResets) {
    for (const bool isTidy : {false, true}) {
      ResetFixture s;
      const int32_t node = s.add(soloist(isTidy));
      s.start();
      s.play({begins(70)});
      s.whileParked(node, [&] {
        s.reset(kind);
        AUD_CHECK(s.playBlocks(3).empty());
      });
      AUD_CHECK(s.play() == (isTidy ? Words({off(70)}) : Words()));
      AUD_CHECK(s.play() == (isTidy ? Words() : Words({off(70)})));
      AUD_CHECK(s.playBlocks(8).empty());
      AUD_CHECK(s.f.graph->held.count == 0);
    }
  }
}

AUD_TEST(a_reset_lifts_the_pedals_that_hold_notes) {
  for (const Reset kind : kEveryReset) {
    ResetFixture s;
    s.add(soloist(false));
    s.start();
    s.play({pedal(64, 127), pedal(66, 127), pedal(64, 127, 2), pedal(67, 127),
            begins(70)});
    s.reset(kind);
    // One that the player lifts in the block of the reset and one that goes
    // down there again.
    AUD_CHECK(s.play({pedal(66, 0), pedal(64, 90, 2)}) ==
              Words({ccWord(66, 0), ccWord(64, 90, 2)}));
    AUD_CHECK(sorted(s.play()) == sorted({off(70), ccWord(64, 0)}));
    AUD_CHECK(s.playBlocks(8).empty());
    AUD_CHECK(s.play({pedal(64, 0, 2)}) == Words({ccWord(64, 0, 2)}));
    AUD_CHECK(s.f.graph->held.count == 0);
  }
}

AUD_TEST(a_node_that_passes_its_events_on_ends_them_once_at_a_reset) {
  static const AudNodeDescriptor kPasses = [] {
    AudNodeDescriptor d = emitterWith("aud.test.passes", &kEmitterVTable);
    d.capabilities |= kResets | AUD_NODE_CAP_PASSES_EVENTS;
    return d;
  }();
  for (const Reset kind : kEveryReset) {
    ResetFixture s;
    s.add(&kPasses);
    s.start();
    s.play({noteOn(60), pedal(64, 127)});
    s.reset(kind);
    // The engine ends the note for it at once, the pedal as for any other node.
    AUD_CHECK(s.play() == Words({off(60)}));
    AUD_CHECK(s.play() == Words({ccWord(64, 0)}));
    AUD_CHECK(s.playBlocks(8).empty());
    AUD_CHECK(s.f.graph->held.count == 0);
  }
}

AUD_TEST(a_stop_of_the_graph_ends_the_note_of_a_node_without_a_reset) {
  static const AudNodeVTable kVTable = [] {
    AudNodeVTable v = *beginner()->vtable;
    v.reset = nullptr;
    return v;
  }();
  static const AudNodeDescriptor kNoReset =
      emitterWith("aud.test.no_reset", &kVTable);
  for (const Reset kind : kGraphResets) {
    ResetFixture s;
    const int32_t node = s.f.node(s.registered(&kNoReset));
    s.connect(node, kGraph);
    AUD_CHECK(aud_graph_start(s.f.graph) == AUD_OK);
    AUD_CHECK(s.play() == Words({on(70)}));
    s.reset(kind);
    AUD_CHECK(s.playBlocks(8) == Words({off(70)}));
  }
}

AUD_TEST(what_a_node_forgot_waits_for_room_outside) {
  for (const Reset kind : kEveryReset) {
    ResetFixture s;
    s.add(soloist(false));
    s.start();
    s.play({begins(70), begins(71), begins(72)});
    s.reset(kind);
    AUD_CHECK(s.play({}, 1).empty());
    Words ended;
    for (int i = 0; i < 3; ++i) {
      const Words words = s.play({}, 1);
      AUD_CHECK(words.size() == 1);
      ended.insert(ended.end(), words.begin(), words.end());
    }
    AUD_CHECK(sorted(ended) == Words({off(70), off(71), off(72)}));
    AUD_CHECK(s.playBlocks(8).empty());
    AUD_CHECK(s.f.stats().events_dropped == 0);
  }
}

AUD_TEST(a_node_that_goes_after_its_reset_ends_its_notes_once) {
  for (const Reset kind : kEveryReset) {
    for (const int blocks : {0, 1, 2}) {
      ResetFixture s;
      const int32_t node = s.add(soloist(false));
      s.start();
      s.play({begins(70)});
      s.reset(kind);
      Words ended = s.playBlocks(blocks);
      s.remove(node);
      const Words rest = s.playBlocks(8);
      ended.insert(ended.end(), rest.begin(), rest.end());
      AUD_CHECK(ended == Words({off(70)}));
      AUD_CHECK(s.f.graph->held.count == 0);
    }
  }
}

AUD_TEST(a_stop_of_the_graph_ends_what_left_over_a_direct_connection) {
  for (const Reset kind : kGraphResets) {
    ResetFixture s;
    s.connect(kGraph, kGraph);
    s.start();
    s.play({noteOn(60), noteOn(61), noteOff(61), pedal(64, 127)});
    s.reset(kind);
    // At the start of the first block, in front of what plays there.
    Words words = s.play({noteOn(60)});
    AUD_CHECK(words.size() == 3 && words.back() == on(60));
    words.pop_back();
    AUD_CHECK(sorted(words) == sorted({off(60), ccWord(64, 0)}));
    AUD_CHECK(s.playBlocks(8).empty());
    AUD_CHECK(s.f.graph->held.count == 1);
  }
}

namespace {

// A thread plays one note after the other, the control side takes the way out
// away and makes it again meanwhile: what begins outside ends there, once.
void playWhileTheWayOut(OutputsFixture& s, int times,
                        const std::function<void()>& goes,
                        const std::function<void()>& comes) {
  aud_graph_start(s.f.graph);
  std::atomic<bool> stop{false};
  std::atomic<uint32_t> blocks{0};
  int32_t sounding[128] = {};
  uint32_t begun = 0;
  bool isBalanced = true;
  const auto take = [&](const AudEvent* events, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t word = events[i].words[0];
      const bool begins = aud_ump_is_note_on(word, events[i].words[1]) != 0;
      int32_t& held = sounding[aud_ump_note(word)];
      begun += begins ? 1 : 0;
      held = begins ? held + 1 : held - 1;
      // A note that is still held when the connection comes back ends with its
      // own note off too, which ends nothing then.
      if (held < 0) held = 0;
      isBalanced = isBalanced && held <= 1;
    }
  };
  std::thread player([&] {
    AudEvent out[8];
    AudHostRenderRequest request{};
    for (uint32_t i = 0; !stop.load(); ++i) {
      const uint32_t note = (i / 2) % 128;
      const AudEvent played = i % 2 == 0 ? noteOn(note) : noteOff(note);
      s.f.renderHost(16, out, 8, &request, &played, 1);
      take(out, request.num_output_events);
      blocks.fetch_add(1);
      std::this_thread::yield();
    }
  });
  for (int i = 0; i < times; ++i) {
    goes();
    // Some changes meet a block in between, some do not.
    const uint32_t from = blocks.load();
    while (i % 3 == 0 && blocks.load() == from) std::this_thread::yield();
    comes();
    while (i % 2 == 0 && blocks.load() < from + 3) std::this_thread::yield();
  }
  goes();
  stop.store(true);
  player.join();
  AudEvent out[8];
  AudHostRenderRequest request{};
  s.f.renderHost(16, out, 8, &request);
  take(out, request.num_output_events);
  AUD_CHECK(begun > 0 && isBalanced);
  AUD_CHECK(std::count(sounding, sounding + 128, 0) == 128);
  AUD_CHECK(s.f.graph->held.count == 0);
}

}  // namespace

AUD_TEST(every_note_that_left_ends_while_connections_come_and_go) {
  OutputsFixture s;
  const int32_t node = s.emitter();
  playWhileTheWayOut(
      s, 300, [&] { s.disconnect(node, kGraph); },
      [&] { s.connect(node, kGraph); });
}

AUD_TEST(every_note_that_left_ends_while_nodes_come_and_go) {
  OutputsFixture s;
  int32_t node = s.emitter();
  playWhileTheWayOut(
      s, 100, [&] { s.remove(node); }, [&] { node = s.emitter(); });
}
