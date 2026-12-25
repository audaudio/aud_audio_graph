// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The node aud.graph.tap: it passes its audio through and shows it to the
// control thread - the recent samples, the level of the last block, and
// levels that miss nothing between two readings: the highest peak, an
// average, a held peak and the number of clipped samples. The audio thread
// writes, the control thread reads through the calls of the engine
// (aud_graph_tap_read, aud_graph_tap_meter, aud_graph_tap_levels); neither
// waits for the other. On demand the tap sends the levels as messages.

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
// The window of the average: 30 sums of 10 ms each.
constexpr uint32_t kTapWindowSums = 30;
constexpr double kTapSumSeconds = 0.01;
// How long a held peak stays, and how fast it falls afterwards.
constexpr float kDefaultTapHold = 1.5f;
constexpr double kTapFallDbPerSecond = 20.0;
// The shortest time between two messages with the levels.
constexpr double kMinTapInterval = 1.0 / 60.0;
// A falling peak below this is silence: -120 dBFS.
constexpr double kTapSilence = 1e-6;

class Tap : public AudNodeBase {
 public:
  Tap(const AudNodeDescriptor*, const AudHostApi* host)
      : AudNodeBase(3), host_(host) {
    setParam(AUD_TAP_PARAM_HOLD, kDefaultTapHold);
    setParam(AUD_TAP_PARAM_LIMIT, 0.0f);
    setParam(AUD_TAP_PARAM_INTERVAL, 0.0f);
  }

