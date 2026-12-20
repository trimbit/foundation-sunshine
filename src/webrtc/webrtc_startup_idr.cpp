#include "webrtc_startup_idr.h"

namespace webrtc {
  startup_idr_action_t startup_idr_reinforcer_t::on_video_open() {
    video_open_ = true;
    if (phase_ != phase_e::waiting_ready || !stream_started_ || first_idr_seen_) {
      return {};
    }
    phase_ = phase_e::pre_idr;
    ++generation_;
    return {
      .request_idr_now = false,
      .cancel_timers = false,
      .schedule_delays = {pre_idr_nudge_delay_, pre_idr_nudge_delay_ * kWebRtcStartupPreIdrSecondNudgeMultiplier},
    };
  }

  startup_idr_action_t startup_idr_reinforcer_t::on_stream_started() {
    stream_started_ = true;
    if (phase_ == phase_e::confirmed || phase_ == phase_e::closed || !video_open_ || first_idr_seen_) {
      return {};
    }
    startup_idr_action_t action {};
    action.request_idr_now = true;
    if (phase_ == phase_e::waiting_ready) {
      phase_ = phase_e::pre_idr;
      ++generation_;
      action.schedule_delays = {pre_idr_nudge_delay_, pre_idr_nudge_delay_ * kWebRtcStartupPreIdrSecondNudgeMultiplier};
    }
    return action;
  }

  startup_idr_action_t startup_idr_reinforcer_t::on_first_idr_sent() {
    if (first_idr_seen_) {
      return {};
    }
    first_idr_seen_ = true;
    const bool had_pre = (phase_ == phase_e::pre_idr);
    if (phase_ == phase_e::confirmed || phase_ == phase_e::closed || phase_ == phase_e::post_idr) {
      return {.request_idr_now = false, .cancel_timers = had_pre, .schedule_delays = {}};
    }
    phase_ = phase_e::post_idr;
    ++generation_;
    return {
      .request_idr_now = false,
      .cancel_timers = true,
      .schedule_delays = {post_idr_delay_1_, post_idr_delay_2_},
    };
  }

  startup_idr_action_t startup_idr_reinforcer_t::on_timer_fired(std::uint64_t generation) {
    if ((phase_ != phase_e::pre_idr && phase_ != phase_e::post_idr) || !video_open_ || generation != generation_) {
      return {};
    }
    ++dispatched_;
    return {.request_idr_now = true, .cancel_timers = false, .schedule_delays = {}};
  }

  startup_idr_action_t startup_idr_reinforcer_t::on_client_confirmed() {
    if (phase_ == phase_e::confirmed || phase_ == phase_e::closed) {
      return {};
    }
    phase_ = phase_e::confirmed;
    ++generation_;
    return {.request_idr_now = false, .cancel_timers = true, .schedule_delays = {}};
  }

  startup_idr_action_t startup_idr_reinforcer_t::on_close() {
    phase_ = phase_e::closed;
    ++generation_;
    return {.request_idr_now = false, .cancel_timers = true, .schedule_delays = {}};
  }
}  // namespace webrtc
