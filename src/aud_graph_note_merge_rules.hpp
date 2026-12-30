// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The rules that merge the notes of several sources in front of one target: a
// tone begins with the first note on and ends with the last note off, and a
// note on of a tone that sounds strikes it again or is dropped, as a switch per
// channel says. They know no graph: a caller hands them a message with the
// input it came in on and gets back, in order, the messages that leave.
//
// A tone is a group, a channel and a key, the same in MIDI 1.0 and MIDI 2.0. An
// input holds it from its note on to its note off, and it sounds while at least
// one input holds it. A hold is a flag and no count: one note off ends the hold
// of an input, however often it struck the tone. Nothing here allocates.

#ifndef AUD_GRAPH_NOTE_MERGE_RULES_HPP
#define AUD_GRAPH_NOTE_MERGE_RULES_HPP

#include <algorithm>
#include <cstdint>

#include "aud_ump.h"

namespace aud {

class NoteMergeRules {
 public:
  // The holds of all inputs together.
  static constexpr uint32_t kCapacity = 256;

  // Sets on which channels a note on of a tone that sounds strikes it again,
  // bit n for MIDI channel n + 1; on the others it is dropped. Holds from the
  // next note on; every channel strikes again by default.
  void setRetrigger(uint32_t channels) { retrigger_ = channels; }

  // How many holds there are.
  uint32_t numHolds() const { return count_; }

  // Takes a message, one packet of UMP, at an input from 0 to 255 and calls
  // `emit(const uint32_t* words)` for each message that leaves; what is no note
  // leaves as it came. False for a note on beyond the capacity: it is dropped,
  // for nothing could end it.
  template <class Emit>
  bool take(uint32_t input, const uint32_t* words, Emit&& emit) {
    const uint32_t word0 = words[0];
    const uint32_t word1 = aud_ump_word_count(word0) > 1 ? words[1] : 0;
    if (aud_ump_is_note_on(word0, word1)) return noteOn(input, words, emit);
    if (aud_ump_is_note_off(word0, word1)) {
      if (endsTone(input, toneOf(word0))) emit(words);
      return true;
    }
    if (endsNotes(word0)) {
      closeChannel(aud_ump_group(word0), aud_ump_channel(word0),
                   isMidi2(word0), emit);
    }
    emit(words);
    return true;
  }

  // Ends the holds of one input: a tone no other input holds gets a note off of
  // the kind of its note on.
  template <class Emit>
  void closeInput(uint32_t input, Emit&& emit) {
    uint32_t i = 0;
    while (i < count_) {
      const Hold hold = holds_[i];
      if (hold.input != input) {
        ++i;
      } else if (end(i)) {
        emitOff(hold.tone, hold.midi2, emit);
      }
    }
  }

  // Ends the holds of all inputs on one channel: every tone that sounds there
  // gets one note off, of MIDI 2.0 or 1.0, in the order the tones began.
  template <class Emit>
  void closeChannel(uint32_t group, uint32_t channel, bool midi2,
                    Emit&& emit) {
    const uint32_t from = group << 8 | channel;
    for (uint32_t i = 0; i < count_; ++i) {
      const uint32_t tone = holds_[i].tone;
      if (tone >> 8 == from && first(tone) == i) emitOff(tone, midi2, emit);
    }
    const Hold* kept =
        std::remove_if(holds_, holds_ + count_, [from](const Hold& hold) {
          return hold.tone >> 8 == from;
        });
    count_ = static_cast<uint32_t>(kept - holds_);
  }

  // Forgets every hold; nothing leaves.
  void clear() { count_ = 0; }

 private:
  // An input that holds a tone.
  struct Hold {
    uint32_t tone = 0;  // group << 16 | channel << 8 | key
    uint8_t input = 0;
    bool midi2 = false;  // the kind of the last note on
  };