  // [control] Sizes the ring and forgets what the tap saw.
  int32_t prepare(const AudPrepareInfo& info) override {
    AudNodeBase::prepare(info);
    sumFrames_ = std::max(
        1u, static_cast<uint32_t>(std::lround(info.sample_rate *
                                              kTapSumSeconds)));
    fall_ = std::pow(10.0, -kTapFallDbPerSecond / 20.0 / info.sample_rate);
    channels_ = info.num_input_buses < 1 ? 0 : info.input_channels[0];
    ringFrames_ = std::max(info.max_frames * 2, kMinTapRingFrames);
    const size_t samples = static_cast<size_t>(ringFrames_) * channels_;
    ring_.reset(new std::atomic<float>[samples]);
    for (size_t i = 0; i < samples; ++i) {
      ring_[i].store(0.0f, std::memory_order_relaxed);
    }
    writePos_.store(0, std::memory_order_relaxed);
    meters_.reset(new Meter[channels_]);
    sinceSend_ = 0;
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
    sendLevels(context.frames);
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

  // [control] The levels since the last call; starts the peak again.
  int32_t levels(uint32_t channel, AudTapLevels* out) {
    if (channel >= channels_) return AUD_ERROR_INVALID_ARGUMENT;
    Meter& meter = meters_[channel];
    out->peak = meter.unreadPeak.exchange(0.0f, std::memory_order_acq_rel);
    out->rms = meter.windowRms.load(std::memory_order_acquire);
    out->held = meter.heldPeak.load(std::memory_order_acquire);
    out->clipped = meter.clipped.load(std::memory_order_acquire);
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
    const MeterSettings settings = meterSettings();
    const uint32_t start = writePos_.load(std::memory_order_relaxed);
    for (uint32_t c = 0; c < channels_ && c < in.num_channels; ++c) {
      const float* source = in.channels[c] + offset;
      std::atomic<float>* ring = ringOf(c);
      uint32_t position = start;
      for (uint32_t i = 0; i < frames; ++i) {
        ring[position].store(source[i], std::memory_order_relaxed);
        position = position + 1 == ringFrames_ ? 0 : position + 1;
      }
      meters_[c].add(source, frames, settings);
    }
    writePos_.store((start + frames) % ringFrames_, std::memory_order_relaxed);
  }

  void handleEvent(const AudEvent& event) override {
    const AudMessage* message = aud_event_message(&event);
    if (message == nullptr || std::strcmp(message->path, "/clear") != 0) return;
    for (uint32_t c = 0; c < channels_; ++c) meters_[c].clear();
  }

 private:
  // What the meters of all channels share for a range of frames.
  struct MeterSettings {
    uint32_t sumFrames;   // frames of one sum of the window
    uint32_t holdFrames;  // frames a held peak stays
    double fall;          // factor per frame of a falling peak
    float limit;          // linear
  };

  // What the tap knows about the level of one channel. The plain fields
  // belong to the audio thread, which publishes the atomics at the end of
  // a block. Every number but the two of the last block depends on the
  // samples alone, not on the blocks they come in.
  struct Meter {
    // The block so far.
    float blockPeak = 0;
    double blockSum = 0;
    // The window of the average.
    double sums[kTapWindowSums] = {};
    uint32_t nextSum = 0;
    double openSum = 0;
    uint32_t openFrames = 0;
    double average = 0;
    // The held peak.
    double holding = 0;
    uint32_t holdLeft = 0;
    uint64_t overs = 0;
    // The peak since the last message.
    float messagePeak = 0;
    // For the control thread.
    std::atomic<float> peak{0};
    std::atomic<float> rms{0};
    std::atomic<float> unreadPeak{0};
    std::atomic<float> windowRms{0};
    std::atomic<float> heldPeak{0};
    std::atomic<uint64_t> clipped{0};

    void beginBlock() {
      blockPeak = 0;
      blockSum = 0;
    }

    void add(const float* source, uint32_t frames,
             const MeterSettings& settings) {
      uint32_t done = 0;
      while (done < frames) {
        const uint32_t count =
            std::min(frames - done, settings.sumFrames - openFrames);
        const double sum = addPeaks(source + done, count, settings);
        blockSum += sum;
        openSum += sum;
        openFrames += count;
        done += count;
        if (openFrames == settings.sumFrames) closeSum(settings.sumFrames);
      }
    }

    void endBlock(uint32_t frames) {
      peak.store(blockPeak, std::memory_order_relaxed);
      rms.store(frames == 0
                    ? 0.0f
                    : static_cast<float>(std::sqrt(blockSum / frames)),
                std::memory_order_relaxed);
      messagePeak = std::max(messagePeak, blockPeak);
      // The reader swaps the peak with 0. When it does so between the two
      // steps here, it took a peak at least as high as this block's, or
      // the store hands this one to the next read: none is lost.
      if (blockPeak > unreadPeak.load(std::memory_order_acquire)) {
        unreadPeak.store(blockPeak, std::memory_order_release);
      }
      windowRms.store(static_cast<float>(average), std::memory_order_release);
      heldPeak.store(static_cast<float>(holding), std::memory_order_release);
      clipped.store(overs, std::memory_order_release);
    }

    void clear() {
      holding = 0;
      holdLeft = 0;
      overs = 0;
    }

   private:
    // Follows the peaks of a run of samples; returns the sum of their
    // squares.
    double addPeaks(const float* source, uint32_t frames,
                    const MeterSettings& settings) {
      float highest = blockPeak;
      double sum = 0;
      for (uint32_t i = 0; i < frames; ++i) {
        const float level = std::fabs(source[i]);
        highest = std::max(highest, level);
        sum += static_cast<double>(level) * level;
        if (level >= settings.limit) overs += 1;
        if (holdLeft == 0) holding *= settings.fall;
        if (level >= holding) {
          holding = level;
          holdLeft = settings.holdFrames;
        } else if (holdLeft > 0) {
          holdLeft -= 1;
        }
      }
      blockPeak = highest;
      return sum;
    }

    // Closes a sum of the window and takes the average of all of them; a
    // falling peak ends here once it is silence.
    void closeSum(uint32_t sumFrames) {
      if (holding < kTapSilence) holding = 0;
      sums[nextSum] = openSum;
      nextSum = nextSum + 1 == kTapWindowSums ? 0 : nextSum + 1;
      openSum = 0;
      openFrames = 0;
      double total = 0;
      for (const double sum : sums) total += sum;
      average = std::sqrt(total / (static_cast<double>(sumFrames) *
                                   kTapWindowSums));
    }
  };

  MeterSettings meterSettings() {
    const float limit = param(AUD_TAP_PARAM_LIMIT);
    if (limit != limitDb_) {
      limitDb_ = limit;
      limit_ = std::pow(10.0f, limit / 20.0f);
    }
    return {sumFrames_,
            static_cast<uint32_t>(std::lround(
                std::max(0.0f, param(AUD_TAP_PARAM_HOLD)) * sampleRate())),
            fall_, limit_};
  }

  // Sends the levels of every channel when the interval is over; `frames`
  // is the block that just ended.
  void sendLevels(uint32_t frames) {
    const double interval = param(AUD_TAP_PARAM_INTERVAL);
    if (interval <= 0) {
      // The first message covers the time from the start of the sending.
      sinceSend_ = 0;
      for (uint32_t c = 0; c < channels_; ++c) meters_[c].messagePeak = 0;
      return;
    }
    const uint32_t every = std::max(
        1u, static_cast<uint32_t>(std::lround(
                std::max(interval, kMinTapInterval) * sampleRate())));
    sinceSend_ += frames;
    if (sinceSend_ < every) return;
    // What the block runs beyond the interval counts for the next one, so
    // that the rate is right on average.
    sinceSend_ %= every;
    for (uint32_t c = 0; c < channels_; ++c) sendChannel(c);
  }

  void sendChannel(uint32_t channel) {
    Meter& meter = meters_[channel];
    AudMessageArg args[5] = {};
    for (AudMessageArg& arg : args) {
      arg.struct_size = sizeof(AudMessageArg);
      arg.type = AUD_ARG_FLOAT;
    }
    args[0].type = AUD_ARG_INT32;
    args[0].value.i = static_cast<int32_t>(channel);
    args[1].value.f = meter.messagePeak;
    args[2].value.f = static_cast<float>(meter.average);
    args[3].value.f = static_cast<float>(meter.holding);
    args[4].type = AUD_ARG_INT64;
    args[4].value.h = static_cast<int64_t>(meter.overs);
    const AudMessage message{sizeof(AudMessage), 5, "/levels", args};
    host_->emit_message(host_->host, this, &message);
    meter.messagePeak = 0;
  }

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

  const AudHostApi* host_;
  uint32_t channels_ = 0;
  uint32_t ringFrames_ = 0;
  uint32_t sumFrames_ = 1;
  double fall_ = 1;
  float limitDb_ = 0;
  float limit_ = 1;  // limitDb_ as a level
  // The ring and its write position are relaxed atomics: the control
  // thread reads them while the realtime thread writes, the generation (a
  // seqlock) tells a torn read apart; plain floats there were a data race.
  std::unique_ptr<std::atomic<float>[]> ring_;  // channels_ x ringFrames_
  std::atomic<uint32_t> writePos_{0};
  std::atomic<uint32_t> generation_{0};
  std::unique_ptr<Meter[]> meters_;
  uint32_t sinceSend_ = 0;  // frames since the last message
};

// The descriptor of aud.graph.tap.
const AudNodeDescriptor& tapDescriptor();

}  // namespace aud

#endif  // AUD_GRAPH_TAP_HPP
