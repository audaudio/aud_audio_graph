// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The node aud.graph.note_map: it passes on the channel voice messages of the
// chosen channels, of notes only those within a range of keys, shifted, and
// can put them all on one channel. Every other event passes unchanged.
//
// What a note on became is kept until its note off, so that the note ends
// where it began whatever the parameters do meanwhile; so are the pedals. A
// message that ends all notes of a channel or resets its controllers ends
// those the channel began, wherever they left; all notes off goes no further
// when others play where it leaves. The
// node is therefore not one that passes its events on in the terms of the ABI
// (AUD_NODE_CAP_PASSES_EVENTS), which forbids to change them: the engine
// closes the notes it gave the node, and the node hands the note offs on.

#ifndef AUD_GRAPH_NOTE_MAP_HPP
#define AUD_GRAPH_NOTE_MAP_HPP

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "aud_graph_internal.hpp"
#include "aud_node_base.hpp"
#include "aud_ump.h"

namespace aud {

constexpr uint32_t kMidiChannels = 16;
constexpr float kAllMidiChannels = 65535.0f;
constexpr int32_t kHighestKey = 127;
// The pedals whose release must follow the press: sustain and sostenuto.
constexpr uint32_t kSustainController = 64;
constexpr uint32_t kSostenutoController = 66;
// The channel mode messages: all sound off, reset all controllers, all notes
// off and the modes from omni off to poly, which end all notes too.
constexpr uint32_t kAllSoundOff = 120;
constexpr uint32_t kResetControllers = 121;
constexpr uint32_t kAllNotesOff = 123;
constexpr uint32_t kLastMode = 127;
// Pitches in the attribute of a MIDI 2.0 note (7.9) and in the registered
// per-note controller 3 (7.25) are absolute: they shift with the key.
constexpr uint32_t kPitchAttribute = 3;
constexpr uint32_t kPitchController = 3;

class NoteMap : public AudNodeBase {
 public:
  NoteMap(const AudNodeDescriptor*, const AudHostApi* host)
      : AudNodeBase(AUD_NOTE_MAP_NUM_PARAMS), host_(host) {
    setParam(AUD_NOTE_MAP_PARAM_CHANNELS, kAllMidiChannels);
    setParam(AUD_NOTE_MAP_PARAM_LOW_KEY, 0.0f);
    setParam(AUD_NOTE_MAP_PARAM_HIGH_KEY, static_cast<float>(kHighestKey));
    setParam(AUD_NOTE_MAP_PARAM_SHIFT, 0.0f);
    setParam(AUD_NOTE_MAP_PARAM_CHANNEL_OUT, 0.0f);
  }

  // reset() keeps the notes: the engine sends the note offs that empty the
  // table behind it.

 protected:
  void renderRange(const AudProcessContext&, uint32_t, uint32_t) override {}

  void handleEvent(const AudEvent& event) override {
    if (event.type == AUD_EVENT_MESSAGE) return;
    if (event.type != AUD_EVENT_UMP ||
        !aud_ump_is_channel_voice(event.words[0])) {
      host_->emit_event(host_->host, this, &event);
      return;
    }
    if (aud_ump_is_note_on(event.words[0], event.words[1])) {
      noteOn(event);
    } else if (aud_ump_is_note_off(event.words[0], event.words[1])) {
      noteOff(event);
    } else if (isPerNote(event.words[0])) {
      perNote(event);
    } else if (isPedal(event.words[0])) {
      pedal(event);
    } else if (!endsSome(event) && chosen(event.words[0])) {
      emit(event, channelOut(event.words[0]));
      if (isController(event.words[0]) &&
          aud_ump_note(event.words[0]) == kResetControllers) {
        pressAgain(event);
      }
    }
  }

 private:
  // A note on that was handed on and not closed yet.
  struct Held {
    uint32_t key;     // group << 16 | channel << 8 | note, as it came
    uint8_t channel;  // as it left
    uint8_t note;
  };

