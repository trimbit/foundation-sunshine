/**
 * @file tests/unit/test_video_stepped_idle.cpp
 * @brief Unit tests for staged deep-idle video frame pacing (0.25 FPS).
 */
#include <chrono>
#include <gtest/gtest.h>

#include "src/video_stepped_idle.h"

TEST(MinFpsPacingTest, DefaultZeroUsesStagedRampDownToDeepIdle) {
  const auto pacing = video::compute_min_fps_pacing(0.0, 60);
  EXPECT_DOUBLE_EQ(pacing.target_fps, 60.0);
  EXPECT_NEAR(pacing.active_min_fps, 40.0, 1e-6);
  EXPECT_NEAR(pacing.active_timeout.count(), 25.0, 1e-6);
  EXPECT_NEAR(pacing.half_min_fps, 5.0, 1e-6);
  EXPECT_NEAR(pacing.half_timeout.count(), 200.0, 1e-6);
  EXPECT_NEAR(pacing.deep_idle_min_fps, 0.25, 1e-6);
  EXPECT_NEAR(pacing.deep_idle_timeout.count(), 4000.0, 1e-6);
}

TEST(MinFpsPacingTest, RespectsExplicitDeepIdleMinimumFps) {
  const auto pacing = video::compute_min_fps_pacing(10.0, 60);
  EXPECT_NEAR(pacing.active_min_fps, 40.0, 1e-6);
  EXPECT_NEAR(pacing.half_min_fps, 10.0, 1e-6);
  EXPECT_NEAR(pacing.deep_idle_min_fps, 10.0, 1e-6);
  EXPECT_NEAR(pacing.deep_idle_timeout.count(), 100.0, 1e-6);
}

TEST(MinFpsPacingTest, ClampsEqualOrHigherMinimumFpsWithJitterMargin) {
  const auto equal_pacing = video::compute_min_fps_pacing(60.0, 60);
  EXPECT_NEAR(equal_pacing.active_timeout.count(), 25.0, 1e-6);
  EXPECT_NEAR(equal_pacing.half_timeout.count(), 25.0, 1e-6);
  EXPECT_NEAR(equal_pacing.deep_idle_timeout.count(), 25.0, 1e-6);

  const auto higher_pacing = video::compute_min_fps_pacing(120.0, 60);
  EXPECT_NEAR(higher_pacing.deep_idle_timeout.count(), 25.0, 1e-6);
  EXPECT_NEAR(higher_pacing.deep_idle_min_fps, 40.0, 1e-6);
}

TEST(MinFpsPacingTest, SupportsFractionalFramerateX100AndZeroFallback) {
  const auto ntsc = video::compute_min_fps_pacing(0.0, 60, 5994);
  EXPECT_NEAR(ntsc.target_fps, 59.94, 1e-6);
  EXPECT_NEAR(ntsc.half_min_fps, 5.0, 1e-6);
  EXPECT_NEAR(ntsc.deep_idle_min_fps, 0.25, 1e-6);

  const auto fallback = video::compute_min_fps_pacing(0.0, 0, 0);
  EXPECT_DOUBLE_EQ(fallback.target_fps, 60.0);
  EXPECT_NEAR(fallback.half_min_fps, 5.0, 1e-6);
  EXPECT_NEAR(fallback.deep_idle_min_fps, 0.25, 1e-6);
}

TEST(DuplicateFramePacerTest, RealSixtyHzWithJitterNeverTriggersDuplicate) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(60.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };

  auto t = steady_clock::time_point {};
  const double intervals_ms[] = { 16.7, 18.8, 14.9, 19.2, 15.1, 17.6, 16.2, 18.4 };
  pacer.on_frame_encoded(t, true);

  for (double gap_ms : intervals_ms) {
    const auto after_encode = t + microseconds(2000);
    const auto wait_ms = pacer.next_wait_timeout(after_encode).count();
    EXPECT_GT(wait_ms, gap_ms - 2.0);

    t += duration_cast<steady_clock::duration>(duration<double, std::milli>(gap_ms));
    pacer.on_frame_encoded(t, true);
  }
}

