// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of the levels of aud.graph.tap: the highest peak since
// the last read, the average over 300 ms, the held peak and the count of
// clipped samples - the same for every block size and sample rate, and
// read on one thread while another renders. The signal comes in through
// the input bus of the graph, so a test knows every sample.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

constexpr double kPi = 3.141592653589793;

double decibels(double level) { return 20.0 * std::log10(level); }

// A tap between the input and the output of a graph.
struct TapFixture {
  Fixture f;
  int32_t tap = 0;
  uint32_t channels;
  uint32_t block;
  int64_t position = 0;

  explicit TapFixture(uint32_t numChannels = 1, uint32_t blockFrames = 256,
                      double sampleRate = kRate)
      : f(numChannels, numChannels, 1024,
          [sampleRate](AudGraphConfig& c) { c.sample_rate = sampleRate; }),
        channels(numChannels),
        block(blockFrames) {
    const AudNodeConfig config{
        sizeof(AudNodeConfig), 1, &channels, 1, &channels, 0, 0};
    tap = f.node(AUD_GRAPH_TAP_TYPE_ID, &config);
    f.commit([&] {
      f.connect(AUD_GRAPH_NODE, tap);
      f.connect(tap, AUD_GRAPH_NODE);
    });
    aud_graph_start(f.graph);
  }

  // Renders `frames` frames of `signal`, a function of the sample position,
  // into every channel.
  void play(uint32_t frames, const std::function<float(int64_t)>& signal) {
    uint32_t done = 0;
    while (done < frames) {
      const uint32_t n = std::min(block, frames - done);
      for (uint32_t c = 0; c < channels; ++c) {
        for (uint32_t i = 0; i < n; ++i) f.in[c][i] = signal(position + i);
      }
      AUD_CHECK(f.render(n) == AUD_OK);
      position += n;
      done += n;
    }
  }

  void silence(uint32_t frames) {
    play(frames, [](int64_t) { return 0.0f; });
  }

  void param(uint32_t index, float value) {
    AUD_CHECK(aud_graph_set_param(f.graph, tap, index, value, 0) == AUD_OK);
  }

  AudTapLevels levels(uint32_t channel = 0) {
    AudTapLevels out{};
    out.struct_size = sizeof(AudTapLevels);
    AUD_CHECK(aud_graph_tap_levels(f.graph, tap, channel, &out) == AUD_OK);
    return out;
  }

  void clear() {
    const AudMessage message{sizeof(AudMessage), 0, "/clear", nullptr};
    AUD_CHECK(aud_graph_send_message(f.graph, tap, &message, nullptr, 0) ==
              AUD_OK);
  }
};

std::function<float(int64_t)> sine(double frequency, double amplitude,
                                   double rate = kRate) {
  return [=](int64_t n) {
    return static_cast<float>(
        amplitude * std::sin(2 * kPi * frequency * static_cast<double>(n) / rate));
  };
}

// A message "/levels" of a tap.
struct LevelsMessage {
  int32_t node;
  int32_t channel;
  float peak;
  float rms;
  float held;
  int64_t clipped;
};

// Takes the messages of the tap and checks their layout.
std::vector<LevelsMessage> takeLevels(TapFixture& t) {
  std::vector<AudGraphMessage> records(256);
  const int32_t count =
      aud_graph_take_messages(t.f.graph, records.data(), 256);
  std::vector<LevelsMessage> result;
  for (int32_t i = 0; i < count; ++i) {
    const AudGraphMessage& record = records[i];
    const uint8_t* at = record.data;
    AUD_CHECK(std::strcmp(reinterpret_cast<const char*>(at), "/levels") == 0);
    at += std::strlen("/levels") + 1;
    LevelsMessage m{};
    m.node = record.node;
    AUD_CHECK(record.num_args == 5);
    AUD_CHECK(at[0] == 'i' && at[5] == 'f' && at[10] == 'f' && at[15] == 'f' &&
              at[20] == 'h');
    std::memcpy(&m.channel, at + 1, 4);
    std::memcpy(&m.peak, at + 6, 4);
    std::memcpy(&m.rms, at + 11, 4);
    std::memcpy(&m.held, at + 16, 4);
    std::memcpy(&m.clipped, at + 21, 8);
    result.push_back(m);
  }
  return result;
}

}  // namespace

