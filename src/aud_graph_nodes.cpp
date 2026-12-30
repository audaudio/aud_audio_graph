// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The reference nodes of the graph (plan of ticket 17, S2): a test
// oscillator that plays notes, a mixer with a gain per input, a
// state-variable filter, a tap that shows its signal to the control thread
// (aud_graph_tap.hpp), a pan, since ticket 37 a channel split that hands
// each MIDI channel to an event output of its own, a note map that filters
// and shifts notes (aud_graph_note_map.hpp), and a note merge that plays the
// notes of several sources as one (aud_graph_note_merge.hpp). They are ordinary
// ABI nodes on AudNodeBase of aud_audio_core, registered through the host api
// like the nodes of any DSP package, so they exercise the contract the
// packages build on.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "aud_graph_internal.hpp"
#include "aud_graph_note_map.hpp"
#include "aud_graph_note_merge.hpp"
#include "aud_graph_tap.hpp"
#include "aud_node_base.hpp"
#include "aud_ump.h"

namespace aud {
namespace {

constexpr double kTwoPi = 6.283185307179586;
constexpr uint32_t kMaxChannelsOfNode = 16;
// The damping of the filter is k = 2 - kResonanceRange * resonance: at
// full resonance k stays at 0.05, just short of self-oscillation.
constexpr float kResonanceRange = 1.95f;

// Clamps a channel count to what the reference nodes render.
uint32_t channelsOf(const AudAudioBus& bus) {
  return std::min(bus.num_channels, kMaxChannelsOfNode);
}

// ............................................................................
// aud.graph.oscillator

class Oscillator : public AudNodeBase {
 public:
  Oscillator(const AudNodeDescriptor*, const AudHostApi*) : AudNodeBase(3) {
    setParam(AUD_OSCILLATOR_PARAM_FREQUENCY, 440.0f);
    setParam(AUD_OSCILLATOR_PARAM_AMPLITUDE, 0.5f);
    setParam(AUD_OSCILLATOR_PARAM_WAVEFORM, 0.0f);
  }

  void reset(uint32_t reason) override {
    (void)reason;
    phase_ = 0;
    gate_.set(gated_ ? 0.0f : 1.0f);
    note_ = -1;
  }

 protected:
  void renderRange(const AudProcessContext& context, uint32_t offset,
                   uint32_t frames) override {
    if (context.num_output_buses < 1) return;
    const AudAudioBus& out = context.outputs[0];
    const uint32_t channels = channelsOf(out);
    const double increment = kTwoPi * param(AUD_OSCILLATOR_PARAM_FREQUENCY) /
                             (sampleRate() > 0 ? sampleRate() : 48000.0);
    const int waveform =
        static_cast<int>(param(AUD_OSCILLATOR_PARAM_WAVEFORM) + 0.5f);
    const AudParamRamp& amplitude = ramp(AUD_OSCILLATOR_PARAM_AMPLITUDE);
    for (uint32_t i = 0; i < frames; ++i) {
      const float a = valueAt(amplitude, i) * valueAt(gate_, i);
      const float sample = a * shape(waveform, phase_);
      for (uint32_t c = 0; c < channels; ++c) {
        out.channels[c][offset + i] = sample;
      }
      phase_ += increment;
      if (phase_ >= kTwoPi) phase_ -= kTwoPi;
    }
    gate_.advance(frames);
  }

  void handleEvent(const AudEvent& event) override {
    if (event.type != AUD_EVENT_UMP) return;
    const uint32_t word0 = event.words[0];
    const uint32_t word1 = event.words[1];
    if (aud_ump_is_note_on(word0, word1)) {
      note_ = static_cast<int32_t>(aud_ump_note(word0));
      gated_ = true;
      setParam(AUD_OSCILLATOR_PARAM_FREQUENCY,
               440.0f * std::pow(2.0f, (static_cast<float>(note_) - 69.0f) /
                                           12.0f));
      gate_.setTarget(aud_ump_note_velocity(word0, word1), kGateFrames);
    } else if (aud_ump_is_note_off(word0, word1) &&
               static_cast<int32_t>(aud_ump_note(word0)) == note_) {
      gate_.setTarget(0.0f, kGateFrames);
      note_ = -1;
    }
  }

 private:
  static constexpr uint32_t kGateFrames = 64;

  // The value of a ramp `i` frames into the range.
  static float valueAt(const AudParamRamp& ramp, uint32_t i) {
    return i < ramp.remaining()
               ? ramp.value() + ramp.step() * static_cast<float>(i)
               : ramp.target();
  }

