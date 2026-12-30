// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The node aud.graph.note_merge: several sources, each on an event input of its
// own, play one target, and every tone sounds once
// (aud_graph_note_merge_rules.hpp). Every other event passes unchanged.
//
// It hands on fewer notes than it gets, so it is not one that passes its events
// on in the terms of the ABI (AUD_NODE_CAP_PASSES_EVENTS): the engine closes the
// notes it gave the node, input by input, and the node hands on the note offs
// that end a tone.

#ifndef AUD_GRAPH_NOTE_MERGE_HPP
#define AUD_GRAPH_NOTE_MERGE_HPP

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "aud_graph_internal.hpp"
#include "aud_graph_note_merge_rules.hpp"
#include "aud_node_base.hpp"
#include "aud_ump.h"

namespace aud {

constexpr float kRetriggerEveryChannel = 65535.0f;

class NoteMerge : public AudNodeBase {
 public:
  // The engine gives a node no more running notes than its tracker holds, so
  // every one of them finds a hold.
  static_assert(NoteMergeRules::kCapacity == NoteTracker::kCapacity,
                "a hold for every running note");

  NoteMerge(const AudNodeDescriptor*, const AudHostApi* host)
      : AudNodeBase(AUD_NOTE_MERGE_NUM_PARAMS), host_(host) {
    setParam(AUD_NOTE_MERGE_PARAM_RETRIGGER, kRetriggerEveryChannel);
  }

  // reset() keeps the holds: the engine sends the note offs that end them.

 protected:
  void renderRange(const AudProcessContext&, uint32_t, uint32_t) override {}

  void handleEvent(const AudEvent& event) override {
    // The node takes no messages (no AUD_NODE_CAP_MESSAGES) and drops any.
    if (event.type == AUD_EVENT_MESSAGE) return;
    // An event names the input it came in on, and this node has one output.
    AudEvent routed = event;
    routed.port = 0;
    if (event.type != AUD_EVENT_UMP) {
      host_->emit_event(host_->host, this, &routed);
      return;
    }
    // A whole number, which takes effect at once, also with a ramp.
    rules_.setRetrigger(static_cast<uint32_t>(
        std::lround(ramp(AUD_NOTE_MERGE_PARAM_RETRIGGER).target())));
    rules_.take(event.port, event.words, [&](const uint32_t* words) {
      std::copy_n(words, aud_ump_word_count(words[0]), routed.words);
      host_->emit_event(host_->host, this, &routed);
    });
  }

 private:
  const AudHostApi* host_;
  NoteMergeRules rules_;
};

}  // namespace aud

#endif  // AUD_GRAPH_NOTE_MERGE_HPP