AUD_TEST(a_sine_reads_its_peak_and_its_average) {
  const double amplitude = std::pow(10.0, -6.0 / 20.0);
  for (const double rate : {44100.0, 48000.0, 96000.0}) {
    TapFixture t(2, 256, rate);
    // Exactly the 300 ms of the window.
    t.play(static_cast<uint32_t>(rate * 0.3), sine(1000, amplitude, rate));
    for (uint32_t c = 0; c < 2; ++c) {
      const AudTapLevels levels = t.levels(c);
      AUD_CHECK_NEAR(decibels(levels.peak), -6.0, 0.1);
      AUD_CHECK_NEAR(decibels(levels.rms), -9.0, 0.1);
      AUD_CHECK_NEAR(decibels(levels.held), -6.0, 0.1);
      AUD_CHECK(levels.clipped == 0);
    }
  }
}

AUD_TEST(the_average_forgets_what_is_older_than_its_window) {
  TapFixture t;
  t.play(14400, [](int64_t) { return 0.5f; });
  AUD_CHECK_NEAR(t.levels().rms, 0.5, 1e-6);
  t.silence(7200);
  AUD_CHECK_NEAR(t.levels().rms, 0.5 / std::sqrt(2.0), 1e-6);
  t.silence(7200);
  AUD_CHECK(t.levels().rms == 0);
}

AUD_TEST(a_burst_between_two_reads_is_in_the_next_read) {
  TapFixture t;
  t.silence(2560);
  AUD_CHECK(t.levels().peak == 0);
  t.play(256, [](int64_t) { return -0.75f; });
  t.silence(2560);
  // The last block is silent: the older meter lost the burst.
  float peak = 1;
  float rms = 1;
  AUD_CHECK(aud_graph_tap_meter(t.f.graph, t.tap, 0, &peak, &rms) == AUD_OK);
  AUD_CHECK(peak == 0 && rms == 0);
  AUD_CHECK(t.levels().peak == 0.75f);
  // A read takes the peak.
  AUD_CHECK(t.levels().peak == 0);
  t.silence(256);
  AUD_CHECK(t.levels().peak == 0);
}

AUD_TEST(counts_the_samples_at_or_above_the_limit) {
  TapFixture t;
  const auto one = [](float value) {
    return [value](int64_t n) { return n % 256 == 100 ? value : 0.0f; };
  };
  t.play(256, one(0.999999f));
  AUD_CHECK(t.levels().clipped == 0);
  t.play(256, one(1.0f));
  AUD_CHECK(t.levels().clipped == 1);
  t.play(256, one(-1.5f));
  AUD_CHECK(t.levels().clipped == 2);
  // The count stays over ten seconds of silence, however often it is read.
  t.silence(480000);
  AUD_CHECK(t.levels().clipped == 2);
  AUD_CHECK(t.levels().clipped == 2);
  t.clear();
  t.silence(256);
  AUD_CHECK(t.levels().clipped == 0);
  // The limit is a parameter in dBFS.
  t.param(AUD_TAP_PARAM_LIMIT, -6);
  t.play(256, one(0.5f));
  AUD_CHECK(t.levels().clipped == 0);
  t.play(256, one(0.502f));
  AUD_CHECK(t.levels().clipped == 1);
  // A prepare forgets it, like everything the tap saw.
  aud_graph_stop(t.f.graph);
  AUD_CHECK(aud_graph_prepare(t.f.graph, 0, 0) == AUD_OK);
  const AudTapLevels levels = t.levels();
  AUD_CHECK(levels.clipped == 0 && levels.peak == 0 && levels.rms == 0 &&
            levels.held == 0);
}

