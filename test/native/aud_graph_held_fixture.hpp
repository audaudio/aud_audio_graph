// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// What the tests of held notes share: the words of the events they expect, a
// node that plays notes of its own and forgets or ends them at a reset, and
// what resets a node. Header only, like the fixture.

#ifndef AUD_GRAPH_HELD_FIXTURE_HPP
#define AUD_GRAPH_HELD_FIXTURE_HPP

#include <algorithm>
#include <cstddef>
#include <functional>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_test.hpp"

namespace aud_test_fixture {

// ............................................................................
// Events

inline constexpr int32_t kGraph = AUD_GRAPH_NODE;

using Words = std::vector<uint32_t>;
using Events = std::vector<AudEvent>;

inline uint32_t on(uint32_t note, uint32_t channel = 0) {
  return noteOn(note, 100, 0, channel).words[0];
}

inline uint32_t off(uint32_t note, uint32_t channel = 0) {
  return noteOff(note, 0, channel).words[0];
}

inline Words sorted(Words words) {
  std::sort(words.begin(), words.end());
  return words;
}

inline AudEvent pedal(uint32_t controller, uint32_t value,
                      uint32_t channel = 0) {
  const uint32_t word = ccWord(controller, value, channel);
  return aud_event_ump(&word, 1, 0, 0);
}

// A MIDI 2.0 message of channel 3 in group 1, its value in the second word.
inline AudEvent midi2(uint32_t status, uint32_t index, uint32_t value) {
  const uint32_t words[2] = {aud_ump_midi2_word0(1, status, 3, index, 0),
                             value};
  return aud_event_ump(words, 2, 0, 0);
}

// ............................................................................
// Node types

// An emitter with a process call of its own and two event outputs.
inline AudNodeDescriptor emitterWith(const char* typeId,
                                     const AudNodeVTable* vtable) {
  static const AudEventPortDescriptor outputs[] = {kEventOut[0], kEventOut[0]};
  AudNodeDescriptor descriptor = kEmitterDescriptor;
  descriptor.type_id = typeId;
  descriptor.vtable = vtable;
  descriptor.num_event_outputs = 2;
  descriptor.event_outputs = outputs;
  return descriptor;
}

inline AudNodeVTable processedBy(void (*process)(void*,
                                                const AudProcessContext*)) {
  AudNodeVTable vtable = kEmitterVTable;
  vtable.process = process;
  return vtable;
}

inline void emit(void* instance, AudEvent event, uint32_t port) {
  const AudHostApi* host = static_cast<Emitter*>(instance)->host;
  event.port = port;
  host->emit_event(host->host, instance, &event);
}

// Controllers that have a soloist begin and end a note of its own, which is
// their value.
inline constexpr uint32_t kBegin = 20;
inline constexpr uint32_t kEnd = 21;

inline AudEvent begins(uint32_t note) { return pedal(kBegin, note); }
inline AudEvent ends(uint32_t note) { return pedal(kEnd, note); }

// What runs on the control thread while the state of a soloist is saved.
inline std::function<void()> g_whileSaved;

// Passes on what it receives and plays notes of its own. A reset has it forget
// them, unless it is a tidy one: that ends them in its next process call.
struct Soloist : Emitter {
  bool isTidy = false;
  bool wasReset = false;
  bool plays[128] = {};
};

template <bool isTidy>
inline void* soloistCreate(const AudNodeDescriptor*, const AudHostApi* host) {
  auto* soloist = new Soloist();
  soloist->host = host;
  soloist->isTidy = isTidy;
  return soloist;
}

inline void soloistReset(void* instance, uint32_t) {
  auto* soloist = static_cast<Soloist*>(instance);
  soloist->wasReset = true;
  if (!soloist->isTidy) std::fill_n(soloist->plays, 128, false);
}

inline void soloistProcess(void* instance, const AudProcessContext* context) {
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

inline constexpr uint32_t kResets =
    AUD_NODE_CAP_RESET_ON_STOP | AUD_NODE_CAP_RESET_ON_SEEK;

// A soloist the transport resets.
inline AudNodeDescriptor soloistWith(const char* typeId, bool isTidy) {
  AudNodeDescriptor d = emitterWith(
      typeId, isTidy ? soloistVTable<true>() : soloistVTable<false>());
  d.capabilities |= kResets | AUD_NODE_CAP_STATE;
  return d;
}

inline const AudNodeDescriptor* soloist(bool isTidy) {
  static const AudNodeDescriptor forgetful =
      soloistWith("aud.test.forgetful", false);
  static const AudNodeDescriptor tidy = soloistWith("aud.test.tidy", true);
  return isTidy ? &tidy : &forgetful;
}

// A soloist that needs blocks of the largest size.
inline const AudNodeDescriptor* fixedSoloist(bool isTidy) {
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
inline const AudNodeDescriptor* steadySoloist() {
  static const AudNodeDescriptor descriptor = [] {
    AudNodeDescriptor d = soloistWith("aud.test.steady", false);
    d.capabilities &= ~kResets;
    return d;
  }();
  return &descriptor;
}

// ............................................................................
// Resets

// What resets a node.
enum class Reset { transportStop, transportSeek, graphStop, graphPrepare };

inline constexpr Reset kTransportResets[] = {Reset::transportStop,
                                             Reset::transportSeek};
inline constexpr Reset kGraphResets[] = {Reset::graphStop,
                                         Reset::graphPrepare};
inline constexpr Reset kEveryReset[] = {
    Reset::transportStop, Reset::transportSeek, Reset::graphStop,
    Reset::graphPrepare};

// The next block brings the reset.
inline void resetBy(Fixture& f, Reset kind) {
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

// Runs the body while a state call keeps a soloist from its blocks.
inline void whileSaved(Fixture& f, int32_t node,
                       const std::function<void()>& body) {
  g_whileSaved = body;
  uint8_t state = 0;
  size_t size = 0;
  AUD_CHECK(aud_graph_node_save_state(f.graph, node, &state, sizeof(state),
                                      &size) == AUD_OK);
  g_whileSaved = nullptr;
}

}  // namespace aud_test_fixture

#endif  // AUD_GRAPH_HELD_FIXTURE_HPP