  static float shape(int waveform, double phase) {
    const double t = phase / kTwoPi;  // 0 .. 1
    switch (waveform) {
      case 1:
        return static_cast<float>(2.0 * t - 1.0);
      case 2:
        return t < 0.5 ? 1.0f : -1.0f;
      case 3:
        return static_cast<float>(t < 0.5 ? 4.0 * t - 1.0 : 3.0 - 4.0 * t);
      default:
        return static_cast<float>(std::sin(phase));
    }
  }

  double phase_ = 0;
  AudParamRamp gate_{1.0f};
  bool gated_ = false;
  int32_t note_ = -1;
};

const AudBusDescriptor kOscillatorOutputs[] = {
    {sizeof(AudBusDescriptor), "out", "Output", AUD_BUS_MAIN, 1,
     kMaxChannelsOfNode, 1},
};

const AudEventPortDescriptor kOscillatorEventInputs[] = {
    {sizeof(AudEventPortDescriptor), "midi", "MIDI",
     AUD_EVENT_PORT_MIDI | AUD_EVENT_PORT_CONTROL, 0},
};

const AudParamDescriptor kOscillatorParams[] = {
    {sizeof(AudParamDescriptor), "frequency", "Frequency", "Hz", 20.0f,
     20000.0f, 440.0f, AUD_PARAM_AUTOMATABLE | AUD_PARAM_RAMPED |
                           AUD_PARAM_LOGARITHMIC, 0, 0},
    {sizeof(AudParamDescriptor), "amplitude", "Amplitude", "", 0.0f, 1.0f,
     0.5f, AUD_PARAM_AUTOMATABLE | AUD_PARAM_RAMPED, 0, 0},
    {sizeof(AudParamDescriptor), "waveform", "Waveform", "", 0.0f, 3.0f, 0.0f,
     AUD_PARAM_STEPPED, 4, 0},
};

const AudNodeVTable kOscillatorVTable = AudNodeVTableFor<Oscillator>::vtable();

const AudNodeDescriptor kOscillatorDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_GRAPH_OSCILLATOR_TYPE_ID,
    "Oscillator",
    "Audanika",
    AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS | AUD_NODE_CAP_LATENCY |
        AUD_NODE_CAP_TAIL | AUD_NODE_CAP_RESET_ON_STOP,
    0,
    0,
    1,
    nullptr,
    kOscillatorOutputs,
    1,
    0,
    kOscillatorEventInputs,
    nullptr,
    3,
    0,
    kOscillatorParams,
    nullptr,
    &kOscillatorVTable,
};

// ............................................................................
// aud.graph.mixer

class Mixer : public AudNodeBase {
 public:
  Mixer(const AudNodeDescriptor*, const AudHostApi*)
      : AudNodeBase(AUD_MIXER_NUM_INPUTS + 1) {
    for (uint32_t i = 0; i <= AUD_MIXER_NUM_INPUTS; ++i) setParam(i, 1.0f);
  }

 protected:
  void renderRange(const AudProcessContext& context, uint32_t offset,
                   uint32_t frames) override {
    if (context.num_output_buses < 1) return;
    const AudAudioBus& out = context.outputs[0];
    const uint32_t channels = channelsOf(out);
    for (uint32_t c = 0; c < channels; ++c) {
      float* target = out.channels[c] + offset;
      for (uint32_t i = 0; i < frames; ++i) target[i] = 0;
    }
    const uint32_t inputs =
        std::min(context.num_input_buses, uint32_t{AUD_MIXER_NUM_INPUTS});
    for (uint32_t b = 0; b < inputs; ++b) {
      const AudAudioBus& in = context.inputs[b];
      const AudParamRamp& gain = ramp(b);
      const uint32_t shared = std::min(channels, channelsOf(in));
      for (uint32_t c = 0; c < shared; ++c) {
        const float* source = in.channels[c] + offset;
        float* target = out.channels[c] + offset;
        for (uint32_t i = 0; i < frames; ++i) {
          target[i] += source[i] * valueAt(gain, i);
        }
      }
    }
    const AudParamRamp& master = ramp(AUD_MIXER_PARAM_MASTER);
    for (uint32_t c = 0; c < channels; ++c) {
      float* target = out.channels[c] + offset;
      for (uint32_t i = 0; i < frames; ++i) target[i] *= valueAt(master, i);
    }
  }

