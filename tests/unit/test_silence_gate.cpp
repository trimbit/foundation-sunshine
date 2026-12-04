/**
 * @file tests/unit/test_silence_gate.cpp
 * @brief Unit tests for FEC-aligned audio silence gating.
 */
#include <gtest/gtest.h>
#include <vector>

#include "src/audio_silence_gate.h"

TEST(AudioSilenceGateTest, ContinuousAudioNeverSuppresses) {
  audio::silence_gate_t gate { true, 10 };
  const std::vector<float> silent(960, 0.0f);
  for (int i = 0; i < 200; ++i) {
    EXPECT_TRUE(gate.should_send(silent));
  }
  EXPECT_FALSE(gate.suppressed());
}

TEST(AudioSilenceGateTest, RespectsInitialWarmupBeforeSuppressing) {
  audio::silence_gate_t gate { false, 10 };  // 1000ms warmup (100 frames) -> 4-packet FEC boundary (100)
  const std::vector<float> silent(960, 0.0f);

  int sent = 0;
  for (int i = 0; i < 150; ++i) {
    if (gate.should_send(silent)) {
      ++sent;
    }
  }

  EXPECT_EQ(sent, 100);
  EXPECT_EQ(sent % audio::silence_gate_t::fec_block_size, 0u);
  EXPECT_TRUE(gate.suppressed());
}

TEST(AudioSilenceGateTest, SuppressesAfterHangoverOnFecBlockBoundary) {
  audio::silence_gate_t gate { false, 10, audio::silence_gate_t::default_threshold, 500, 0 };  // 50 frames (500ms) hangover
  const std::vector<float> silent(960, 0.0f);

  int sent = 0;
  for (int i = 0; i < 100; ++i) {
    if (gate.should_send(silent)) {
      ++sent;
    }
  }

  // Must finish hangover (>50) and align to 4-packet audio FEC block boundary (52).
  EXPECT_EQ(sent, 52);
  EXPECT_EQ(sent % audio::silence_gate_t::fec_block_size, 0u);
  EXPECT_TRUE(gate.suppressed());
}

TEST(AudioSilenceGateTest, WakesImmediatelyOnNonSilentAudioAndReAlignsFec) {
  audio::silence_gate_t gate { false, 10 };
  const std::vector<float> silent(960, 0.0f);
  std::vector<float> active(960, 0.0f);
  active[123] = 0.05f;

  for (int i = 0; i < 120; ++i) {
    (void) gate.should_send(silent);
  }
  ASSERT_TRUE(gate.suppressed());

  EXPECT_TRUE(gate.should_send(active));
  EXPECT_FALSE(gate.suppressed());

  // Following silence must run full hangover and stop on FEC boundary (1 active + 51 silent = 52)
  int sent_after_wake = 1;
  for (int i = 0; i < 80; ++i) {
    if (gate.should_send(silent)) {
      ++sent_after_wake;
    }
  }
  EXPECT_EQ(sent_after_wake, 52);
  EXPECT_EQ(sent_after_wake % audio::silence_gate_t::fec_block_size, 0u);
  EXPECT_TRUE(gate.suppressed());
}