TEST(DuplicateFramePacerTest, LeakyBucketCapsAverageFpsWhenRealFrameFollowsDuplicate) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(60.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };

  auto now = steady_clock::time_point {};
  pacer.on_frame_encoded(now, true);
  int total_frames = 1;
  auto next_real = now + milliseconds(26);

  const auto end_time = now + seconds(2);
  while (now < end_time) {
    const auto wait = duration_cast<steady_clock::duration>(pacer.next_wait_timeout(now));
    const auto dup_time = now + wait;
    bool is_real = false;
    if (next_real <= dup_time) {
      now = next_real;
      next_real += milliseconds(26);
      is_real = true;
    }
    else {
      now = dup_time;
    }
    pacer.on_frame_encoded(now, is_real);
    ++total_frames;
  }

  const double avg_fps = static_cast<double>(total_frames - 1) / 2.0;
  EXPECT_LE(avg_fps, 60.5);
  EXPECT_GE(avg_fps, 38.0);
}

TEST(DuplicateFramePacerTest, StagedIdleRampsDownAndRequiresBurstToWakeActiveDuplicates) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(0.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };

  const auto t0 = steady_clock::time_point {};
  pacer.on_frame_encoded(t0, true);

  // Stage 1 (0-2s idle): stays responsive at ~40fps (25ms timeout)
  EXPECT_NEAR(pacer.next_wait_timeout(t0).count(), 25.0, 0.2);

  // Simulate duplicate at 2.1s idle -> Stage 2 (5fps, 200ms)
  const auto t_stage2 = t0 + milliseconds(2100);
  pacer.on_frame_encoded(t_stage2, false);
  EXPECT_NEAR(pacer.next_wait_timeout(t_stage2).count(), 200.0, 0.2);

  // Simulate duplicate at 10.1s idle -> Stage 3 (deep idle = 0.25fps, 4000ms)
  const auto t_stage3 = t0 + milliseconds(10100);
  pacer.on_frame_encoded(t_stage3, false);
  EXPECT_NEAR(pacer.next_wait_timeout(t_stage3).count(), 4000.0, 0.5);

  // Effective helper respects input boost, minimum_fps_target, and VRR 500ms keepalive
  const std::chrono::duration<double, std::milli> base_ms { 33.33 };
  EXPECT_NEAR(video::effective_stepped_idle_wait_time(pacer, t_stage3, base_ms, false, 0, false).count(), 4000.0, 0.5);
  EXPECT_NEAR(video::effective_stepped_idle_wait_time(pacer, t_stage3, base_ms, false, 0, true).count(), 500.0, 0.1);
  EXPECT_NEAR(video::effective_stepped_idle_wait_time(pacer, t_stage3, base_ms, true, 0, false).count(), 33.33, 0.01);
  EXPECT_NEAR(video::effective_stepped_idle_wait_time(pacer, t_stage3, base_ms, false, 30, false).count(), 33.33, 0.01);

  // A single sporadic real frame (e.g. blinking cursor) does NOT wake duplicate pacing back to 40fps.
  const auto t_blink = t0 + milliseconds(10500);
  pacer.on_frame_encoded(t_blink, true);
  EXPECT_NEAR(pacer.next_wait_timeout(t_blink).count(), 4000.0, 0.5);

  // Sustained motion burst (3 real frames within 250ms) wakes immediately back to Stage 1 (25ms).
  pacer.on_frame_encoded(t_blink + milliseconds(17), true);
  EXPECT_NEAR(pacer.next_wait_timeout(t_blink + milliseconds(17)).count(), 4000.0, 0.5);
  const auto t_wake = t_blink + milliseconds(34);
  pacer.on_frame_encoded(t_wake, true);
  EXPECT_NEAR(pacer.next_wait_timeout(t_wake).count(), 25.0, 0.2);
}

