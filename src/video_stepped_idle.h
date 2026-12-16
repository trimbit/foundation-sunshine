/**
 * @file src/video_stepped_idle.h
 * @brief Stepped deep-idle video frame pacing (down to 0.25 FPS) compatible with video_idle_policy.h.
 *
 * Header-only and free of host dependencies so it can be unit-tested independently.
 */
#pragma once

#include "video_idle_policy.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <deque>
#include <limits>
#include <optional>
#include <string_view>

namespace video {
  inline constexpr std::string_view kMailFpsCap = "fps_cap";
  struct min_fps_pacing_t {
    double target_fps;
    double active_min_fps;
    double half_min_fps;
    double deep_idle_min_fps;
    std::chrono::duration<double, std::milli> target_frametime;
    std::chrono::duration<double, std::milli> active_timeout;
    std::chrono::duration<double, std::milli> half_timeout;
    std::chrono::duration<double, std::milli> deep_idle_timeout;
    std::chrono::milliseconds stage1_hold { 2000 };
    std::chrono::milliseconds stage2_hold { 10000 };
    std::chrono::milliseconds active_burst_window { 250 };
    std::size_t active_burst_frames { 3 };
    std::chrono::milliseconds input_active_hold { 2000 };
    float micro_dirty_area_threshold { 0.02f };
    // Keep Stage 2 bitstream micro-idle probes at 4 FPS (250ms) instead of 1 FPS (1000ms):
    // still cuts 60-120Hz spinner/DWM-republish traffic by >93% (~16 kbps at 500B/frame) while
    // capping non-input wakeup latency at <=250ms (vs 700-1000ms freeze on display resume).
    std::chrono::milliseconds micro_motion_probe_max { 250 };
    std::chrono::milliseconds micro_pframe_confirm_hold { 500 };
  };

  /**
   * @brief Compute staged minimum-FPS pacing parameters for an encode session.
   *
   * Default (configured_min_fps == 0): ramps duplicate keepalive from active (~target/1.5 FPS)
   * down to <=5 FPS after 2s idle and 0.25 FPS (1 frame every 4s) after 10s deep idle.
   */
  [[nodiscard]] inline min_fps_pacing_t
  compute_min_fps_pacing(double configured_min_fps, int framerate, int framerateX100 = 0) {
    double target_fps = (framerateX100 > 0) ?
                          (static_cast<double>(framerateX100) / 100.0) :
                          static_cast<double>(framerate);
    if (target_fps <= 0.0) {
      target_fps = 60.0;
    }

    const double target_frametime_ms = 1000.0 / target_fps;
    const double active_timeout_ms = target_frametime_ms * 1.5;
    const double active_min_fps = 1000.0 / active_timeout_ms;

    const double requested_deep_fps = (configured_min_fps > 0.0) ?
                                        std::clamp(configured_min_fps, 0.1, target_fps) :
                                        std::min(0.25, target_fps);
    const double deep_idle_timeout_ms = std::max(1000.0 / requested_deep_fps, active_timeout_ms);
    const double deep_idle_min_fps = 1000.0 / deep_idle_timeout_ms;

    const double requested_half_fps = std::max(std::min(5.0, target_fps / 2.0), deep_idle_min_fps);
    const double half_timeout_ms = std::max(1000.0 / requested_half_fps, active_timeout_ms);
    const double half_min_fps = 1000.0 / half_timeout_ms;

    return min_fps_pacing_t {
      target_fps,
      active_min_fps,
      half_min_fps,
      deep_idle_min_fps,
      std::chrono::duration<double, std::milli> { target_frametime_ms },
      std::chrono::duration<double, std::milli> { active_timeout_ms },
      std::chrono::duration<double, std::milli> { half_timeout_ms },
      std::chrono::duration<double, std::milli> { deep_idle_timeout_ms },
    };
  }

