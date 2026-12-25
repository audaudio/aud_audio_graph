// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of aud.graph.pan: a sweep follows the formula of its law
// frame by frame, for a mono and a stereo input and every block size, and
// steps no further than the ramp takes it.

#include <algorithm>
#include <cmath>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_test.hpp"

using namespace aud_test_fixture;

namespace {

constexpr double kPi = 3.141592653589793;
constexpr uint32_t kSweep = 2400;  // 50 ms

// Both sides of a sweep of `input` from left to right that begins at frame
// 0 and rests from kSweep on.
std::vector<std::vector<float>> sweep(const std::vector<float>& input,
                                      uint32_t channels, uint32_t block) {
  Fixture f(channels, 2, 1024);
  const uint32_t two = 2;
  const AudNodeConfig config{
      sizeof(AudNodeConfig), 1, &channels, 1, &two, 0, 0};
  const int32_t pan = f.node(AUD_GRAPH_PAN_TYPE_ID, &config);
  aud_graph_set_param(f.graph, pan, AUD_PAN_PARAM_PAN, -1, 0);
  f.commit([&] {
    f.connect(AUD_GRAPH_NODE, pan);
    f.connect(pan, AUD_GRAPH_NODE);
  });
  aud_graph_start(f.graph);
  const AudEvent move = aud_event_param(AUD_PAN_PARAM_PAN, 1, kSweep, 0);
  AUD_CHECK(aud_graph_send_event(f.graph, pan, &move, nullptr, 0) == AUD_OK);
  std::vector<std::vector<float>> out(2);
  for (size_t done = 0; done < input.size();) {
    const uint32_t n =
        static_cast<uint32_t>(std::min<size_t>(block, input.size() - done));
    for (uint32_t c = 0; c < channels; ++c) {
      std::copy_n(input.begin() + static_cast<std::ptrdiff_t>(done), n,
                  f.in[c].begin());
    }
    AUD_CHECK(f.render(n) == AUD_OK);
    for (uint32_t c = 0; c < 2; ++c) {
      out[c].insert(out[c].end(), f.out[c].begin(), f.out[c].begin() + n);
    }
    done += n;
  }
  AUD_CHECK(f.stats().realtime_violations == 0);
  return out;
}

}  // namespace

AUD_TEST(a_pan_sweep_follows_its_law_frame_by_frame) {
  std::vector<float> input(4800);
  for (size_t i = 0; i < input.size(); ++i) {
    input[i] = 0.5f * static_cast<float>(std::sin(2 * kPi * 440 * i / kRate));
  }
  for (const uint32_t channels : {1u, 2u}) {
    for (const uint32_t block : {64u, 1000u}) {
      const std::vector<std::vector<float>> out = sweep(input, channels, block);
      double worst = 0;
      double step = 0;
      for (size_t i = 0; i < input.size(); ++i) {
        const double pan =
            std::min(1.0, -1.0 + 2.0 * static_cast<double>(i) / kSweep);
        double left = std::cos((pan + 1) * kPi / 4);
        double right = std::sin((pan + 1) * kPi / 4);
        if (channels == 2) {
          left = pan > 0 ? std::cos(pan * kPi / 2) : 1;
          right = pan < 0 ? std::cos(pan * kPi / 2) : 1;
        }
        worst = std::max({worst, std::fabs(out[0][i] - input[i] * left),
                          std::fabs(out[1][i] - input[i] * right)});
        if (i == 0) continue;
        for (uint32_t c = 0; c < 2; ++c) {
          step = std::max<double>(step, std::fabs(out[c][i] - out[c][i - 1]));
        }
      }
      AUD_CHECK_NEAR(worst, 0, 1e-6);
      // The slope of the sine and of the law, both at their steepest.
      const double sine = 0.5 * 2 * kPi * 440 / kRate;
      const double law = 0.5 * (channels == 1 ? kPi / 4 : kPi / 2) * 2 / kSweep;
      AUD_CHECK(step <= sine + law + 1e-6);
    }
  }
}