  static uint32_t keyOf(uint32_t word0) {
    return aud_ump_group(word0) << 16 | aud_ump_channel(word0) << 8 |
           aud_ump_note(word0);
  }

  // Whether the message is about one note without starting or ending it.
  static bool isPerNote(uint32_t word0) {
    const uint32_t status = aud_ump_status(word0);
    if (status == AUD_UMP_STATUS_POLY_PRESSURE) return true;
    return aud_ump_message_type(word0) == AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE &&
           (aud_ump_is_per_note_controller(word0) ||
            status == AUD_UMP_STATUS_PER_NOTE_PITCH_BEND ||
            status == AUD_UMP_STATUS_PER_NOTE_MANAGEMENT);
  }

  static bool isController(uint32_t word0) {
    return aud_ump_status(word0) == AUD_UMP_STATUS_CONTROL_CHANGE;
  }

  static bool isPedal(uint32_t word0) {
    return isController(word0) &&
           (aud_ump_note(word0) == kSustainController ||
            aud_ump_note(word0) == kSostenutoController);
  }

  // The settings are whole numbers and take effect at once, also with a
  // ramp.
  int32_t setting(uint32_t index) const {
    return static_cast<int32_t>(std::lround(ramp(index).target()));
  }

  bool chosen(uint32_t word0) const {
    return (setting(AUD_NOTE_MAP_PARAM_CHANNELS) >> aud_ump_channel(word0) &
            1) != 0;
  }

  uint8_t channelOut(uint32_t word0) const {
    const int32_t out = setting(AUD_NOTE_MAP_PARAM_CHANNEL_OUT);
    return static_cast<uint8_t>(out > 0 ? out - 1 : aud_ump_channel(word0));
  }

  // Where a note goes with the settings of now; false when it does not pass.
  bool mapped(uint32_t word0, Held* out) const {
    if (!chosen(word0)) return false;
    const int32_t note = static_cast<int32_t>(aud_ump_note(word0));
    const int32_t shifted = note + setting(AUD_NOTE_MAP_PARAM_SHIFT);
    if (note < setting(AUD_NOTE_MAP_PARAM_LOW_KEY) ||
        note > setting(AUD_NOTE_MAP_PARAM_HIGH_KEY) || shifted < 0 ||
        shifted > kHighestKey) {
      return false;
    }
    out->key = keyOf(word0);
    out->channel = channelOut(word0);
    out->note = static_cast<uint8_t>(shifted);
    return true;
  }

  Held* heldOf(uint32_t word0) {
    const uint32_t key = keyOf(word0);
    for (uint32_t i = 0; i < numHeld_; ++i) {
      if (held_[i].key == key) return &held_[i];
    }
    return nullptr;
  }

  // Whether another key holds the note that `note` became, e.g. the same
  // key on two channels that leave on one.
  bool shared(const Held& note) const {
    return std::any_of(held_, held_ + numHeld_, [&](const Held& other) {
      return other.key != note.key && other.key >> 16 == note.key >> 16 &&
             other.channel == note.channel && other.note == note.note;
    });
  }

  void emit(const AudEvent& event, uint8_t channel) {
    AudEvent routed = event;
    routed.port = 0;
    routed.words[0] = (routed.words[0] & ~0x000F0000u) |
                      static_cast<uint32_t>(channel) << 16;
    host_->emit_event(host_->host, this, &routed);
  }