TEST(DuplicateFramePacerTest, SporadicBlinkingCursorStillEntersDeepIdle) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(0.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };

  const auto t0 = steady_clock::time_point {};
  pacer.on_frame_encoded(t0, true);

  for (int i = 1; i <= 24; ++i) {
    const auto t = t0 + milliseconds(i * 500);
    pacer.on_frame_encoded(t, true);
  }

  const auto t_end = t0 + seconds(12);
  EXPECT_NEAR(pacer.next_wait_timeout(t_end).count(), 4000.0, 0.5);
}

TEST(DuplicateFramePacerTest, VrrModeRespects500msKeepaliveDuringDeepIdle) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(0.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };

  const auto t0 = steady_clock::time_point {};
  pacer.on_frame_encoded(t0, true);
  const auto t_stage2 = t0 + milliseconds(2100);
  pacer.on_frame_encoded(t_stage2, false);

  const std::chrono::duration<double, std::milli> base_ms { 16.67 };
  // Stage 2 (200ms) is under 500ms VRR keepalive, so VRR still allows 200ms wait.
  EXPECT_NEAR(video::effective_stepped_idle_wait_time(pacer, t_stage2, base_ms, false, 0, true).count(), 200.0, 0.5);

  const auto t_stage3 = t0 + milliseconds(10100);
  pacer.on_frame_encoded(t_stage3, false);
  // Stage 3 (4000ms) must be capped at video::vrr_idle_keepalive (500ms) when VRR is enabled.
  EXPECT_NEAR(
    video::effective_stepped_idle_wait_time(pacer, t_stage3, base_ms, false, 0, true).count(),
    static_cast<double>(video::vrr_idle_keepalive.count()),
    0.1);
}

TEST(DuplicateFramePacerTest, HighRateSmallDirtySpinnerThrottlesWhenInputIdleAndWakesInstantly) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(0.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };

  const auto t0 = steady_clock::time_point {};
  pacer.on_frame_encoded(t0, true, true);

  int encoded_stage1 = 0;
  int encoded_stage2 = 0;
  for (int ms = 16; ms <= 15000; ms += 16) {
    const auto now = t0 + milliseconds(ms);
    constexpr float spinner_dirty = 0.0005f;
    if (!pacer.should_throttle_real_frame(now, spinner_dirty, false)) {
      const bool counts = !pacer.is_micro_update_frame(spinner_dirty, false);
      pacer.on_frame_encoded(now, true, counts);
      if (ms > 2000 && ms <= 10000) {
        ++encoded_stage1;
      }
      else if (ms > 10000) {
        ++encoded_stage2;
      }
    }
  }

  EXPECT_LE(encoded_stage1, 45);
  EXPECT_GE(encoded_stage1, 35);
  EXPECT_LE(encoded_stage2, 3);

  const auto t_idle = t0 + milliseconds(15016);
  EXPECT_FALSE(pacer.should_throttle_real_frame(t_idle, 0.25f, false));
  EXPECT_FALSE(pacer.should_throttle_real_frame(t_idle, 0.0005f, true));
}

