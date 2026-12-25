// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The node aud.graph.tap: it passes its audio through and shows it to the
// control thread. The audio thread writes, the control thread reads
// through the calls of the engine (aud_graph_tap_read,
// aud_graph_tap_meter); neither waits for the other.

#ifndef AUD_GRAPH_TAP_HPP
#define AUD_GRAPH_TAP_HPP

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

#include "aud_graph_internal.hpp"
#include "aud_node_base.hpp"

namespace aud {

// The least frames a tap keeps: 8192 are 170 ms at 48 kHz, enough for a
// scope that reads once per frame of the UI.
constexpr uint32_t kMinTapRingFrames = 8192;

class Tap : public AudNodeBase {
 public:
  Tap(const AudNodeDescriptor*, const AudHostApi*) : AudNodeBase(0) {}

  // [control] Sizes the ring and forgets what the tap saw.
  int32_t prepare(const AudPrepareInfo& info) override {
    AudNodeBase::prepare(info);
    channels_ = info.num_input_buses < 1 ? 0 : info.input_channels[0];
    ringFrames_ = std::max(info.max_frames * 2, kMinTapRingFrames);
    const size_t samples = static_cast<size_t>(ringFrames_) * channels_;
    ring_.reset(new std::atomic<float>[samples]);
    for (size_t i = 0; i < samples; ++i) {
      ring_[i].store(0.0f, std::memory_order_relaxed);
    }
    writePos_.store(0, std::memory_order_relaxed);
    meters_.reset(new Meter[channels_]);
    return AUD_OK;
  }

  // [realtime] Renders a block; hides the one of the base, because the
  // meters cover the block however many ranges its events split it into.
  void process(const AudProcessContext& context) {
    generation_.fetch_add(1, std::memory_order_acq_rel);
    for (uint32_t c = 0; c < channels_; ++c) meters_[c].beginBlock();
    AudNodeBase::process(context);
    for (uint32_t c = 0; c < channels_; ++c) {
      meters_[c].endBlock(context.frames);
    }
    generation_.fetch_add(1, std::memory_order_acq_rel);
  }

  // [control] Copies the most recent `frames` frames of `channel`;
  // AUD_ERROR_FAILED when the audio thread kept writing meanwhile.
  int32_t read(uint32_t channel, float* out, uint32_t frames) const {
    if (channel >= channels_ || frames > ringFrames_) {
      return AUD_ERROR_INVALID_ARGUMENT;
    }
    // A seqlock: the generation is odd while the realtime thread writes.
    for (uint32_t attempt = 0; attempt < kTapReadAttempts; ++attempt) {
      const uint32_t before = generation_.load(std::memory_order_acquire);
      if (before & 1) continue;
      const uint32_t writePos = writePos_.load(std::memory_order_relaxed);
      const std::atomic<float>* ring = ringOf(channel);
      for (uint32_t i = 0; i < frames; ++i) {
        const uint32_t position =
            (writePos + ringFrames_ - frames + i) % ringFrames_;
        out[i] = ring[position].load(std::memory_order_relaxed);
      }
      std::atomic_thread_fence(std::memory_order_acquire);
      if (generation_.load(std::memory_order_acquire) == before) return AUD_OK;
    }
    return AUD_ERROR_FAILED;
  }

  // [control] The peak and root mean square of the last block.
  int32_t meter(uint32_t channel, float* peak, float* rms) const {
    if (channel >= channels_) return AUD_ERROR_INVALID_ARGUMENT;
    *peak = meters_[channel].peak.load(std::memory_order_acquire);
    *rms = meters_[channel].rms.load(std::memory_order_acquire);
    return AUD_OK;
  }

 protected:
  void renderRange(const AudProcessContext& context, uint32_t offset,
                   uint32_t frames) override {
    if (context.num_input_buses < 1) return;
    const AudAudioBus& in = context.inputs[0];
    if (context.num_output_buses > 0) {
      passThrough(in, context.outputs[0], offset, frames);
    }
    const uint32_t start = writePos_.load(std::memory_order_relaxed);
    for (uint32_t c = 0; c < channels_ && c < in.num_channels; ++c) {
      const float* source = in.channels[c] + offset;
      std::atomic<float>* ring = ringOf(c);
      uint32_t position = start;
      for (uint32_t i = 0; i < frames; ++i) {
        ring[position].store(source[i], std::memory_order_relaxed);
        position = position + 1 == ringFrames_ ? 0 : position + 1;
      }
      meters_[c].add(source, frames);
    }
    writePos_.store((start + frames) % ringFrames_, std::memory_order_relaxed);
  }

 private:
  // What the tap knows about the level of one channel.
  struct Meter {
    // Audio thread: the block so far.
    float blockPeak = 0;
    double blockSum = 0;
    // Audio thread writes, control thread reads.
    std::atomic<float> peak{0};
    std::atomic<float> rms{0};

    void beginBlock() {
      blockPeak = 0;
      blockSum = 0;
    }

    void add(const float* source, uint32_t frames) {
      float highest = blockPeak;
      double sum = blockSum;
      for (uint32_t i = 0; i < frames; ++i) {
        const float v = source[i];
        highest = std::max(highest, std::fabs(v));
        sum += static_cast<double>(v) * v;
      }
      blockPeak = highest;
      blockSum = sum;
    }

    void endBlock(uint32_t frames) {
      peak.store(blockPeak, std::memory_order_relaxed);
      rms.store(frames == 0
                    ? 0.0f
                    : static_cast<float>(std::sqrt(blockSum / frames)),
                std::memory_order_relaxed);
    }
  };

  // Copies the input to the output; a channel the input lacks is silent.
  static void passThrough(const AudAudioBus& in, const AudAudioBus& out,
                          uint32_t offset, uint32_t frames) {
    for (uint32_t c = 0; c < out.num_channels; ++c) {
      float* target = out.channels[c] + offset;
      if (c < in.num_channels) {
        std::memcpy(target, in.channels[c] + offset, sizeof(float) * frames);
      } else {
        std::memset(target, 0, sizeof(float) * frames);
      }
    }
  }

  std::atomic<float>* ringOf(uint32_t channel) const {
    return ring_.get() + static_cast<size_t>(channel) * ringFrames_;
  }

  uint32_t channels_ = 0;
  uint32_t ringFrames_ = 0;
  // The ring and its write position are relaxed atomics: the control
  // thread reads them while the realtime thread writes, the generation (a
  // seqlock) tells a torn read apart; plain floats there were a data race.
  std::unique_ptr<std::atomic<float>[]> ring_;  // channels_ x ringFrames_
  std::atomic<uint32_t> writePos_{0};
  std::atomic<uint32_t> generation_{0};
  std::unique_ptr<Meter[]> meters_;
};

// The descriptor of aud.graph.tap.
const AudNodeDescriptor& tapDescriptor();

}  // namespace aud

#endif  // AUD_GRAPH_TAP_HPP
