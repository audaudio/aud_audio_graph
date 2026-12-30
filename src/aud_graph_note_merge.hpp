// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The node aud.graph.note_merge: it takes the events of several sources, each
// on an event input of its own, and hands them on to one target, so that a
// tone several of them play sounds once (see aud_graph_note_merge_rules.hpp).
//
// The engine hands the events over in the order in which they sound; what was
// sent ahead counts in the block of its time, and what was taken back never
// counts. The node drops events, so it is not one that passes its events on in
// the terms of the ABI (AUD_NODE_CAP_PASSES_EVENTS): the engine closes the
// notes it gave the node, input by input, and the node hands on the note offs
// that end a tone.

#ifndef AUD_GRAPH_NOTE_MERGE_HPP
#define AUD_GRAPH_NOTE_MERGE_HPP

#include <cmath>
#include <cstdint>

#include "aud_audio_graph.h"
#include "aud_graph_note_merge_rules.hpp"
#include "aud_node_base.hpp"

namespace aud {

// The mask that strikes a tone again on every channel.
constexpr float kRetriggerEveryChannel = 65535.0f;

class NoteMerge : public AudNodeBase {
 public:
  NoteMerge(const AudNodeDescriptor*, const AudHostApi* host)
      : AudNodeBase(AUD_NOTE_MERGE_NUM_PARAMS), host_(host) {
    setParam(AUD_NOTE_MERGE_PARAM_RETRIGGER, kRetriggerEveryChannel);
  }

  // reset() keeps the holds: the engine sends the note offs that end them
  // behind it.

 protected:
  void renderRange(const AudProcessContext&, uint32_t, uint32_t) override {}

  void handleEvent(const AudEvent& event) override {
    if (event.type == AUD_EVENT_MESSAGE) return;
    if (event.type != AUD_EVENT_UMP) {
      emit(event);
      return;
    }
    rules_.take(event.port, event.words, retrigger(),
                [this, &event](const uint32_t* words, uint32_t count) {
                  AudEvent left = event;
                  for (uint32_t i = 0; i < count; ++i) left.words[i] = words[i];
                  emit(left);
                });
  }

 private:
  // The mask takes effect at once, also with a ramp.
  uint32_t retrigger() const {
    return static_cast<uint32_t>(
        std::lround(ramp(AUD_NOTE_MERGE_PARAM_RETRIGGER).target()));
  }

  // An event names the input it came in on; it leaves at the one output.
  void emit(AudEvent event) {
    event.port = 0;
    host_->emit_event(host_->host, this, &event);
  }

  const AudHostApi* host_;
  NoteMergeRules rules_;
};

}  // namespace aud

#endif  // AUD_GRAPH_NOTE_MERGE_HPP