TEST(DuplicateFramePacerTest, FullSurfaceTinyPframeSpinnerThrottlesAndWakesOnLargePframe) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(0.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };
  const auto threshold = video::compute_micro_pframe_byte_threshold(1422, 830, 4000, 60.0);
  EXPECT_GE(threshold, 512u);
  EXPECT_LE(threshold, 1000u);

  const auto t0 = steady_clock::time_point {};
  pacer.on_frame_encoded(t0, true, true);

  int encoded_stage2 = 0;
  for (int ms = 16; ms <= 15000; ms += 16) {
    const auto now = t0 + milliseconds(ms);
    if (!pacer.should_throttle_real_frame(now, 1.0f, false)) {
      const bool counts = !pacer.is_micro_update_frame(1.0f, false);
      pacer.on_frame_encoded(now, true, counts);
      pacer.on_encoded_pframe_size(now, 350, threshold, false, false);
      if (ms > 10500) {
        ++encoded_stage2;
      }
    }
  }

  EXPECT_TRUE(pacer.is_bitstream_micro_idle());
  // 4.5s at Stage 2 250ms (4 FPS) probe cadence -> ~18 frames (vs ~270 unthrottled at 60Hz).
  EXPECT_LE(encoded_stage2, 22);
  EXPECT_GE(encoded_stage2, 14);

  const auto t_big = t0 + milliseconds(16000);
  pacer.on_encoded_pframe_size(t_big, 12000, threshold, false, false);
  EXPECT_FALSE(pacer.is_bitstream_micro_idle());
  EXPECT_FALSE(pacer.should_throttle_real_frame(t_big + milliseconds(16), 1.0f, false));
}

TEST(DuplicateFramePacerTest, HighRefreshLowBitrateThresholdCoversMicroMotion) {
  const auto threshold_1080p_60hz_30m = video::compute_micro_pframe_byte_threshold(1920, 1080, 30000, 60.0);
  EXPECT_GE(threshold_1080p_60hz_30m, 700u);
  EXPECT_LE(threshold_1080p_60hz_30m, 900u);

  const auto threshold_1440p_144hz_5m = video::compute_micro_pframe_byte_threshold(2560, 1440, 5000, 144.0);
  EXPECT_EQ(threshold_1440p_144hz_5m, 1200u);

  const auto threshold_4k_120hz_150m = video::compute_micro_pframe_byte_threshold(3840, 2160, 150000, 120.0);
  EXPECT_EQ(threshold_4k_120hz_150m, 1200u);

  const auto threshold_1440p_144hz_1m = video::compute_micro_pframe_byte_threshold(2560, 1440, 1000, 144.0);
  EXPECT_EQ(threshold_1440p_144hz_1m, 512u);
}

TEST(DuplicateFramePacerTest, BitstreamMicroIdleHysteresisAvoidsBounceAndWakesOnLargeFrame) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(0.0, 144);
  video::duplicate_frame_pacer_t pacer { pacing };
  const auto threshold = video::compute_micro_pframe_byte_threshold(2560, 1440, 5000, 144.0);

  const auto t0 = steady_clock::time_point {};
  pacer.on_frame_encoded(t0, true, true);

  // Brief 80ms burst of small P-frames must NOT latch micro-idle (500ms confirm hold).
  for (int i = 1; i <= 8; ++i) {
    const auto now = t0 + milliseconds(i * 10);
    pacer.on_frame_encoded(now, true, !pacer.is_micro_update_frame(1.0f, false));
    pacer.on_encoded_pframe_size(now, 800, threshold, false, false);
  }
  EXPECT_FALSE(pacer.is_bitstream_micro_idle());

  // Sustained >=500ms of tiny P-frames confirms bitstream micro-idle.
  for (int ms = 100; ms <= 600; ms += 50) {
    const auto now = t0 + milliseconds(ms);
    pacer.on_frame_encoded(now, true, !pacer.is_micro_update_frame(1.0f, false));
    pacer.on_encoded_pframe_size(now, 800, threshold, false, false);
  }
  EXPECT_TRUE(pacer.is_bitstream_micro_idle());

  // 1.25x threshold stays in micro-idle (within 1.5x wake hysteresis).
  const auto t_probe = t0 + milliseconds(12000);
  pacer.on_frame_encoded(t_probe, true, false);
  pacer.on_encoded_pframe_size(t_probe, threshold + threshold / 4, threshold, false, false);
  EXPECT_TRUE(pacer.is_bitstream_micro_idle());
  EXPECT_TRUE(pacer.should_throttle_real_frame(t_probe + milliseconds(50), 1.0f, false));

  // Exceeding 1.5x threshold wakes immediately.
  const auto t_wake = t_probe + milliseconds(1000);
  pacer.on_frame_encoded(t_wake, true, false);
  pacer.on_encoded_pframe_size(t_wake, threshold + threshold / 2 + 100, threshold, false, false);
  EXPECT_FALSE(pacer.is_bitstream_micro_idle());
  EXPECT_FALSE(pacer.should_throttle_real_frame(t_wake + milliseconds(10), 1.0f, false));
}