  /**
   * @brief Compute the non-IDR P-frame byte ceiling for classifying micro-motion frames
   * (such as a small spinning indicator in a full-window-composited app) while user input is idle.
   */
  [[nodiscard]] inline std::size_t
  compute_micro_pframe_byte_threshold(int width, int height, int bitrate_kbps, double target_fps) noexcept {
    constexpr std::size_t kMinThresholdBytes = 512;
    // Cap the pixel-scaled ceiling at 1200 B: a tiny UI spinner on a static desktop stays a few
    // hundred bytes regardless of display resolution (static CTUs use skip blocks), whereas an
    // uncapped or overly generous ceiling (~1.25-5 KB, 2.5-10 KB wake) falsely traps real dark
    // HEVC/AV1 VBR cinema scenes and smooth 4K animations in 5 FPS micro-idle throttling.
    constexpr double kMaxPixelCapBytes = 1200.0;
    const double pixels = static_cast<double>(std::max(width, 1)) * static_cast<double>(std::max(height, 1));
    // ~0.0032 bits/pixel (~512B at 1422x830, ~829B at 1080p, 1200B cap at 1440p/4K) covers tiny
    // animated icons/spinners while staying below active dark-scene video/scrolling P-frames.
    const double pixel_cap = std::min(pixels * 0.0004, kMaxPixelCapBytes);

    double threshold = pixel_cap;
    if (bitrate_kbps > 0 && target_fps > 0.0) {
      // Clamp the reference framerate at 60 FPS so high-refresh sessions (120/144Hz) combined with
      // moderate/low bitrates (e.g. 5 Mbps at 1440p) do not shrink the micro-motion ceiling below
      // the inherent byte size of tiny UI spinners.
      const double reference_fps = std::min(target_fps, 60.0);
      const double frame_budget_bytes = (static_cast<double>(bitrate_kbps) * 125.0) / reference_fps;
      const double bitrate_cap = frame_budget_bytes * 0.20;
      threshold = std::min(threshold, bitrate_cap);
    }

    return std::max<std::size_t>(kMinThresholdBytes, static_cast<std::size_t>(std::max(0.0, threshold)));
  }

  /**
   * @brief Compute the temporary encoder bitrate ceiling while a per-session FPS cap is active.
   */
  [[nodiscard]] inline int
  compute_fps_cap_bitrate_kbps(int base_bitrate_kbps, double cap_fps, double target_fps) noexcept {
    if (base_bitrate_kbps <= 0 || !std::isfinite(cap_fps) || cap_fps <= 0.0 ||
        !std::isfinite(target_fps) || target_fps <= 0.0 || cap_fps >= target_fps) {
      return base_bitrate_kbps;
    }
    constexpr int kMinBackgroundBitrateKbps = 50;
    constexpr double kMaxKbpsPerFps = 64.0;
    const double scaled = static_cast<double>(base_bitrate_kbps) * (cap_fps / target_fps);
    const double per_fps_ceiling = cap_fps * kMaxKbpsPerFps;
    const int capped = static_cast<int>(std::lround(std::min(scaled, per_fps_ceiling)));
    return std::clamp(capped, std::min(kMinBackgroundBitrateKbps, base_bitrate_kbps), base_bitrate_kbps);
  }

  class duplicate_frame_pacer_t {
  public:
    explicit duplicate_frame_pacer_t(min_fps_pacing_t pacing)
        : _pacing { pacing } {}

    void
    set_fps_cap(double max_fps) noexcept {
      if (!std::isfinite(max_fps) || max_fps <= 0.0 || max_fps >= _pacing.target_fps) {
        _fps_cap_fps = 0.0;
        _fps_cap_interval.reset();
        return;
      }
      const double clamped = std::clamp(max_fps, 0.5, _pacing.target_fps);
      _fps_cap_fps = clamped;
      _fps_cap_interval = std::chrono::duration<double, std::milli> { 1000.0 / clamped };
    }

    void
    reset_after_fps_cap_cleared(std::chrono::steady_clock::time_point now) {
      _last_active_time = now;
      _recent_motion_frames.clear();
      _recent_motion_frames.push_back(now);
    }

    [[nodiscard]] double
    fps_cap() const noexcept {
      return _fps_cap_fps;
    }

    [[nodiscard]] bool
    has_fps_cap() const noexcept {
      return _fps_cap_interval.has_value();
    }

    [[nodiscard]] bool
    should_throttle_by_fps_cap(std::chrono::steady_clock::time_point now) const noexcept {
      if (!_fps_cap_interval || !_last_frame_time) {
        return false;
      }
      const auto elapsed = std::chrono::duration_cast<std::chrono::duration<double, std::milli>>(now - *_last_frame_time);
      return elapsed < *_fps_cap_interval;
    }

    [[nodiscard]] std::chrono::duration<double, std::milli>
    next_wait_timeout(
      std::chrono::steady_clock::time_point now,
      bool has_deferred_micro_frame = false,
      bool has_deferred_cap_frame = false
    ) const {
      auto stage_timeout = current_stage_timeout(now);
      if (has_deferred_micro_frame && _bitstream_micro_idle) {
        const std::chrono::duration<double, std::milli> probe_cap { _pacing.micro_motion_probe_max };
        stage_timeout = std::min(stage_timeout, probe_cap);
      }
      if (_fps_cap_interval) {
        stage_timeout = std::max(stage_timeout, *_fps_cap_interval);
        if (has_deferred_cap_frame) {
          stage_timeout = std::min(stage_timeout, *_fps_cap_interval);
        }
      }
      else if (has_deferred_cap_frame) {
        return std::chrono::duration<double, std::milli> { 0.0 };
      }
      if (!_last_frame_time) {
        return stage_timeout;
      }

      const auto duplicate_step = std::chrono::duration_cast<std::chrono::steady_clock::duration>(stage_timeout);
      auto deadline = *_last_frame_time + duplicate_step;
      if (!has_deferred_cap_frame && _next_allowed_duplicate && *_next_allowed_duplicate > deadline) {
        deadline = *_next_allowed_duplicate;
      }

      if (deadline <= now) {
        return std::chrono::duration<double, std::milli> { 0.0 };
      }

      return std::chrono::duration_cast<std::chrono::duration<double, std::milli>>(deadline - now);
    }