 private:
  static float valueAt(const AudParamRamp& ramp, uint32_t i) {
    return i < ramp.remaining()
               ? ramp.value() + ramp.step() * static_cast<float>(i)
               : ramp.target();
  }
};

#define AUD_MIXER_INPUT(id, name)                                        \
  {sizeof(AudBusDescriptor), id, name, AUD_BUS_MAIN | AUD_BUS_OPTIONAL, 1, \
   kMaxChannelsOfNode, 2}

const AudBusDescriptor kMixerInputs[] = {
    AUD_MIXER_INPUT("in0", "Input 1"), AUD_MIXER_INPUT("in1", "Input 2"),
    AUD_MIXER_INPUT("in2", "Input 3"), AUD_MIXER_INPUT("in3", "Input 4"),
    AUD_MIXER_INPUT("in4", "Input 5"), AUD_MIXER_INPUT("in5", "Input 6"),
    AUD_MIXER_INPUT("in6", "Input 7"), AUD_MIXER_INPUT("in7", "Input 8"),
};

const AudBusDescriptor kMixerOutputs[] = {
    {sizeof(AudBusDescriptor), "out", "Output", AUD_BUS_MAIN, 1,
     kMaxChannelsOfNode, 2},
};

const AudEventPortDescriptor kMixerEventInputs[] = {
    {sizeof(AudEventPortDescriptor), "events", "Events",
     AUD_EVENT_PORT_CONTROL, 0},
};

#define AUD_MIXER_GAIN(id, name)                                            \
  {sizeof(AudParamDescriptor), id, name, "", 0.0f, 4.0f, 1.0f,              \
   AUD_PARAM_AUTOMATABLE | AUD_PARAM_RAMPED, 0, 0}

const AudParamDescriptor kMixerParams[] = {
    AUD_MIXER_GAIN("gain0", "Gain 1"),   AUD_MIXER_GAIN("gain1", "Gain 2"),
    AUD_MIXER_GAIN("gain2", "Gain 3"),   AUD_MIXER_GAIN("gain3", "Gain 4"),
    AUD_MIXER_GAIN("gain4", "Gain 5"),   AUD_MIXER_GAIN("gain5", "Gain 6"),
    AUD_MIXER_GAIN("gain6", "Gain 7"),   AUD_MIXER_GAIN("gain7", "Gain 8"),
    AUD_MIXER_GAIN("master", "Master"),
};

const AudNodeVTable kMixerVTable = AudNodeVTableFor<Mixer>::vtable();

const AudNodeDescriptor kMixerDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_GRAPH_MIXER_TYPE_ID,
    "Mixer",
    "Audanika",
    AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS | AUD_NODE_CAP_LATENCY |
        AUD_NODE_CAP_TAIL,
    0,
    AUD_MIXER_NUM_INPUTS,
    1,
    kMixerInputs,
    kMixerOutputs,
    1,
    0,
    kMixerEventInputs,
    nullptr,
    AUD_MIXER_NUM_INPUTS + 1,
    0,
    kMixerParams,
    nullptr,
    &kMixerVTable,
};

// ............................................................................
// aud.graph.filter: the linear trapezoidal state-variable filter after
// Andrew Simper (Cytomic), stable at every cutoff.

class Filter : public AudNodeBase {
 public:
  Filter(const AudNodeDescriptor*, const AudHostApi*) : AudNodeBase(3) {
    setParam(AUD_FILTER_PARAM_CUTOFF, 1000.0f);
    setParam(AUD_FILTER_PARAM_RESONANCE, 0.2f);
    setParam(AUD_FILTER_PARAM_MODE, 0.0f);
  }

  void reset(uint32_t reason) override {
    (void)reason;
    for (uint32_t c = 0; c < kMaxChannelsOfNode; ++c) ic1_[c] = ic2_[c] = 0;
  }