TEST(DuplicateFramePacerTest, DarkCinemaOpeningAndSmooth4kDoNotTriggerMicroIdle) {
  using namespace std::chrono;
  // 1080p60 dark cinema opening (~0.5-0.6 Mbps HEVC VBR -> ~1050-1250 B/frame) must never throttle.
  const auto pacing60 = video::compute_min_fps_pacing(0.0, 60);
  video::duplicate_frame_pacer_t pacer60 { pacing60 };
  const auto thresh1080 = video::compute_micro_pframe_byte_threshold(1920, 1080, 30000, 60.0);
  const auto t0 = steady_clock::time_point {};
  pacer60.on_frame_encoded(t0, true, true);
  for (int i = 1; i <= 120; ++i) {
    const auto now = t0 + milliseconds(i * 16);
    pacer60.on_frame_encoded(now, true, true);
    pacer60.on_encoded_pframe_size(now, 1050, thresh1080, false, false);
  }
  EXPECT_FALSE(pacer60.is_bitstream_micro_idle());
  EXPECT_FALSE(pacer60.should_throttle_real_frame(t0 + milliseconds(2500), -1.0f, false));

  // 4K120 smooth animation (~2.4 Mbps HEVC VBR -> ~2500 B/frame) must never throttle.
  const auto pacing120 = video::compute_min_fps_pacing(0.0, 120);
  video::duplicate_frame_pacer_t pacer120 { pacing120 };
  const auto thresh4k = video::compute_micro_pframe_byte_threshold(3840, 2160, 150000, 120.0);
  pacer120.on_frame_encoded(t0, true, true);
  for (int i = 1; i <= 240; ++i) {
    const auto now = t0 + milliseconds(i * 8);
    pacer120.on_frame_encoded(now, true, true);
    pacer120.on_encoded_pframe_size(now, 2500, thresh4k, false, false);
  }
  EXPECT_FALSE(pacer120.is_bitstream_micro_idle());
  EXPECT_FALSE(pacer120.should_throttle_real_frame(t0 + milliseconds(2500), -1.0f, false));
}

TEST(DuplicateFramePacerTest, SessionFpsCapThrottlesAndClearsCleanly) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(0.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };

  const auto t0 = steady_clock::time_point {};
  pacer.on_frame_encoded(t0, true, true);

  EXPECT_FALSE(pacer.has_fps_cap());
  EXPECT_DOUBLE_EQ(pacer.fps_cap(), 0.0);
  EXPECT_FALSE(pacer.should_throttle_by_fps_cap(t0 + milliseconds(5)));

  pacer.set_fps_cap(10.0);
  EXPECT_TRUE(pacer.has_fps_cap());
  EXPECT_DOUBLE_EQ(pacer.fps_cap(), 10.0);
  EXPECT_TRUE(pacer.should_throttle_by_fps_cap(t0 + milliseconds(16)));
  EXPECT_TRUE(pacer.should_throttle_by_fps_cap(t0 + milliseconds(99)));
  EXPECT_FALSE(pacer.should_throttle_by_fps_cap(t0 + milliseconds(100)));

  const std::chrono::duration<double, std::milli> base_ms { 16.67 };
  EXPECT_NEAR(
    video::effective_stepped_idle_wait_time(pacer, t0 + milliseconds(40), base_ms, true, 30, true, false, false).count(),
    60.0,
    1.0);
  EXPECT_NEAR(
    video::effective_stepped_idle_wait_time(pacer, t0 + milliseconds(40), base_ms, false, 0, false, true, true).count(),
    60.0,
    1.0);

  pacer.set_fps_cap(60.0);
  EXPECT_FALSE(pacer.has_fps_cap());

  pacer.set_fps_cap(5.0);
  pacer.set_fps_cap(0.0);
  EXPECT_FALSE(pacer.has_fps_cap());
  EXPECT_DOUBLE_EQ(
    video::effective_stepped_idle_wait_time(pacer, t0 + milliseconds(50), base_ms, false, 0, false, true, true).count(),
    0.0);
}