    void
    on_frame_encoded(
      std::chrono::steady_clock::time_point now,
      bool is_real_frame = true,
      bool counts_as_active_motion = true
    ) {
      _last_frame_time = now;
      if (!is_real_frame) {
        // A duplicate keepalive frame only fires when no real display updates arrived
        // during the entire wait window (so no continuous micro-spinner is running).
        // Clear bitstream micro-idle so the first genuine frame after true silence wakes
        // immediately instead of stalling behind micro_motion_probe_max (1000ms).
        _consecutive_small_pframes = 0;
        _small_pframe_streak_start.reset();
        _bitstream_micro_idle = false;
      }
      if (is_real_frame && counts_as_active_motion) {
        if (!_last_active_time) {
          _last_active_time = now;
          _recent_motion_frames.clear();
          _recent_motion_frames.push_back(now);
        }
        else {
          const std::size_t required = std::max<std::size_t>(_pacing.active_burst_frames, 1);
          _recent_motion_frames.push_back(now);
          while (_recent_motion_frames.size() > required) {
            _recent_motion_frames.pop_front();
          }
          if (required <= 1 ||
              (_recent_motion_frames.size() >= required &&
               (now - _recent_motion_frames.front()) <= _pacing.active_burst_window)) {
            _last_active_time = now;
          }
        }
      }

      const auto target_step = std::chrono::duration_cast<std::chrono::steady_clock::duration>(_pacing.target_frametime);
      const auto base = (_next_allowed_duplicate && *_next_allowed_duplicate > now) ? *_next_allowed_duplicate : now;
      const auto max_slot = now + target_step * 2;
      _next_allowed_duplicate = std::min(base + target_step, max_slot);
    }

    void
    on_encoded_pframe_size(
      std::chrono::steady_clock::time_point now,
      std::size_t bytes,
      std::size_t micro_threshold_bytes,
      bool input_active,
      bool dirty_was_micro
    ) {
      constexpr std::size_t kSmallPframeConfirmCount = 6;
      if (input_active || dirty_was_micro || micro_threshold_bytes == 0) {
        _consecutive_small_pframes = 0;
        _small_pframe_streak_start.reset();
        _bitstream_micro_idle = false;
        return;
      }

      // Once in bitstream micro-idle, probes run at 1-5 FPS so a stationary tiny spinner may
      // produce a slightly larger P-frame. Use a 1.5x wake ceiling for hysteresis without trapping
      // low-bitrate dark cinema openings or smooth animations at 5 FPS.
      const std::size_t half_threshold = micro_threshold_bytes / 2;
      const std::size_t wake_threshold_bytes = (micro_threshold_bytes <= (std::numeric_limits<std::size_t>::max() - half_threshold)) ?
                                                 (micro_threshold_bytes + half_threshold) :
                                                 std::numeric_limits<std::size_t>::max();
      const std::size_t effective_limit = _bitstream_micro_idle ? wake_threshold_bytes : micro_threshold_bytes;

      if (bytes <= effective_limit) {
        if (!_bitstream_micro_idle) {
          if (_consecutive_small_pframes == 0) {
            _small_pframe_streak_start = now;
          }
          ++_consecutive_small_pframes;
          // Require BOTH >=6 consecutive small P-frames AND a sustained duration (default 500ms)
          // so brief post-scene-cut QP dips or dark transitions at 60-144Hz never falsely latch
          // bitstream micro-idle during active streaming.
          const bool hold_satisfied =
            _pacing.micro_pframe_confirm_hold.count() <= 0 ||
            (_small_pframe_streak_start && (now - *_small_pframe_streak_start) >= _pacing.micro_pframe_confirm_hold);
          if (_consecutive_small_pframes >= kSmallPframeConfirmCount && hold_satisfied) {
            _bitstream_micro_idle = true;
          }
        }
      }
      else {
        const bool was_micro_idle = _bitstream_micro_idle;
        _consecutive_small_pframes = 0;
        _small_pframe_streak_start.reset();
        _bitstream_micro_idle = false;
        if (was_micro_idle) {
          _last_active_time = now;
          _recent_motion_frames.clear();
          _recent_motion_frames.push_back(now);
        }
      }
    }