 protected:
  void renderRange(const AudProcessContext& context, uint32_t offset,
                   uint32_t frames) override {
    if (context.num_input_buses < 1 || context.num_output_buses < 1) return;
    const AudAudioBus& in = context.inputs[0];
    const AudAudioBus& out = context.outputs[0];
    const uint32_t channels = std::min(channelsOf(in), channelsOf(out));
    const double rate = sampleRate() > 0 ? sampleRate() : 48000.0;
    const double cutoff = std::min<double>(param(AUD_FILTER_PARAM_CUTOFF),
                                           rate * 0.49);
    const float g = static_cast<float>(std::tan(3.141592653589793 * cutoff /
                                                rate));
    const float k = 2.0f - kResonanceRange * std::min(1.0f, std::max(0.0f, param(
                                         AUD_FILTER_PARAM_RESONANCE)));
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    const float a3 = g * a2;
    const int mode = static_cast<int>(param(AUD_FILTER_PARAM_MODE) + 0.5f);
    for (uint32_t c = 0; c < channels; ++c) {
      const float* source = in.channels[c] + offset;
      float* target = out.channels[c] + offset;
      float ic1 = ic1_[c];
      float ic2 = ic2_[c];
      for (uint32_t i = 0; i < frames; ++i) {
        const float v0 = source[i];
        const float v3 = v0 - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        switch (mode) {
          case 1:
            target[i] = v0 - k * v1 - v2;
            break;
          case 2:
            target[i] = v1;
            break;
          case 3:
            target[i] = v0 - k * v1;
            break;
          default:
            target[i] = v2;
        }
      }
      ic1_[c] = ic1;
      ic2_[c] = ic2;
    }
  }

 private:
  float ic1_[kMaxChannelsOfNode] = {};
  float ic2_[kMaxChannelsOfNode] = {};
};

const AudBusDescriptor kFilterInputs[] = {
    {sizeof(AudBusDescriptor), "in", "Input", AUD_BUS_MAIN, 1,
     kMaxChannelsOfNode, 2},
};

const AudBusDescriptor kFilterOutputs[] = {
    {sizeof(AudBusDescriptor), "out", "Output", AUD_BUS_MAIN, 1,
     kMaxChannelsOfNode, 2},
};

const AudEventPortDescriptor kFilterEventInputs[] = {
    {sizeof(AudEventPortDescriptor), "events", "Events",
     AUD_EVENT_PORT_CONTROL, 0},
};

const AudParamDescriptor kFilterParams[] = {
    {sizeof(AudParamDescriptor), "cutoff", "Cutoff", "Hz", 20.0f, 20000.0f,
     1000.0f, AUD_PARAM_AUTOMATABLE | AUD_PARAM_RAMPED | AUD_PARAM_LOGARITHMIC,
     0, 0},
    {sizeof(AudParamDescriptor), "resonance", "Resonance", "", 0.0f, 1.0f,
     0.2f, AUD_PARAM_AUTOMATABLE | AUD_PARAM_RAMPED, 0, 0},
    {sizeof(AudParamDescriptor), "mode", "Mode", "", 0.0f, 3.0f, 0.0f,
     AUD_PARAM_STEPPED, 4, 0},
};

const AudNodeVTable kFilterVTable = AudNodeVTableFor<Filter>::vtable();

const AudNodeDescriptor kFilterDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_GRAPH_FILTER_TYPE_ID,
    "Filter",
    "Audanika",
    AUD_NODE_CAP_IN_PLACE | AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS |
        AUD_NODE_CAP_LATENCY | AUD_NODE_CAP_TAIL,
    0,
    1,
    1,
    kFilterInputs,
    kFilterOutputs,
    1,
    0,
    kFilterEventInputs,
    nullptr,
    3,
    0,
    kFilterParams,
    nullptr,
    &kFilterVTable,
};

// ............................................................................
// aud.graph.channel_split: hands every channel voice message - MIDI 1.0 and
// MIDI 2.0 - to the event output of its channel, e.g. the MIDI of a plugin
// host to one instrument per channel. Output n carries UMP channel n, MIDI
// channel n + 1, of every group; every other event leaves on output 0. An
// event keeps its offset, flags and words, only its port changes. The node
// has no buses, no parameters and no state; it never allocates. It passes
// its events on (AUD_NODE_CAP_PASSES_EVENTS): the nodes behind it track the
// notes it hands them.

// The output of an event: the channel of a channel voice message, 0 for
// every other event.
uint32_t channelSplitOutput(const AudEvent& event) {
  if (event.type != AUD_EVENT_UMP) return 0;
  if (!aud_ump_is_channel_voice(event.words[0])) return 0;
  return aud_ump_channel(event.words[0]);
}

class ChannelSplit : public AudNodeBase {
 public:
  ChannelSplit(const AudNodeDescriptor*, const AudHostApi* host)
      : AudNodeBase(0), host_(host) {}

 protected:
  void renderRange(const AudProcessContext&, uint32_t, uint32_t) override {}

  // Parameter events never get here: they address the node itself, which
  // has no parameters, and AudNodeBase takes them.
  void handleEvent(const AudEvent& event) override {
    // Only the engine creates message events and emit_event refuses them;
    // the node takes no messages (no AUD_NODE_CAP_MESSAGES) and drops any.
    if (event.type == AUD_EVENT_MESSAGE) return;
    AudEvent routed = event;
    routed.port = channelSplitOutput(event);
    host_->emit_event(host_->host, this, &routed);
  }