TEST(DuplicateFramePacerTest, FpsCapBitrateScalingCapsHighBitratesAndRestoresWhenUncapped) {
  EXPECT_EQ(video::compute_fps_cap_bitrate_kbps(5000, 0.0, 60.0), 5000);
  EXPECT_EQ(video::compute_fps_cap_bitrate_kbps(5000, 60.0, 60.0), 5000);
  EXPECT_EQ(video::compute_fps_cap_bitrate_kbps(5000, 1.0, 60.0), 64);
  EXPECT_EQ(video::compute_fps_cap_bitrate_kbps(60000, 1.0, 60.0), 64);
  EXPECT_EQ(video::compute_fps_cap_bitrate_kbps(60000, 5.0, 60.0), 320);
  EXPECT_EQ(video::compute_fps_cap_bitrate_kbps(60000, 10.0, 60.0), 640);
  EXPECT_EQ(video::compute_fps_cap_bitrate_kbps(5000, 1.0, 144.0), 50);
  EXPECT_EQ(video::compute_fps_cap_bitrate_kbps(2000, 10.0, 60.0), 333);
}

TEST(DuplicateFramePacerTest, DeepIdleSilenceClearsBitstreamMicroIdleForInstantWakeup) {
  using namespace std::chrono;
  const auto pacing = video::compute_min_fps_pacing(0.0, 60);
  video::duplicate_frame_pacer_t pacer { pacing };
  const auto threshold = video::compute_micro_pframe_byte_threshold(1920, 1080, 15000, 60.0);

  const auto t0 = steady_clock::time_point {};
  pacer.on_frame_encoded(t0, true, true);

  // Enter bitstream micro-idle via sustained small P-frames (e.g. uniform pan or spinner).
  for (int ms = 16; ms <= 600; ms += 16) {
    const auto now = t0 + milliseconds(ms);
    if (!pacer.should_throttle_real_frame(now, -1.0f, false)) {
      pacer.on_frame_encoded(now, true, !pacer.is_micro_update_frame(-1.0f, false));
      pacer.on_encoded_pframe_size(now, 450, threshold, false, false);
    }
  }
  ASSERT_TRUE(pacer.is_bitstream_micro_idle());

  // Display goes truly silent -> duplicate keepalive fires; bitstream micro-idle must clear
  // while deep-idle duplicate pacing (0.25 FPS) remains intact.
  const auto t_dup = t0 + milliseconds(12000);
  pacer.on_frame_encoded(t_dup, false, false);
  EXPECT_FALSE(pacer.is_bitstream_micro_idle());
  EXPECT_NEAR(pacer.next_wait_timeout(t_dup).count(), 4000.0, 0.5);

  // Real motion resumes just 100ms after the last duplicate keepalive: must NOT stall behind
  // micro_motion_probe_max (1000ms).
  const auto t_wake = t_dup + milliseconds(100);
  EXPECT_FALSE(pacer.should_throttle_real_frame(t_wake, -1.0f, false));
  pacer.on_frame_encoded(t_wake, true, true);
  pacer.on_frame_encoded(t_wake + milliseconds(17), true, true);
  pacer.on_frame_encoded(t_wake + milliseconds(34), true, true);
  EXPECT_NEAR(pacer.next_wait_timeout(t_wake + milliseconds(34)).count(), 25.0, 0.2);
}
