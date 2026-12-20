#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>

namespace webrtc {
  // ---- Core Pacer Parameters (6 invariants) ----

  /// 1. Backlog / OOM guard: head-of-line queue age & approximate packet cap.
  constexpr std::chrono::milliseconds kWebRtcPacerMaxHeadAge {120};
  constexpr std::size_t kWebRtcPacerMaxQueuedPackets = 8192;

  /// 2. Wire-rate ceilings & proportional burst multipliers (clean vs lossy).
  constexpr std::uint64_t kWebRtcPacerCleanMaxWireRateBps = 900'000'000ULL;
  constexpr std::uint64_t kWebRtcPacerLossyMaxWireRateBps = 350'000'000ULL;
  constexpr std::uint64_t kWebRtcPacerLossyHighBitrateMaxWireRateBps = 750'000'000ULL;
  constexpr std::uint64_t kWebRtcPacerCleanBurstMultiplier = 8;
  constexpr std::uint64_t kWebRtcPacerLossyBurstMultiplier = 5;

  /// 3. Token-bucket burst capacities (frames within bucket transmit with zero sleeps).
  constexpr std::size_t kWebRtcPacerUnpacedThresholdBytes = 24 * 1024;
  constexpr std::size_t kWebRtcPacerCleanMaxBurstBytes = 256 * 1024;
  constexpr std::size_t kWebRtcPacerLossyMaxBurstBytes = 192 * 1024;
  constexpr std::size_t kWebRtcPacerPreemptFlushBytes = 128 * 1024;

  /// 4. Paced slice granularity (~32 KB) and minimum wakeup threshold (~macOS wakeup overhead).
  constexpr std::size_t kWebRtcPacerTargetChunkBytes = 32 * 1024;
  constexpr std::chrono::microseconds kWebRtcPacerMinSleepDuration {150};

  /// 5. Hard per-frame spread cap (wire ceiling wins when serialization takes longer).
  constexpr std::chrono::milliseconds kWebRtcPacerMaxFrameSpread {25};

  /// 6. Congestion hysteresis (enters lossy mode for 2s on >=2 NACKs/1s, >=64-seq NACK, or >=2% loss).
  constexpr std::chrono::seconds kWebRtcPacerCleanHoldDuration {2};
  constexpr std::chrono::milliseconds kWebRtcPacerNackWindow {1000};
  constexpr std::size_t kWebRtcPacerLossySingleNackSeqThreshold = 64;
  constexpr std::uint8_t kWebRtcPacerLossyRrFractionThreshold = 5;  // ~2% (5 / 256)
  constexpr double kWebRtcPacerLossyClientLossPctThreshold = 2.0;

  /// Slow-frame diagnostic log threshold and rate-limit interval.
  constexpr std::chrono::microseconds kWebRtcPacerSlowFrameLogThreshold {4000};
  constexpr std::chrono::seconds kWebRtcPacerSlowFrameLogInterval {2};

  /// Unified RTX cache/queue policy constants.
  constexpr std::size_t kWebRtcRtxCacheCapacity = 4096;
  constexpr std::size_t kWebRtcRtxMaxQueuedPackets = 1024;
  constexpr std::chrono::milliseconds kWebRtcRtxQueueBudget {32};
  constexpr std::chrono::milliseconds kWebRtcRtxCooldown {15};

  /// Throttled IDR dispatch cooldown aligned with video::IDR_MIN_INTERVAL.
  constexpr std::chrono::milliseconds kWebRtcIdrThrottleInterval {150};

  /**
   * @brief Determine whether the WebRTC video pacer queue has accumulated sustained backlog.
   */
  [[nodiscard]] bool is_pacer_backlog_exceeded(
    std::size_t queued_packets,
    std::chrono::milliseconds head_age,
    std::chrono::milliseconds max_head_age = kWebRtcPacerMaxHeadAge,
    std::size_t max_queued_packets = kWebRtcPacerMaxQueuedPackets
  ) noexcept;

  /**
   * @brief Compute proportional lossy-path wire-rate ceiling: clamp(5 * target_bps, 350 Mbps, 750 Mbps).
   */
  [[nodiscard]] std::uint64_t webrtc_lossy_wire_rate_ceiling_bps(int target_video_bitrate_kbps) noexcept;

  /**
   * @brief Compute effective pacing wire rate (bps) for video on clean or lossy paths.
   */
  [[nodiscard]] std::uint64_t webrtc_pacer_rate_bps(
    int target_video_bitrate_kbps,
    bool loss_free_path
  ) noexcept;

  /**
   * @brief Compute the wire pacing rate (bps) for RTX bursts sharing pacer_thread_'s wire budget.
   */
  [[nodiscard]] std::uint64_t webrtc_rtx_pacing_rate_bps(int target_video_bitrate_kbps) noexcept;

  /**
   * @brief Compute wire serialization duration for `wire_bytes` at `rate_bps`.
   */
  [[nodiscard]] std::chrono::nanoseconds webrtc_wire_budget_duration(
    std::size_t wire_bytes,
    std::uint64_t rate_bps
  ) noexcept;

  /**
   * @brief Hysteresis tracker separating real congestion from isolated tiny transient NACKs.
   */
  class pacer_path_state_t {
  public:
    using time_point = std::chrono::steady_clock::time_point;

    void on_nack(std::size_t seq_count, time_point now) noexcept;
    void on_rr(std::uint8_t fraction_lost, time_point now) noexcept;
    void on_client_loss_pct(double loss_pct, time_point now) noexcept;
    [[nodiscard]] bool is_loss_free(time_point now) const noexcept;

  private:
    time_point last_nack_time_ {};
    time_point lossy_until_ {};
  };

  /**
   * @brief Token-bucket video frame pacer.
   *
   * Steady-state frames that fit within the token bucket's proportional burst capacity transmit
   * immediately with zero sleeps. Oversized spikes/IDRs drain the bucket and slice into ~32 KB
   * chunks paced at the proportional wire rate, with bounded debt carryover so one frame never
   * starves the next.
   */
  class token_bucket_pacer_t {
  public:
    using time_point = std::chrono::steady_clock::time_point;

    struct frame_plan_t {
      bool paced = false;
      std::size_t chunk_packets = 0;
      std::size_t preempt_flush_bytes = 0;
      std::uint64_t rate_bps = 0;
      std::size_t burst_capacity_bytes = 0;
      std::chrono::nanoseconds max_carryover {};
    };

    [[nodiscard]] frame_plan_t prepare_frame(
      std::size_t packet_count,
      std::size_t wire_bytes,
      int target_video_bitrate_kbps,
      int target_fps,
      bool next_frame_waiting,
      bool loss_free_path,
      time_point now
    ) noexcept;

    /**
     * @brief Consume `wire_bytes` from the bucket and return the next wire-ready deadline (zero if immediate).
     */
    [[nodiscard]] time_point consume(
      std::size_t wire_bytes,
      std::uint64_t rate_bps,
      std::size_t burst_capacity_bytes,
      time_point now,
      std::chrono::nanoseconds max_wait = kWebRtcPacerMaxFrameSpread
    ) noexcept;

    void reset() noexcept {
      initialized_ = false;
      tokens_bytes_ = 0.0;
      last_refill_ = {};
    }

    [[nodiscard]] double tokens_bytes() const noexcept {
      return tokens_bytes_;
    }

  private:
    void refill(time_point now, std::uint64_t rate_bps, std::size_t burst_capacity_bytes) noexcept;

    bool initialized_ = false;
    double tokens_bytes_ = 0.0;
    time_point last_refill_ {};
  };
}  // namespace webrtc