 private:
  const AudHostApi* host_;
};

const AudEventPortDescriptor kChannelSplitEventInputs[] = {
    {sizeof(AudEventPortDescriptor), "in", "Input",
     AUD_EVENT_PORT_MIDI | AUD_EVENT_PORT_CONTROL, 0},
};

#define AUD_CHANNEL_SPLIT_OUTPUT(id, name) \
  {sizeof(AudEventPortDescriptor), id, name, AUD_EVENT_PORT_MIDI, 0}

// Output 0 also carries the events that are no channel voice messages.
const AudEventPortDescriptor kChannelSplitEventOutputs[] = {
    {sizeof(AudEventPortDescriptor), "ch1", "Channel 1",
     AUD_EVENT_PORT_MIDI | AUD_EVENT_PORT_CONTROL, 0},
    AUD_CHANNEL_SPLIT_OUTPUT("ch2", "Channel 2"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch3", "Channel 3"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch4", "Channel 4"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch5", "Channel 5"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch6", "Channel 6"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch7", "Channel 7"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch8", "Channel 8"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch9", "Channel 9"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch10", "Channel 10"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch11", "Channel 11"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch12", "Channel 12"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch13", "Channel 13"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch14", "Channel 14"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch15", "Channel 15"),
    AUD_CHANNEL_SPLIT_OUTPUT("ch16", "Channel 16"),
};

const AudNodeVTable kChannelSplitVTable =
    AudNodeVTableFor<ChannelSplit>::vtable();

const AudNodeDescriptor kChannelSplitDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_GRAPH_CHANNEL_SPLIT_TYPE_ID,
    "Channel Split",
    "Audanika",
    AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS |
        AUD_NODE_CAP_EVENT_OUTPUT | AUD_NODE_CAP_PASSES_EVENTS,
    0,
    0,
    0,
    nullptr,
    nullptr,
    1,
    AUD_CHANNEL_SPLIT_NUM_OUTPUTS,
    kChannelSplitEventInputs,
    kChannelSplitEventOutputs,
    0,
    0,
    nullptr,
    nullptr,
    &kChannelSplitVTable,
};

// ............................................................................
// aud.graph.tap: see aud_graph_tap.hpp.

const AudBusDescriptor kTapInputs[] = {
    {sizeof(AudBusDescriptor), "in", "Input", AUD_BUS_MAIN, 1, kMaxChannels,
     2},
};

const AudBusDescriptor kTapOutputs[] = {
    {sizeof(AudBusDescriptor), "out", "Output", AUD_BUS_MAIN | AUD_BUS_OPTIONAL,
     1, kMaxChannels, 2},
};

const AudEventPortDescriptor kTapEventInputs[] = {
    {sizeof(AudEventPortDescriptor), "events", "Events",
     AUD_EVENT_PORT_CONTROL, 0},
};

const AudParamDescriptor kTapParams[] = {
    {sizeof(AudParamDescriptor), "hold", "Hold", "s", 0.0f, 10.0f,
     kDefaultTapHold, 0, 0, 0},
    {sizeof(AudParamDescriptor), "limit", "Limit", "dBFS", -20.0f, 0.0f, 0.0f,
     0, 0, 0},
    {sizeof(AudParamDescriptor), "interval", "Interval", "s", 0.0f, 1.0f, 0.0f,
     0, 0, 0},
};

const AudNodeVTable kTapVTable = AudNodeVTableFor<Tap>::vtable();

const AudNodeDescriptor kTapDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_GRAPH_TAP_TYPE_ID,
    "Tap",
    "Audanika",
    AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS | AUD_NODE_CAP_MESSAGES,
    0,
    1,
    1,
    kTapInputs,
    kTapOutputs,
    1,
    0,
    kTapEventInputs,
    nullptr,
    3,
    0,
    kTapParams,
    nullptr,
    &kTapVTable,
};

// ............................................................................
// aud.graph.pan: places a mono signal between left and right at constant
// power, 3 dB down on both sides in the middle, and balances a stereo
// signal: the side the sound moves away from fades, the other stays, and
// nothing moves from one side to the other.

class Pan : public AudNodeBase {
 public:
  Pan(const AudNodeDescriptor*, const AudHostApi*) : AudNodeBase(1) {
    setParam(AUD_PAN_PARAM_PAN, 0.0f);
  }