AUD_TEST(the_held_peak_stays_and_then_falls) {
  // A burst of one block, read 1, 2 and 3 seconds after its last sample.
  // The levels depend on the samples, not on the blocks they come in.
  for (const uint32_t block : {64u, 256u, 1000u}) {
    TapFixture t(1, block);
    t.play(256, [](int64_t) { return 0.8f; });
    t.silence(48000);
    AUD_CHECK(t.levels().held == 0.8f);
    t.silence(48000);
    AUD_CHECK_NEAR(decibels(t.levels().held / 0.8), -10.0, 0.001);
    t.silence(48000);
    AUD_CHECK_NEAR(decibels(t.levels().held / 0.8), -30.0, 0.001);
    // A lower peak does not raise it, a higher one starts the hold again.
    t.play(256, [](int64_t) { return 0.01f; });
    AUD_CHECK(t.levels().held > 0.02f);
    t.play(256, [](int64_t) { return 0.1f; });
    t.silence(48000);
    AUD_CHECK(t.levels().held == 0.1f);
    t.silence(480000);
    AUD_CHECK(t.levels().held == 0);
  }
}

AUD_TEST(the_hold_time_is_a_parameter_and_a_clear_drops_the_held_peak) {
  TapFixture t;
  t.param(AUD_TAP_PARAM_HOLD, 0);
  t.play(256, [](int64_t) { return 1.0f; });
  t.silence(24000);
  AUD_CHECK_NEAR(decibels(t.levels().held), -10.0, 0.001);
  t.param(AUD_TAP_PARAM_HOLD, 10);
  t.play(256, [](int64_t) { return 1.0f; });
  t.silence(480000);
  AUD_CHECK(t.levels().held == 1.0f);
  t.clear();
  t.silence(256);
  AUD_CHECK(t.levels().held == 0);
  // Another message changes nothing.
  t.play(256, [](int64_t) { return 1.0f; });
  const AudMessage other{sizeof(AudMessage), 0, "/other", nullptr};
  AUD_CHECK(aud_graph_send_message(t.f.graph, t.tap, &other, nullptr, 0) ==
            AUD_OK);
  t.silence(256);
  AUD_CHECK(t.levels().held == 1.0f && t.levels().clipped == 256);
}

AUD_TEST(the_levels_are_the_same_for_every_block_size) {
  std::vector<AudTapLevels> all;
  for (const uint32_t block : {64u, 256u, 1000u}) {
    TapFixture t(1, block);
    t.param(AUD_TAP_PARAM_LIMIT, -3);
    t.play(30000, sine(997, 0.9));
    t.silence(1234);
    all.push_back(t.levels());
  }
  for (const AudTapLevels& levels : all) {
    AUD_CHECK(levels.peak == all[0].peak && levels.clipped > 0);
    AUD_CHECK(levels.clipped == all[0].clipped);
    AUD_CHECK_NEAR(levels.rms, all[0].rms, 1e-7);
    AUD_CHECK_NEAR(levels.held, all[0].held, 1e-7);
  }
}

AUD_TEST(sends_its_levels_at_the_interval) {
  // One second in blocks shorter and longer than 1/60 s, 800 frames: the
  // short ones meet the rate, a longer one sends once.
  for (const uint32_t block : {128u, 1024u}) {
    TapFixture t(2, block);
    t.play(48000, sine(1000, 0.5));
    AUD_CHECK(takeLevels(t).empty());  // off by default
    t.param(AUD_TAP_PARAM_INTERVAL, 1.0f / 60.0f);
    t.play(48000, sine(1000, 0.5));
    const std::vector<LevelsMessage> messages = takeLevels(t);
    const size_t perChannel = block == 128 ? 60 : 47;
    AUD_CHECK(messages.size() == 2 * perChannel);
    for (size_t i = 0; i < messages.size(); ++i) {
      const LevelsMessage& m = messages[i];
      AUD_CHECK(m.node == t.tap);
      AUD_CHECK(m.channel == static_cast<int32_t>(i % 2));
      AUD_CHECK_NEAR(m.peak, 0.5, 1e-4);
      AUD_CHECK_NEAR(m.rms, 0.5 / std::sqrt(2.0), 1e-4);
      AUD_CHECK_NEAR(m.held, 0.5, 1e-4);
      AUD_CHECK(m.clipped == 0);
    }
    // Off again.
    t.param(AUD_TAP_PARAM_INTERVAL, 0);
    t.play(48000, sine(1000, 0.5));
    AUD_CHECK(takeLevels(t).empty());
    AUD_CHECK(t.f.stats().realtime_violations == 0);
    AUD_CHECK(t.f.stats().messages_dropped == 0);
  }
}

