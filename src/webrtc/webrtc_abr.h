/**
 * @file src/webrtc/webrtc_abr.h
 * @brief Low-latency RTT-inflation and REMB-aware ABR layer delegating to Foundation Sunshine's streaming::abr.
 */
#pragma once

#include <chrono>
#include <mutex>
#include <string>
#include <string_view>

namespace webrtc {

  struct rtt_abr_state_t {
    double baseline_rtt_ms = 0.0;
    int rtt_inflated_ticks = 0;
    int last_reported_bitrate_kbps = 0;
    std::chrono::steady_clock::time_point last_adjust_time {};
  };

  struct abr_decision_t {
    int new_bitrate_kbps = 0;
    std::string reason = "stable";
    bool rtt_elevated = false;
  };

  /**
   * @brief Combine base ABR (loss/AI from streaming/abr) with low-latency RTT inflation and REMB caps.
   */
  abr_decision_t
  evaluate_rtt_and_remb(
    rtt_abr_state_t &state,
    double rtt_ms,
    double packet_loss_pct,
    int current_bitrate_kbps,
    int min_bitrate_kbps,
    int max_bitrate_kbps,
    int remb_cap_kbps,
    int base_suggested_kbps,
    std::string_view base_reason,
    std::chrono::steady_clock::time_point now
  ) noexcept;

  /**
   * @brief Per-WebRTC-session ABR coordinator wrapping `abr::` plus RTT/REMB guardrails.
   */
  class abr_session_t {
  public:
    explicit abr_session_t(std::string client_key);
    ~abr_session_t();

    abr_session_t(const abr_session_t &) = delete;
    abr_session_t &operator=(const abr_session_t &) = delete;

    void
    configure(bool enable_abr, int min_kbps, int max_kbps, int initial_kbps, std::string app_name);

    void
    note_manual_bitrate(int bitrate_kbps, int host_max_kbps, std::chrono::steady_clock::time_point now);

    void
    note_automatic_bitrate(int bitrate_kbps, std::chrono::steady_clock::time_point now);

    [[nodiscard]] int
    max_bitrate_kbps() const;

    abr_decision_t
    on_feedback(
      double packet_loss_pct,
      double rtt_ms,
      double decode_fps,
      int current_bitrate_kbps,
      int max_bitrate_kbps,
      int remb_cap_kbps,
      std::chrono::steady_clock::time_point now
    );

  private:
    std::string client_key_;
    mutable std::mutex mutex_;
    bool enabled_ = false;
    int min_kbps_ = 2000;
    int max_kbps_ = 150000;
    std::string app_name_;
    rtt_abr_state_t rtt_state_;
  };

}  // namespace webrtc