 protected:
  void renderRange(const AudProcessContext& context, uint32_t offset,
                   uint32_t frames) override {
    if (context.num_input_buses < 1 || context.num_output_buses < 1) return;
    const AudAudioBus& in = context.inputs[0];
    const AudAudioBus& out = context.outputs[0];
    if (in.num_channels < 1 || out.num_channels < 2) return;
    const bool mono = in.num_channels == 1;
    const float* inLeft = in.channels[0] + offset;
    const float* inRight = mono ? inLeft : in.channels[1] + offset;
    float* outLeft = out.channels[0] + offset;
    float* outRight = out.channels[1] + offset;
    const AudParamRamp& place = ramp(AUD_PAN_PARAM_PAN);
    const uint32_t moving = std::min(frames, place.remaining());
    for (uint32_t i = 0; i < moving; ++i) {
      const Sides sides = sidesAt(
          place.value() + place.step() * static_cast<float>(i), mono);
      outLeft[i] = inLeft[i] * sides.left;
      outRight[i] = inRight[i] * sides.right;
    }
    if (moving == frames) return;
    const Sides sides = sidesAt(place.target(), mono);
    for (uint32_t i = moving; i < frames; ++i) {
      outLeft[i] = inLeft[i] * sides.left;
      outRight[i] = inRight[i] * sides.right;
    }
  }

 private:
  // The factors of both sides.
  struct Sides {
    float left;
    float right;
  };

  // Both laws are written with sines from 0, so that the side the sound
  // left is exactly silent at the end of the way.
  static Sides sidesAt(float pan, bool mono) {
    const double place =
        std::min(1.0, std::max(-1.0, static_cast<double>(pan)));
    if (mono) {
      return {static_cast<float>(std::sin((1.0 - place) * kTwoPi / 8.0)),
              static_cast<float>(std::sin((1.0 + place) * kTwoPi / 8.0))};
    }
    const float faded = static_cast<float>(
        std::sin((1.0 - std::fabs(place)) * kTwoPi / 4.0));
    return place > 0 ? Sides{faded, 1.0f} : Sides{1.0f, faded};
  }
};

const AudBusDescriptor kPanInputs[] = {
    {sizeof(AudBusDescriptor), "in", "Input", AUD_BUS_MAIN, 1, 2, 2},
};

const AudBusDescriptor kPanOutputs[] = {
    {sizeof(AudBusDescriptor), "out", "Output", AUD_BUS_MAIN, 2, 2, 2},
};

const AudEventPortDescriptor kPanEventInputs[] = {
    {sizeof(AudEventPortDescriptor), "events", "Events",
     AUD_EVENT_PORT_CONTROL, 0},
};

const AudParamDescriptor kPanParams[] = {
    {sizeof(AudParamDescriptor), "pan", "Pan", "", -1.0f, 1.0f, 0.0f,
     AUD_PARAM_AUTOMATABLE | AUD_PARAM_RAMPED, 0, 0},
};

const AudNodeVTable kPanVTable = AudNodeVTableFor<Pan>::vtable();

const AudNodeDescriptor kPanDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_GRAPH_PAN_TYPE_ID,
    "Pan",
    "Audanika",
    AUD_NODE_CAP_IN_PLACE | AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS,
    0,
    1,
    1,
    kPanInputs,
    kPanOutputs,
    1,
    0,
    kPanEventInputs,
    nullptr,
    1,
    0,
    kPanParams,
    nullptr,
    &kPanVTable,
};

// ............................................................................
// aud.graph.note_map: see aud_graph_note_map.hpp.

const AudEventPortDescriptor kNoteMapEventInputs[] = {
    {sizeof(AudEventPortDescriptor), "in", "Input",
     AUD_EVENT_PORT_MIDI | AUD_EVENT_PORT_CONTROL, 0},
};

const AudEventPortDescriptor kNoteMapEventOutputs[] = {
    {sizeof(AudEventPortDescriptor), "out", "Output",
     AUD_EVENT_PORT_MIDI | AUD_EVENT_PORT_CONTROL, 0},
};

