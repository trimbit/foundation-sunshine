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
#include <cstddef>
#include <deque>
#include <optional>

namespace video {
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

  class duplicate_frame_pacer_t {
  public:
    explicit duplicate_frame_pacer_t(min_fps_pacing_t pacing)
        : _pacing { pacing } {}

    [[nodiscard]] std::chrono::duration<double, std::milli>
    next_wait_timeout(std::chrono::steady_clock::time_point now) const {
      const auto stage_timeout = current_stage_timeout(now);
      if (!_last_frame_time) {
        return stage_timeout;
      }

      const auto duplicate_step = std::chrono::duration_cast<std::chrono::steady_clock::duration>(stage_timeout);
      auto deadline = *_last_frame_time + duplicate_step;
      if (_next_allowed_duplicate && *_next_allowed_duplicate > deadline) {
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
      bool is_real_frame = true
    ) {
      _last_frame_time = now;
      if (is_real_frame) {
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

    min_fps_pacing_t _pacing;
    std::optional<std::chrono::steady_clock::time_point> _last_frame_time;
    std::optional<std::chrono::steady_clock::time_point> _last_active_time;
    std::optional<std::chrono::steady_clock::time_point> _next_allowed_duplicate;
    std::deque<std::chrono::steady_clock::time_point> _recent_motion_frames;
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
    bool variable_refresh_rate = false
  ) {
    if (input_boost_active || minimum_fps_target > 0) {
      return base_effective_frame_time;
    }
    auto wait_time = std::max(base_effective_frame_time, pacer.next_wait_timeout(now));
    if (variable_refresh_rate) {
      const auto vrr_cap = std::max(
        base_effective_frame_time,
        std::chrono::duration<double, std::milli> { vrr_idle_keepalive });
      wait_time = std::min(wait_time, vrr_cap);
    }
    return wait_time;
  }
}  // namespace video
