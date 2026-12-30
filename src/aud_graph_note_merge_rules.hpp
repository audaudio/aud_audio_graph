// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The rules by which several sources play one target, without the graph: of a
// tone the first note on leaves and the last note off. A tone is a group, a
// channel and a key; it sounds while at least one input holds it.
//
// A hold is a flag of an input and no count: the engine keeps a running note
// of an input once and closes it with one note off, and a count would outlive
// that. A note off of an input that does not hold the tone is dropped while
// another one does; when none does it passes, so that nothing stays stuck
// behind the rules. A message that ends the notes of a channel ends them for
// every input and passes behind their note offs. Everything else passes
// unchanged.
//
// Nothing allocates. The caller hands the packets over in the order in which
// they sound.

#ifndef AUD_GRAPH_NOTE_MERGE_RULES_HPP
#define AUD_GRAPH_NOTE_MERGE_RULES_HPP

#include <algorithm>
#include <cstdint>

#include "aud_ump.h"

namespace aud {

class NoteMergeRules {
 public:
  // The holds of all inputs together, as many as the engine keeps running
  // notes for a node.
  static constexpr uint32_t kMaxHolds = 256;

  // Takes the packet `words` that came in at `input` and calls
  // `emit(words, count)` for every packet that leaves. A note on of a tone
  // that sounds strikes it again on the channels of the mask `retrigger`, bit
  // n for UMP channel n, and is dropped on the others. False for a note on
  // that finds no free hold: it is dropped, because nothing could end it.
  template <class Emit>
  bool take(uint32_t input, const uint32_t* words, uint32_t retrigger,
            Emit&& emit) {
    const uint32_t word0 = words[0];
    const uint32_t count = aud_ump_word_count(word0);
    const uint32_t word1 = count > 1 ? words[1] : 0;
    if (aud_ump_is_note_on(word0, word1)) {
      const uint32_t tone = toneOf(word0);
      const bool sounds = isHeld(tone);
      if (!hold({tone, input})) return false;
      if (sounds) {
        if ((retrigger >> aud_ump_channel(word0) & 1) == 0) return true;
        emitNoteOff(word0, tone, emit);
      }
    } else if (aud_ump_is_note_off(word0, word1)) {
      const uint32_t tone = toneOf(word0);
      release({tone, input});
      if (isHeld(tone)) return true;
    } else if (endsNotes(word0)) {
      endChannel(word0, emit);
    }
    emit(words, count);
    return true;
  }

  // Forgets every hold; nothing leaves.
  void clear() { numHolds_ = 0; }

  // The holds of all inputs.
  uint32_t numHolds() const { return numHolds_; }

 private:
  struct Hold {
    uint32_t tone;  // group << 16 | channel << 8 | key
    uint32_t input;

    bool operator==(const Hold& other) const {
      return tone == other.tone && input == other.input;
    }
  };

  // The channel mode messages that end the notes of their channel: all sound
  // off, all notes off and the modes from omni off to poly.
  static constexpr uint32_t kAllSoundOff = 120;
  static constexpr uint32_t kAllNotesOff = 123;
  static constexpr uint32_t kKeys = 128;
  // The velocities of a note off nobody played.
  static constexpr uint32_t kOffVelocity7 = 64;
  static constexpr uint32_t kOffVelocity16 = 0x8000;

  static uint32_t toneOf(uint32_t word0) {
    return aud_ump_group(word0) << 16 | aud_ump_channel(word0) << 8 |
           aud_ump_note(word0);
  }

  static bool endsNotes(uint32_t word0) {
    if (!aud_ump_is_channel_voice(word0) ||
        aud_ump_status(word0) != AUD_UMP_STATUS_CONTROL_CHANGE) {
      return false;
    }
    const uint32_t controller = aud_ump_note(word0);
    return controller == kAllSoundOff || controller >= kAllNotesOff;
  }

  // The note off of `tone`, of the kind of MIDI of the packet `like`.
  template <class Emit>
  static void emitNoteOff(uint32_t like, uint32_t tone, Emit&& emit) {
    const uint32_t group = tone >> 16;
    const uint32_t channel = tone >> 8 & 0xF;
    const uint32_t key = tone & 0x7F;
    uint32_t off[2] = {0, 0};
    if (aud_ump_message_type(like) == AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE) {
      aud_ump_midi2_note(group, channel, 0, key, kOffVelocity16, 0, 0, off);
      emit(off, 2);
    } else {
      off[0] = aud_ump_midi1_word(group, 0x80 | channel, key, kOffVelocity7);
      emit(off, 1);
    }
  }

  Hold* end() { return holds_ + numHolds_; }

  bool isHeld(uint32_t tone) {
    return std::any_of(holds_, end(),
                       [tone](const Hold& h) { return h.tone == tone; });
  }

  // False when no hold is free.
  bool hold(const Hold& hold) {
    if (std::find(holds_, end(), hold) != end()) return true;
    if (numHolds_ == kMaxHolds) return false;
    holds_[numHolds_++] = hold;
    return true;
  }

  // Ends a hold. While another input holds the tone, it keeps its place in the
  // order in which the tones began.
  void release(const Hold& hold) {
    Hold* place = std::find(holds_, end(), hold);
    if (place == end()) return;
    Hold* next = std::find_if(place + 1, end(), [&hold](const Hold& other) {
      return other.tone == hold.tone;
    });
    if (next != end()) {
      *place = *next;
      place = next;
    }
    std::copy(place + 1, end(), place);
    numHolds_ -= 1;
  }

  // Ends every tone of the group and the channel of the packet `like`, each
  // with one note off, in the order in which the tones began.
  template <class Emit>
  void endChannel(uint32_t like, Emit&& emit) {
    const uint32_t channel = toneOf(like) >> 8;
    bool ended[kKeys] = {};
    uint32_t kept = 0;
    for (uint32_t i = 0; i < numHolds_; ++i) {
      const Hold hold = holds_[i];
      if (hold.tone >> 8 != channel) {
        holds_[kept++] = hold;
        continue;
      }
      bool& isEnded = ended[hold.tone & 0x7F];
      if (!isEnded) emitNoteOff(like, hold.tone, emit);
      isEnded = true;
    }
    numHolds_ = kept;
  }

  Hold holds_[kMaxHolds] = {};
  uint32_t numHolds_ = 0;
};

}  // namespace aud

#endif  // AUD_GRAPH_NOTE_MERGE_RULES_HPP