const AudParamDescriptor kNoteMapParams[] = {
    {sizeof(AudParamDescriptor), "channels", "Channels", "", 0.0f,
     kAllMidiChannels, kAllMidiChannels, AUD_PARAM_STEPPED, 65536, 0},
    {sizeof(AudParamDescriptor), "low_key", "Lowest Key", "", 0.0f, 127.0f,
     0.0f, AUD_PARAM_AUTOMATABLE | AUD_PARAM_STEPPED, 128, 0},
    {sizeof(AudParamDescriptor), "high_key", "Highest Key", "", 0.0f, 127.0f,
     127.0f, AUD_PARAM_AUTOMATABLE | AUD_PARAM_STEPPED, 128, 0},
    {sizeof(AudParamDescriptor), "shift", "Shift", "", -48.0f, 48.0f, 0.0f,
     AUD_PARAM_AUTOMATABLE | AUD_PARAM_STEPPED, 97, 0},
    {sizeof(AudParamDescriptor), "channel_out", "Output Channel", "", 0.0f,
     16.0f, 0.0f, AUD_PARAM_AUTOMATABLE | AUD_PARAM_STEPPED, 17, 0},
};

const AudNodeVTable kNoteMapVTable = AudNodeVTableFor<NoteMap>::vtable();

const AudNodeDescriptor kNoteMapDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_GRAPH_NOTE_MAP_TYPE_ID,
    "Note Map",
    "Audanika",
    AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS |
        AUD_NODE_CAP_EVENT_OUTPUT,
    0,
    0,
    0,
    nullptr,
    nullptr,
    1,
    1,
    kNoteMapEventInputs,
    kNoteMapEventOutputs,
    AUD_NOTE_MAP_NUM_PARAMS,
    0,
    kNoteMapParams,
    nullptr,
    &kNoteMapVTable,
};

// ............................................................................
// aud.graph.note_merge: see aud_graph_note_merge.hpp.

#define AUD_NOTE_MERGE_INPUT(id, name)         \
  {sizeof(AudEventPortDescriptor), id, name,   \
   AUD_EVENT_PORT_MIDI | AUD_EVENT_PORT_CONTROL, 0}

const AudEventPortDescriptor kNoteMergeEventInputs[] = {
    AUD_NOTE_MERGE_INPUT("in1", "Input 1"),
    AUD_NOTE_MERGE_INPUT("in2", "Input 2"),
    AUD_NOTE_MERGE_INPUT("in3", "Input 3"),
    AUD_NOTE_MERGE_INPUT("in4", "Input 4"),
    AUD_NOTE_MERGE_INPUT("in5", "Input 5"),
    AUD_NOTE_MERGE_INPUT("in6", "Input 6"),
    AUD_NOTE_MERGE_INPUT("in7", "Input 7"),
    AUD_NOTE_MERGE_INPUT("in8", "Input 8"),
    AUD_NOTE_MERGE_INPUT("in9", "Input 9"),
    AUD_NOTE_MERGE_INPUT("in10", "Input 10"),
    AUD_NOTE_MERGE_INPUT("in11", "Input 11"),
    AUD_NOTE_MERGE_INPUT("in12", "Input 12"),
    AUD_NOTE_MERGE_INPUT("in13", "Input 13"),
    AUD_NOTE_MERGE_INPUT("in14", "Input 14"),
    AUD_NOTE_MERGE_INPUT("in15", "Input 15"),
    AUD_NOTE_MERGE_INPUT("in16", "Input 16"),
    AUD_NOTE_MERGE_INPUT("in17", "Input 17"),
    AUD_NOTE_MERGE_INPUT("in18", "Input 18"),
    AUD_NOTE_MERGE_INPUT("in19", "Input 19"),
    AUD_NOTE_MERGE_INPUT("in20", "Input 20"),
    AUD_NOTE_MERGE_INPUT("in21", "Input 21"),
    AUD_NOTE_MERGE_INPUT("in22", "Input 22"),
    AUD_NOTE_MERGE_INPUT("in23", "Input 23"),
    AUD_NOTE_MERGE_INPUT("in24", "Input 24"),
    AUD_NOTE_MERGE_INPUT("in25", "Input 25"),
    AUD_NOTE_MERGE_INPUT("in26", "Input 26"),
    AUD_NOTE_MERGE_INPUT("in27", "Input 27"),
    AUD_NOTE_MERGE_INPUT("in28", "Input 28"),
    AUD_NOTE_MERGE_INPUT("in29", "Input 29"),
    AUD_NOTE_MERGE_INPUT("in30", "Input 30"),
    AUD_NOTE_MERGE_INPUT("in31", "Input 31"),
    AUD_NOTE_MERGE_INPUT("in32", "Input 32"),
    AUD_NOTE_MERGE_INPUT("in33", "Input 33"),
    AUD_NOTE_MERGE_INPUT("in34", "Input 34"),
    AUD_NOTE_MERGE_INPUT("in35", "Input 35"),
    AUD_NOTE_MERGE_INPUT("in36", "Input 36"),
    AUD_NOTE_MERGE_INPUT("in37", "Input 37"),
    AUD_NOTE_MERGE_INPUT("in38", "Input 38"),
    AUD_NOTE_MERGE_INPUT("in39", "Input 39"),
    AUD_NOTE_MERGE_INPUT("in40", "Input 40"),
    AUD_NOTE_MERGE_INPUT("in41", "Input 41"),
    AUD_NOTE_MERGE_INPUT("in42", "Input 42"),
    AUD_NOTE_MERGE_INPUT("in43", "Input 43"),
    AUD_NOTE_MERGE_INPUT("in44", "Input 44"),
    AUD_NOTE_MERGE_INPUT("in45", "Input 45"),
    AUD_NOTE_MERGE_INPUT("in46", "Input 46"),
    AUD_NOTE_MERGE_INPUT("in47", "Input 47"),
    AUD_NOTE_MERGE_INPUT("in48", "Input 48"),
    AUD_NOTE_MERGE_INPUT("in49", "Input 49"),
    AUD_NOTE_MERGE_INPUT("in50", "Input 50"),
    AUD_NOTE_MERGE_INPUT("in51", "Input 51"),
    AUD_NOTE_MERGE_INPUT("in52", "Input 52"),
    AUD_NOTE_MERGE_INPUT("in53", "Input 53"),
    AUD_NOTE_MERGE_INPUT("in54", "Input 54"),
    AUD_NOTE_MERGE_INPUT("in55", "Input 55"),
    AUD_NOTE_MERGE_INPUT("in56", "Input 56"),
    AUD_NOTE_MERGE_INPUT("in57", "Input 57"),
    AUD_NOTE_MERGE_INPUT("in58", "Input 58"),
    AUD_NOTE_MERGE_INPUT("in59", "Input 59"),
    AUD_NOTE_MERGE_INPUT("in60", "Input 60"),
    AUD_NOTE_MERGE_INPUT("in61", "Input 61"),
    AUD_NOTE_MERGE_INPUT("in62", "Input 62"),
    AUD_NOTE_MERGE_INPUT("in63", "Input 63"),
    AUD_NOTE_MERGE_INPUT("in64", "Input 64"),
};