  // The channel mode messages that end notes: all sound off, all notes off and
  // the modes from omni off to poly, which imply it.
  static constexpr uint32_t kAllSoundOff = 120;
  static constexpr uint32_t kAllNotesOff = 123;
  static constexpr uint32_t kLastMode = 127;

  static uint32_t toneOf(uint32_t word0) {
    return aud_ump_group(word0) << 16 | aud_ump_channel(word0) << 8 |
           aud_ump_note(word0);
  }

  static bool isMidi2(uint32_t word0) {
    return aud_ump_message_type(word0) == AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE;
  }

  static bool endsNotes(uint32_t word0) {
    if (!aud_ump_is_channel_voice(word0) ||
        aud_ump_status(word0) != AUD_UMP_STATUS_CONTROL_CHANGE) {
      return false;
    }
    // The number of the controller has the place of a key.
    const uint32_t controller = aud_ump_note(word0);
    return controller == kAllSoundOff ||
           (controller >= kAllNotesOff && controller <= kLastMode);
  }

  // The first hold of a tone from `from` on, or the number of holds.
  uint32_t first(uint32_t tone, uint32_t from = 0) const {
    while (from < count_ && holds_[from].tone != tone) ++from;
    return from;
  }

  // The hold an input has of a tone, or the number of holds.
  uint32_t holdOf(uint32_t input, uint32_t tone) const {
    uint32_t i = first(tone);
    while (i < count_ && holds_[i].input != input) i = first(tone, i + 1);
    return i;
  }

  // Ends a hold; true when no other input holds its tone. While one does, the
  // tone keeps its place in the order the tones began.
  bool end(uint32_t index) {
    const uint32_t tone = holds_[index].tone;
    uint32_t other = first(tone);
    if (other == index) other = first(tone, index + 1);
    const bool last = other == count_;
    if (!last && other > index) {
      holds_[index] = holds_[other];
      index = other;
    }
    std::copy(holds_ + index + 1, holds_ + count_, holds_ + index);
    count_ -= 1;
    return last;
  }

  // What a note off does; true when it leaves: with the last hold of its tone,
  // and when nobody holds it, so that nothing stays stuck behind the rules.
  // The note off of an input that does not hold a tone another one holds ends
  // nothing.
  bool endsTone(uint32_t input, uint32_t tone) {
    const uint32_t index = holdOf(input, tone);
    return index == count_ ? first(tone) == count_ : end(index);
  }

  template <class Emit>
  bool noteOn(uint32_t input, const uint32_t* words, Emit&& emit) {
    const uint32_t tone = toneOf(words[0]);
    const bool midi2 = isMidi2(words[0]);
    const bool sounds = first(tone) < count_;
    const uint32_t index = holdOf(input, tone);
    if (index == kCapacity) return false;
    if (index == count_) count_ += 1;
    holds_[index].tone = tone;
    holds_[index].input = static_cast<uint8_t>(input);
    holds_[index].midi2 = midi2;
    if (sounds) {
      if ((retrigger_ >> aud_ump_channel(words[0]) & 1) == 0) return true;
      emitOff(tone, midi2, emit);
    }
    emit(words);
    return true;
  }

  // Hands on a note off the rules make.
  template <class Emit>
  static void emitOff(uint32_t tone, bool midi2, Emit&& emit) {
    const uint32_t group = tone >> 16;
    const uint32_t channel = tone >> 8 & 0xF;
    const uint32_t key = tone & 0x7F;
    uint32_t words[4] = {0, 0, 0, 0};
    if (midi2) {
      aud_ump_midi2_note(group, channel, 0, key, 0x8000, 0, 0, words);
    } else {
      words[0] = aud_ump_midi1_word(group, 0x80 | channel, key, 64);
    }
    emit(static_cast<const uint32_t*>(words));
  }

  Hold holds_[kCapacity];
  uint32_t count_ = 0;
  uint32_t retrigger_ = 0xFFFF;
};

}  // namespace aud

#endif  // AUD_GRAPH_NOTE_MERGE_RULES_HPP