  void emitNote(const AudEvent& event, const Held& to) {
    AudEvent routed = event;
    const uint32_t word0 = event.words[0];
    const int32_t shift =
        static_cast<int32_t>(to.note) - static_cast<int32_t>(aud_ump_note(word0));
    routed.words[0] = (word0 & ~0x00007F00u) |
                      static_cast<uint32_t>(to.note) << 8;
    if (shift != 0 &&
        aud_ump_message_type(word0) == AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE) {
      const uint32_t status = aud_ump_status(word0);
      if ((status == AUD_UMP_STATUS_NOTE_ON ||
           status == AUD_UMP_STATUS_NOTE_OFF) &&
          (word0 & 0xFF) == kPitchAttribute) {
        routed.words[1] =
            (event.words[1] & 0xFFFF0000u) |
            static_cast<uint32_t>(shiftedPitch(event.words[1] & 0xFFFFu, shift,
                                               9));
      } else if (status == AUD_UMP_STATUS_REGISTERED_PER_NOTE_CONTROLLER &&
                 aud_ump_per_note_controller_index(word0) == kPitchController) {
        routed.words[1] =
            static_cast<uint32_t>(shiftedPitch(event.words[1], shift, 25));
      }
    }
    emit(routed, to.channel);
  }

  // A pitch with `fraction` bits below the semitone, within 0 to 128.
  static int64_t shiftedPitch(uint32_t pitch, int32_t shift, uint32_t fraction) {
    const int64_t moved =
        static_cast<int64_t>(pitch) +
        static_cast<int64_t>(shift) * (int64_t{1} << fraction);
    return std::min((int64_t{1} << (fraction + 7)) - 1,
                    std::max<int64_t>(0, moved));
  }

  // Ends what a mode message of the channel ends. True when it goes no further:
  // it would also end what other channels play where it leaves.
  bool endsSome(const AudEvent& event) {
    const uint32_t word0 = event.words[0];
    if (!isController(word0)) return false;
    const uint32_t mode = aud_ump_note(word0);
    const uint32_t from =
        aud_ump_group(word0) << 8 | aud_ump_channel(word0);
    if (mode == kResetControllers) {
      for (uint32_t pedal = 0; pedal < 2; ++pedal) release(event, pedal);
      return false;
    }
    if (mode != kAllSoundOff && (mode < kAllNotesOff || mode > kLastMode)) {
      return false;
    }
    for (uint32_t i = numHeld_; i > 0; --i) {
      if (held_[i - 1].key >> 8 == from) close(event, &held_[i - 1]);
    }
    if (mode != kAllSoundOff && mode != kAllNotesOff) return false;
    const uint8_t channel = channelOut(word0);
    return std::any_of(held_, held_ + numHeld_, [&](const Held& other) {
      return other.key >> 16 == from >> 8 && other.channel == channel;
    });
  }

  // Ends a held note with a note off of the kind of `event`, its own one or
  // what ends it otherwise.
  void close(const AudEvent& event, Held* note) {
    AudEvent off = event;
    if (!aud_ump_is_note_off(event.words[0], event.words[1])) {
      const uint32_t group = aud_ump_group(event.words[0]);
      const uint32_t key = note->key & 0x7F;
      if (aud_ump_message_type(event.words[0]) ==
          AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE) {
        aud_ump_midi2_note(group, 0, 0, key, 0x8000, 0, 0, off.words);
      } else {
        off.words[0] = aud_ump_midi1_word(group, 0x80, key, 64);
      }
    }
    const Held closed = *note;
    *note = held_[--numHeld_];
    if (!shared(closed)) emitNote(off, closed);
  }

  void noteOn(const AudEvent& event) {
    Held next;
    const bool passes = mapped(event.words[0], &next);
    if (Held* before = heldOf(event.words[0])) {
      if (passes && before->channel == next.channel &&
          before->note == next.note) {
        emitNote(event, next);
        return;
      }
      close(event, before);
    }
    // The engine gives a node no more notes at a time than its own tracker
    // holds, which is as large.
    if (!passes || numHeld_ == NoteTracker::kCapacity) return;
    held_[numHeld_++] = next;
    emitNote(event, next);
  }

  void noteOff(const AudEvent& event) {
    if (Held* note = heldOf(event.words[0])) close(event, note);
  }

