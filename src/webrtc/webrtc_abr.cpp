/**
 * @file src/webrtc/webrtc_abr.cpp
 * @brief Implementation of WebRTC RTT-inflation + REMB ABR wrapper over Foundation Sunshine's streaming/abr.
 */
#include "webrtc_abr.h"

#include "src/streaming/abr.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace webrtc {
  namespace {

    constexpr double kLowLatencyRttModerateDeltaMs = 18.0;
    constexpr double kLowLatencyRttModerateRatio = 1.6;
    constexpr double kLowLatencyRttEmergencyDeltaMs = 60.0;
    constexpr double kLowLatencyRttEmergencyRatio = 2.8;
    constexpr double kLowLatencyEmergencyLossPct = 3.5;
    constexpr double kEmergencyDropFactor = 0.65;
    constexpr double kModerateDropFactor = 0.88;
    constexpr int kLowLatencyCooldownSec = 2;
    constexpr int kMinStepKbps = 250;

  }  // namespace

  abr_decision_t
  evaluate_rtt_and_remb(
    rtt_abr_state_t &state,
    double rtt_ms_raw,
    double packet_loss_raw,
    int current_bitrate_kbps,
    int min_bitrate_kbps,
    int max_bitrate_kbps,
    int remb_cap_kbps,
    int base_suggested_kbps,
    std::string_view base_reason,
    std::chrono::steady_clock::time_point now
  ) noexcept {
    if (max_bitrate_kbps <= 0 || current_bitrate_kbps <= 0) {
      return {};
    }
    const int min_kbps = std::clamp(min_bitrate_kbps, 1, max_bitrate_kbps);
    const int cur_kbps = std::clamp(current_bitrate_kbps, min_kbps, max_bitrate_kbps);
    const double loss = std::isfinite(packet_loss_raw) ? std::clamp(packet_loss_raw, 0.0, 100.0) : 0.0;
    const double rtt_ms = (std::isfinite(rtt_ms_raw) && rtt_ms_raw > 0.0) ? rtt_ms_raw : 0.0;

    bool rtt_emergency = false;
    bool rtt_moderate = false;
    bool rtt_elevated = false;

    if (rtt_ms > 0.0) {
      if (state.baseline_rtt_ms <= 0.0) {
        state.baseline_rtt_ms = rtt_ms;
      }
      else {
        const double rtt_delta = rtt_ms - state.baseline_rtt_ms;
        rtt_emergency = (rtt_delta >= kLowLatencyRttEmergencyDeltaMs) &&
                        (rtt_ms >= state.baseline_rtt_ms * kLowLatencyRttEmergencyRatio);
        rtt_moderate = (rtt_delta >= kLowLatencyRttModerateDeltaMs) &&
                       (rtt_ms >= state.baseline_rtt_ms * kLowLatencyRttModerateRatio);
        rtt_elevated = rtt_moderate ||
                       (rtt_delta >= kLowLatencyRttModerateDeltaMs * 0.6 &&
                        rtt_ms >= state.baseline_rtt_ms * 1.4);

        if (rtt_ms < state.baseline_rtt_ms) {
          state.baseline_rtt_ms = state.baseline_rtt_ms * 0.80 + rtt_ms * 0.20;
        }
        else if (!rtt_elevated) {
          state.baseline_rtt_ms = state.baseline_rtt_ms * 0.98 + rtt_ms * 0.02;
        }
      }

      if (rtt_moderate || rtt_emergency) {
        ++state.rtt_inflated_ticks;
      }
      else {
        state.rtt_inflated_ticks = 0;
      }
    }
    else {
      state.rtt_inflated_ticks = 0;
    }

    const bool cooldown_elapsed =
      (state.last_adjust_time == std::chrono::steady_clock::time_point {}) ||
      (now - state.last_adjust_time) >= std::chrono::seconds(kLowLatencyCooldownSec);

    const int effective_max = (remb_cap_kbps > 0) ?
                                std::clamp(remb_cap_kbps, min_kbps, max_bitrate_kbps) :
                                max_bitrate_kbps;

    int target = 0;
    std::string reason = "stable";

    if (loss > kLowLatencyEmergencyLossPct) {
      target = std::clamp(static_cast<int>(cur_kbps * kEmergencyDropFactor), min_kbps, max_bitrate_kbps);
      reason = "fallback: emergency_drop";
    }
    else if (rtt_emergency && state.rtt_inflated_ticks >= 2) {
      target = std::clamp(static_cast<int>(cur_kbps * kEmergencyDropFactor), min_kbps, max_bitrate_kbps);
      reason = "fallback: rtt_emergency_drop";
    }
    else if (rtt_moderate && state.rtt_inflated_ticks >= 2) {
      if (!cooldown_elapsed) {
        return { 0, "cooldown", rtt_elevated };
      }
      target = std::clamp(static_cast<int>(cur_kbps * kModerateDropFactor), min_kbps, max_bitrate_kbps);
      reason = "fallback: rtt_inflation";
    }
    else if (base_suggested_kbps > 0) {
      if (base_suggested_kbps > cur_kbps) {
        if (rtt_elevated) {
          return { 0, "rtt_hold", true };
        }
        if (cur_kbps >= effective_max) {
          return { 0, "remb_capped", rtt_elevated };
        }
        // Foundation's fallback probe_up uses +5%, which is < kMinStepKbps (250)
        // whenever cur_kbps < 5000 (e.g. 2000 -> 2100, 3415 -> 3585). Lift small
        // upward probes to at least kMinStepKbps (clamped to effective_max) so
        // low-bitrate sessions do not permanently deadlock below 5000 Kbps.
        const int min_probe_target = std::min(effective_max, cur_kbps + kMinStepKbps);
        target = std::clamp(std::max(base_suggested_kbps, min_probe_target), min_kbps, effective_max);
        reason = base_reason.empty() ? std::string("probe_up") : std::string(base_reason);
      }
      else {
        target = std::clamp(base_suggested_kbps, min_kbps, max_bitrate_kbps);
        reason = base_reason.empty() ? std::string("base_drop") : std::string(base_reason);
      }
    }

    if (target <= 0 || target == cur_kbps ||
        (std::abs(target - cur_kbps) < kMinStepKbps &&
         target != min_kbps &&
         target != max_bitrate_kbps &&
         target != effective_max)) {
      return { 0, "stable", rtt_elevated };
    }

    state.last_adjust_time = now;
    return { target, std::move(reason), rtt_elevated };
  }

  abr_session_t::abr_session_t(std::string client_key):
      client_key_(std::move(client_key)) {}

  abr_session_t::~abr_session_t() {
    if (!client_key_.empty()) {
      abr::cleanup(client_key_);
    }
  }

  void
  abr_session_t::configure(
    bool enable_abr,
    int min_kbps,
    int max_kbps,
    int initial_kbps,
    std::string app_name
  ) {
    std::lock_guard lg { mutex_ };
    enabled_ = enable_abr;
    min_kbps_ = std::max(500, min_kbps);
    max_kbps_ = std::max(min_kbps_, max_kbps);
    if (!app_name.empty()) {
      app_name_ = std::move(app_name);
    }

    if (!enabled_) {
      abr::disable(client_key_);
      return;
    }

    abr::config_t cfg;
    cfg.enabled = true;
    cfg.min_bitrate_kbps = min_kbps_;
    cfg.max_bitrate_kbps = max_kbps_;
    cfg.client_min_kbps = 0;
    cfg.client_max_kbps = max_kbps_;
    cfg.mode = abr::mode_e::LOW_LATENCY;
    abr::enable(client_key_, cfg, std::clamp(initial_kbps, min_kbps_, max_kbps_), app_name_);
  }

  void
  abr_session_t::note_manual_bitrate(
    int bitrate_kbps,
    int host_max_kbps,
    std::chrono::steady_clock::time_point now
  ) {
    if (bitrate_kbps <= 0) {
      return;
    }
    std::lock_guard lg { mutex_ };
    const int ceiling = (host_max_kbps > 0) ? std::min(bitrate_kbps, host_max_kbps) : bitrate_kbps;
    max_kbps_ = std::max(500, ceiling);
    min_kbps_ = std::min(2000, max_kbps_);
    rtt_state_.last_adjust_time = now;
    rtt_state_.last_reported_bitrate_kbps = max_kbps_;
    if (enabled_) {
      abr::config_t cfg;
      cfg.enabled = true;
      cfg.min_bitrate_kbps = min_kbps_;
      cfg.max_bitrate_kbps = max_kbps_;
      cfg.client_min_kbps = 0;
      cfg.client_max_kbps = max_kbps_;
      cfg.mode = abr::mode_e::LOW_LATENCY;
      abr::enable(client_key_, cfg, max_kbps_, app_name_);
    }
  }

  void
  abr_session_t::note_automatic_bitrate(
    int bitrate_kbps,
    std::chrono::steady_clock::time_point now
  ) {
    if (bitrate_kbps <= 0) {
      return;
    }
    std::lock_guard lg { mutex_ };
    rtt_state_.last_adjust_time = now;
    rtt_state_.last_reported_bitrate_kbps = std::clamp(bitrate_kbps, min_kbps_, max_kbps_);
  }

  int
  abr_session_t::max_bitrate_kbps() const {
    std::lock_guard lg { mutex_ };
    return max_kbps_;
  }

  abr_decision_t
  abr_session_t::on_feedback(
    double packet_loss_pct,
    double rtt_ms,
    double decode_fps,
    int current_bitrate_kbps,
    int max_bitrate_kbps,
    int remb_cap_kbps,
    std::chrono::steady_clock::time_point now
  ) {
    std::lock_guard lg { mutex_ };
    if (!enabled_) {
      return {};
    }

    const int eff_max = std::max(500, max_bitrate_kbps);
    const int eff_min = std::min(min_kbps_, eff_max);

    const auto base = abr::process_feedback(
      client_key_,
      abr::network_feedback_t {
        .packet_loss = packet_loss_pct,
        .rtt_ms = rtt_ms,
        .decode_fps = decode_fps,
        .dropped_frames = 0,
        .current_bitrate_kbps = current_bitrate_kbps,
      });

    return evaluate_rtt_and_remb(
      rtt_state_,
      rtt_ms,
      packet_loss_pct,
      current_bitrate_kbps,
      eff_min,
      eff_max,
      remb_cap_kbps,
      base.new_bitrate_kbps,
      base.reason,
      now);
  }

}  // namespace webrtc