AUD_TEST(a_shorter_interval_counts_as_a_sixtieth_of_a_second) {
  TapFixture t(1, 128);
  t.param(AUD_TAP_PARAM_INTERVAL, 0.001f);
  t.silence(48000);
  AUD_CHECK(takeLevels(t).size() == 60);
  t.param(AUD_TAP_PARAM_INTERVAL, 0.1f);
  t.silence(48000);
  AUD_CHECK(takeLevels(t).size() == 10);
}

AUD_TEST(messages_and_reads_do_not_take_peaks_from_each_other) {
  TapFixture t(1, 256);
  // What came before the sending starts is not in the first message.
  t.play(256, [](int64_t) { return 1.0f; });
  t.param(AUD_TAP_PARAM_INTERVAL, 0.1f);
  t.play(256, [](int64_t) { return 0.5f; });
  AUD_CHECK(t.levels().peak == 1.0f);
  t.silence(4800);
  const std::vector<LevelsMessage> messages = takeLevels(t);
  AUD_CHECK(messages.size() == 1 && messages[0].peak == 0.5f &&
            messages[0].held == 1.0f && messages[0].clipped == 256);
  t.play(256, [](int64_t) { return 0.25f; });
  t.silence(4800);
  AUD_CHECK(takeLevels(t).at(0).peak == 0.25f);
  AUD_CHECK(t.levels().peak == 0.25f);
}

AUD_TEST(refuses_levels_of_what_is_no_tap) {
  TapFixture t(2);
  const int32_t osc = t.f.node(AUD_GRAPH_OSCILLATOR_TYPE_ID);
  AudTapLevels out{};
  AUD_CHECK(aud_graph_tap_levels(t.f.graph, t.tap, 0, &out) ==
            AUD_ERROR_INVALID_ARGUMENT);  // a short struct
  out.struct_size = sizeof(AudTapLevels);
  AUD_CHECK(aud_graph_tap_levels(t.f.graph, t.tap, 1, &out) == AUD_OK);
  AUD_CHECK(aud_graph_tap_levels(t.f.graph, t.tap, 2, &out) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_tap_levels(t.f.graph, t.tap, 0, nullptr) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_tap_levels(t.f.graph, osc, 0, &out) ==
            AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_tap_levels(t.f.graph, 4711, 0, &out) ==
            AUD_ERROR_NOT_FOUND);
}

AUD_TEST(stress_loses_no_peak_while_another_thread_renders) {
  // Every 50th block carries a burst higher than the one before; the
  // reader takes the peaks as fast as it can and must see each of them.
  TapFixture t(1, 64);
  constexpr uint32_t kBursts = 60;
  std::atomic<uint32_t> burst{0};
  std::atomic<uint32_t> seen{0};
  std::atomic<bool> stop{false};
  std::thread stream([&] {
    uint32_t next = 1;
    while (!stop.load(std::memory_order_acquire)) {
      float level = 0;
      // The next burst waits until the reader has seen the last one.
      if (next <= kBursts && seen.load(std::memory_order_acquire) == next - 1) {
        level = static_cast<float>(next) / 64.0f;
        burst.store(next++, std::memory_order_release);
      }
      std::fill(t.f.in[0].begin(), t.f.in[0].end(), level);
      t.f.render(64);
    }
  });
  uint32_t wrong = 0;
  uint64_t reads = 0;
  while (seen.load(std::memory_order_relaxed) < kBursts && reads < 200000000) {
    const float peak = t.levels().peak;
    reads += 1;
    if (peak == 0) continue;
    const uint32_t expected = seen.load(std::memory_order_relaxed) + 1;
    if (peak != static_cast<float>(expected) / 64.0f) wrong += 1;
    seen.store(expected, std::memory_order_release);
  }
  stop.store(true, std::memory_order_release);
  stream.join();
  AUD_CHECK(wrong == 0);
  AUD_CHECK(seen.load() == kBursts);
  AUD_CHECK(t.f.stats().realtime_violations == 0);
}