  void perNote(const AudEvent& event) {
    Held to;
    if (const Held* note = heldOf(event.words[0])) {
      emitNote(event, *note);
    } else if (mapped(event.words[0], &to)) {
      emitNote(event, to);
    }
  }

  // Releases a pedal where the channel of `event` pressed it, unless another
  // channel holds it there too. False when it was up.
  bool release(const AudEvent& event, uint32_t pedal) {
    const uint32_t word0 = event.words[0];
    auto& channels = pedals_[pedal][aud_ump_group(word0)];
    const uint8_t pressed = channels[aud_ump_channel(word0)];
    if (pressed == 0) return false;
    channels[aud_ump_channel(word0)] = 0;
    if (std::find(channels, channels + kMidiChannels, pressed) !=
        channels + kMidiChannels) {
      return true;
    }
    AudEvent up = event;
    up.words[0] = (word0 & ~0x7F00u) |
                  (pedal == 0 ? kSustainController : kSostenutoController) << 8;
    if (isMidi2(word0)) {
      if (pressedBy(event)) up.words[1] = 0;
    } else if (pressedBy(event)) {
      up.words[0] &= ~0x7Fu;
    }
    emit(up, static_cast<uint8_t>(pressed - 1));
    return true;
  }

  // Presses the pedals again that other channels hold where a reset of the
  // channel of `event` lifted them.
  void pressAgain(const AudEvent& event) {
    const uint32_t word0 = event.words[0];
    const uint8_t channel = channelOut(word0);
    for (uint32_t pedal = 0; pedal < 2; ++pedal) {
      if (!isHeldOn(pedal, word0, channel)) continue;
      AudEvent down = event;
      down.words[0] =
          (word0 & ~0x7F7Fu) |
          (pedal == 0 ? kSustainController : kSostenutoController) << 8;
      if (isMidi2(word0)) {
        down.words[1] = 0xFFFFFFFFu;
      } else {
        down.words[0] |= 0x7Fu;
      }
      emit(down, channel);
    }
  }

  static bool isMidi2(uint32_t word0) {
    return aud_ump_message_type(word0) == AUD_UMP_TYPE_MIDI2_CHANNEL_VOICE;
  }

  // Whether the value of a controller counts as pressed.
  static bool pressedBy(const AudEvent& event) {
    return isMidi2(event.words[0]) ? event.words[1] >= 0x80000000u
                                   : aud_ump_midi1_data2(event.words[0]) >= 64;
  }

  void pedal(const AudEvent& event) {
    const uint32_t word0 = event.words[0];
    const uint32_t pedal = aud_ump_note(word0) == kSustainController ? 0 : 1;
    uint8_t& pressed =
        pedals_[pedal][aud_ump_group(word0)][aud_ump_channel(word0)];
    const bool down = pressedBy(event);
    const bool passes = chosen(word0);
    const uint8_t channel = channelOut(word0);
    // It is released where it was pressed.
    const bool same = pressed == channel + 1;
    if ((!down || !passes || !same) && release(event, pedal) && !down && same) {
      return;
    }
    if (!passes || (!down && isHeldOn(pedal, word0, channel))) return;
    if (down) pressed = static_cast<uint8_t>(channel + 1);
    emit(event, channel);
  }

  // Whether another channel holds the pedal down where this one would lift it.
  bool isHeldOn(uint32_t pedal, uint32_t word0, uint8_t channel) const {
    const auto& channels = pedals_[pedal][aud_ump_group(word0)];
    return std::find(channels, channels + kMidiChannels, channel + 1) !=
           channels + kMidiChannels;
  }

  const AudHostApi* host_;
  Held held_[NoteTracker::kCapacity] = {};
  uint32_t numHeld_ = 0;
  // By pedal, group and channel: the channel it left on plus 1, 0 when up.
  uint8_t pedals_[2][kMidiChannels][kMidiChannels] = {};
};

}  // namespace aud

#endif  // AUD_GRAPH_NOTE_MAP_HPP