const AudEventPortDescriptor kNoteMergeEventOutputs[] = {
    {sizeof(AudEventPortDescriptor), "out", "Output",
     AUD_EVENT_PORT_MIDI | AUD_EVENT_PORT_CONTROL, 0},
};

const AudParamDescriptor kNoteMergeParams[] = {
    {sizeof(AudParamDescriptor), "retrigger", "Retrigger", "", 0.0f,
     kRetriggerEveryChannel, kRetriggerEveryChannel, AUD_PARAM_STEPPED, 65536,
     0},
};

const AudNodeVTable kNoteMergeVTable = AudNodeVTableFor<NoteMerge>::vtable();

const AudNodeDescriptor kNoteMergeDescriptor = {
    sizeof(AudNodeDescriptor),
    AUD_ABI_VERSION_MAJOR,
    AUD_ABI_VERSION_MINOR,
    1,
    AUD_GRAPH_NOTE_MERGE_TYPE_ID,
    "Note Merge",
    "Audanika",
    AUD_NODE_CAP_VARIABLE_BLOCK | AUD_NODE_CAP_EVENTS |
        AUD_NODE_CAP_EVENT_OUTPUT,
    0,
    0,
    0,
    nullptr,
    nullptr,
    AUD_NOTE_MERGE_NUM_INPUTS,
    1,
    kNoteMergeEventInputs,
    kNoteMergeEventOutputs,
    AUD_NOTE_MERGE_NUM_PARAMS,
    0,
    kNoteMergeParams,
    nullptr,
    &kNoteMergeVTable,
};

}  // namespace

const AudNodeDescriptor& tapDescriptor() { return kTapDescriptor; }

int32_t registerReferenceNodes(const AudHostApi* host) {
  const AudNodeDescriptor* descriptors[] = {
      &kTapDescriptor,    &kOscillatorDescriptor,   &kMixerDescriptor,
      &kFilterDescriptor, &kChannelSplitDescriptor, &kPanDescriptor,
      &kNoteMapDescriptor, &kNoteMergeDescriptor};
  for (const AudNodeDescriptor* descriptor : descriptors) {
    const int32_t result = host->register_node_type(host->host, descriptor);
    if (result != AUD_OK) return result;
  }
  return AUD_OK;
}

}  // namespace aud