    [[nodiscard]] bool
    is_micro_update_frame(float dirty_area_ratio, bool input_active) const noexcept {
      if (input_active) {
        return false;
      }
      if (dirty_area_ratio >= 0.0f && dirty_area_ratio <= _pacing.micro_dirty_area_threshold) {
        return true;
      }
      return _bitstream_micro_idle;
    }

    [[nodiscard]] bool
    should_throttle_real_frame(
      std::chrono::steady_clock::time_point now,
      float dirty_area_ratio,
      bool input_active
    ) const {
      if (input_active) {
        return false;
      }
      if (_pacing.deep_idle_timeout <= _pacing.active_timeout) {
        return false;
      }
      if (!is_micro_update_frame(dirty_area_ratio, input_active)) {
        return false;
      }

      const auto interval = micro_throttle_interval(now, dirty_area_ratio);
      if (interval <= _pacing.active_timeout) {
        return false;
      }
      if (!_last_frame_time) {
        return false;
      }

      const auto elapsed = std::chrono::duration_cast<std::chrono::duration<double, std::milli>>(now - *_last_frame_time);
      return elapsed < interval;
    }

    [[nodiscard]] bool
    is_bitstream_micro_idle() const noexcept {
      return _bitstream_micro_idle;
    }

  private:
    [[nodiscard]] std::chrono::duration<double, std::milli>
    current_stage_timeout(std::chrono::steady_clock::time_point now) const {
      if (!_last_active_time) {
        return _pacing.active_timeout;
      }
      const auto idle = now - *_last_active_time;
      if (idle >= _pacing.stage2_hold) {
        return _pacing.deep_idle_timeout;
      }
      if (idle >= _pacing.stage1_hold) {
        return _pacing.half_timeout;
      }
      return _pacing.active_timeout;
    }

    [[nodiscard]] std::chrono::duration<double, std::milli>
    micro_throttle_interval(
      std::chrono::steady_clock::time_point now,
      float dirty_area_ratio
    ) const {
      const auto stage_timeout = current_stage_timeout(now);
      const bool dirty_is_micro = (dirty_area_ratio >= 0.0f && dirty_area_ratio <= _pacing.micro_dirty_area_threshold);
      if (!dirty_is_micro && _bitstream_micro_idle) {
        const std::chrono::duration<double, std::milli> probe_cap { _pacing.micro_motion_probe_max };
        return std::min(stage_timeout, probe_cap);
      }
      return stage_timeout;
    }

    min_fps_pacing_t _pacing;
    std::optional<std::chrono::steady_clock::time_point> _last_frame_time;
    std::optional<std::chrono::steady_clock::time_point> _last_active_time;
    std::optional<std::chrono::steady_clock::time_point> _next_allowed_duplicate;
    std::deque<std::chrono::steady_clock::time_point> _recent_motion_frames;
    std::optional<std::chrono::steady_clock::time_point> _small_pframe_streak_start;
    std::size_t _consecutive_small_pframes { 0 };
    bool _bitstream_micro_idle { false };
    double _fps_cap_fps { 0.0 };
    std::optional<std::chrono::duration<double, std::milli>> _fps_cap_interval;
  };

  /**
   * @brief Combine base VRR/boost effective frame time with stepped deep-idle pacing
   *        while strictly preserving video_idle_policy.h's vrr_idle_keepalive (500ms) contract.
   */
  [[nodiscard]] inline std::chrono::duration<double, std::milli>
  effective_stepped_idle_wait_time(
    const duplicate_frame_pacer_t &pacer,
    std::chrono::steady_clock::time_point now,
    const std::chrono::duration<double, std::milli> &base_effective_frame_time,
    bool input_boost_active,
    int minimum_fps_target,
    bool variable_refresh_rate = false,
    bool has_deferred_micro_frame = false,
    bool has_deferred_cap_frame = false
  ) {
    if (pacer.has_fps_cap()) {
      return pacer.next_wait_timeout(now, has_deferred_micro_frame, has_deferred_cap_frame);
    }
    if (has_deferred_cap_frame) {
      return std::chrono::duration<double, std::milli> { 0.0 };
    }
    if (input_boost_active || minimum_fps_target > 0) {
      return base_effective_frame_time;
    }
    auto wait_time = std::max(base_effective_frame_time, pacer.next_wait_timeout(now, has_deferred_micro_frame));
    if (variable_refresh_rate) {
      const auto vrr_cap = std::max(
        base_effective_frame_time,
        std::chrono::duration<double, std::milli> { vrr_idle_keepalive });
      wait_time = std::min(wait_time, vrr_cap);
    }
    return wait_time;
  }
}  // namespace video
