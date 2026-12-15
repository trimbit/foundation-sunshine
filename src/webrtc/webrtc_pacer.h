#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace webrtc {
  /// Maximum head-of-line queue age before dropping queued frames and requesting an IDR.
  constexpr std::chrono::milliseconds kWebRtcPacerMaxHeadAge {120};
  /// OOM-guard upper bound on approximate queued video packets in the pacer queue.
  constexpr std::size_t kWebRtcPacerMaxQueuedPackets = 8192;

  /**
   * @brief Determine whether the WebRTC video pacer queue has accumulated sustained backlog.
   *
   * Evaluates the head-of-line packet's real queue age rather than a tight static packet count so
   * freshly-enqueued 2K/4K IDR or scene-cut bursts drain smoothly without self-inflicted drops,
   * while a genuinely stalled sender is still bounded by both head age and an OOM-guard packet cap.
   */
  [[nodiscard]] bool is_pacer_backlog_exceeded(
    std::size_t queued_packets,
    std::chrono::milliseconds head_age,
    std::chrono::milliseconds max_head_age = kWebRtcPacerMaxHeadAge,
    std::size_t max_queued_packets = kWebRtcPacerMaxQueuedPackets
  ) noexcept;

  /// Small frames up to this byte size transmit immediately with zero sleeps.
  constexpr std::size_t kWebRtcPacerUnpacedThresholdBytes = 24 * 1024;
  /// Upper cap on the proportional unpaced threshold (2.0 * avg_frame_bytes) on loss-free paths.
  /// Paired with back-to-back >64 KB wire-ceiling spacing (<= 1.5ms clean) in pacer_loop().
  constexpr std::size_t kWebRtcPacerCleanPathMaxUnpacedBytes = 256 * 1024;
  /// Upper cap on the proportional unpaced threshold (1.25 * avg_frame_bytes) on lossy paths so
  /// steady-state high-bitrate LAN P-frames never starve under transient loss while WAN stays <= 24 KB.
  constexpr std::size_t kWebRtcPacerLossyMaxUnpacedBytes = 192 * 1024;
  /// Target burst chunk size on loss-free paths (32 KB, <= 64 KB Windows SO_SNDBUF batch bound).
  constexpr std::size_t kWebRtcPacerTargetChunkBytes = 32 * 1024;
  /// Target burst chunk size on lossy paths and RTX bursts (~24 KB, <= unpaced threshold).
  constexpr std::size_t kWebRtcPacerLossyTargetChunkBytes = 24 * 1024;
  /// Monster-IDR spread cap; very large frames must still respect the wire-rate ceiling.
  constexpr std::chrono::milliseconds kWebRtcPacerMaxFrameSpread {25};
  /// Proportional burst multipliers relative to target video bitrate (no hardcoded WAN floor).
  constexpr std::uint64_t kWebRtcPacerCleanBurstMultiplier = 8;
  constexpr std::uint64_t kWebRtcPacerLossyBurstMultiplier = 5;
  /// Wire-rate ceilings for Wi-Fi/1GbE safety; lossy ceiling scales proportionally between 350-750 Mbps.
  constexpr std::uint64_t kWebRtcPacerCleanMaxWireRateBps = 900'000'000ULL;
  constexpr std::uint64_t kWebRtcPacerLossyMinWireRateBps = 350'000'000ULL;
  constexpr std::uint64_t kWebRtcPacerLossyMaxWireRateBps = 750'000'000ULL;
  /// Upper cap on remaining bytes safe to flush unpaced when preempted by a queued next frame.
  constexpr std::size_t kWebRtcPacerPreemptFlushBytes = 128 * 1024;
  /// Minimum interval between paced chunks (>= 500us Windows high-res waitable timer quantum).
  constexpr std::chrono::microseconds kWebRtcPacerMinChunkInterval {500};
  /// Skip wait_until() when remaining wait is below this threshold (~OS wakeup overhead).
  constexpr std::chrono::microseconds kWebRtcPacerMinSleepDuration {150};
  /// Warmup duration (0s: start clean until confirmed congestion) and fast post-loss recovery window (2s).
  constexpr std::chrono::seconds kWebRtcPacerCleanWarmupDuration {0};
  constexpr std::chrono::seconds kWebRtcPacerCleanHoldDuration {2};
  /// Congestion hysteresis thresholds: ignore isolated tiny NACK blips; enter lossy mode only on
  /// >= 2 NACK feedback events within 1.0s, a single NACK >= 64 seqs, or >= 2.0% RR/stats loss.
  constexpr std::chrono::milliseconds kWebRtcPacerLossConfirmWindow {1000};
  constexpr std::size_t kWebRtcPacerLossBurstNackSeqs = 64;
  constexpr double kWebRtcPacerLossPctThreshold = 2.0;
  /// Slow-frame diagnostic log threshold and rate-limit interval.
  constexpr std::chrono::microseconds kWebRtcPacerSlowFrameLogThreshold {4000};
  constexpr std::chrono::seconds kWebRtcPacerSlowFrameLogInterval {2};
  /// RTX retransmit cache capacity (covers ~260ms at 4K120 150 Mbps and >1.3s at 30 Mbps).
  constexpr std::size_t kWebRtcRtxCacheCapacity = 4096;
  /// Bound backlog independently of history while allowing 4K120 150Mbps single-frame bursts (~1000 pkts within 32ms at 350Mbps).
  constexpr std::size_t kWebRtcRtxMaxQueuedPackets = 1024;
  constexpr std::chrono::milliseconds kWebRtcRtxQueueBudget {32};
  /// RTX per-sequence cooldown (suppresses duplicate burst NACKs while allowing fast LAN retry).
  constexpr std::chrono::milliseconds kWebRtcRtxCooldown {15};
  /// Throttled IDR dispatch cooldown aligned with fast PLI recovery.
  constexpr std::chrono::milliseconds kWebRtcIdrThrottleInterval {150};

  struct webrtc_pacer_plan_t {
    bool paced = false;
    std::size_t chunk_packets = 0;
    std::uint64_t rate_bps = 0;
    std::chrono::nanoseconds target_spread {};
    std::size_t preempt_flush_bytes = 0;
  };

  /**
   * @brief Compute proportional frame-aware WebRTC pacing plan for a single packetized video frame.
   *
   * - Single-packet frames, small frames (<= effective unpaced threshold), or frames within the
   *   proportional preemption budget when a next frame is already queued send immediately.
   * - On confirmed zero-loss paths (`loss_free_path == true`), raises the unpaced threshold to
   *   `clamp(2.0 * avg_frame_bytes, unpaced_threshold_bytes, kWebRtcPacerCleanPathMaxUnpacedBytes)`
   *   so steady high-bitrate LAN frames (up to 4K120 150 Mbps) send with zero timer jitter while
   *   low-bitrate WAN streams stay bounded at 24 KB.
   * - Pacing rate scales proportionally with target bitrate (`8x` clean / `4x` lossy) capped by
   *   the Wi-Fi/1GbE wire-rate ceilings (`900 Mbps` clean / `350 Mbps` lossy), with no hardcoded
   *   high-bitrate floor that would blast low-bitrate WAN/cellular links.
   * - Clean paths bound spread to `min(max_frame_spread, frame_interval / 2)` (still respecting
   *   proportional WAN safety <= 16x target and wire ceilings); monster IDRs cap at 25 ms unless
   *   serialization at the wire ceiling requires more time.
   */
  [[nodiscard]] webrtc_pacer_plan_t plan_webrtc_frame_pacing(
    std::size_t packet_count,
    std::size_t wire_bytes,
    int target_video_bitrate_kbps,
    int target_fps,
    bool next_frame_waiting,
    std::size_t unpaced_threshold_bytes = kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::microseconds max_frame_spread = std::chrono::duration_cast<std::chrono::microseconds>(kWebRtcPacerMaxFrameSpread),
    bool loss_free_path = false,
    bool is_idr = false
  ) noexcept;

  /**
   * @brief Compute the bitrate-proportional lossy wire-rate ceiling (350-750 Mbps).
   */
  [[nodiscard]] std::uint64_t webrtc_lossy_wire_rate_ceiling_bps(int target_video_bitrate_kbps) noexcept;

  /**
   * @brief Congestion hysteresis tracker for clean vs. lossy pacer mode transitions.
   *
   * Prevents a single transient NACK (e.g. 1-3 packets) from snapping high-bitrate LAN streams
   * into lossy pacing: enters lossy mode only on >= 2 NACK feedback events within 1.0s, a single
   * NACK >= 64 seqs, or >= 2.0% RR/stats loss, and recovers after 2.0s of clean delivery.
   */
  class webrtc_loss_state_t {
  public:
    void on_nack(std::chrono::steady_clock::time_point now, std::size_t seq_count) noexcept;
    void on_loss_pct(std::chrono::steady_clock::time_point now, double loss_pct) noexcept;
    [[nodiscard]] bool is_loss_free(std::chrono::steady_clock::time_point now) const noexcept;
    void reset() noexcept;

  private:
    void confirm_loss(std::int64_t now_ns) noexcept;

    std::atomic<std::int64_t> last_nack_event_ns_ {0};
    std::atomic<std::int64_t> last_confirmed_loss_ns_ {0};
  };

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

  // The pacer mutex protects history, pending requests and in-flight reservations.
  // Queue only the original sequence number; assign RTX sequence numbers at dequeue.
  class rtx_queue_t {
  public:
    using time_point = std::chrono::steady_clock::time_point;
    enum class result { queued, duplicate, dropped, miss };
    struct packet_t {
      std::uint16_t seq;
      std::uint64_t generation;
      std::vector<std::byte> data;
    };

    void reset(bool accepting);
    void store(std::uint16_t seq, const std::vector<std::byte> &packet);
    result enqueue(std::uint16_t seq, std::uint64_t rate_bps, time_point now);
    std::optional<packet_t> take(time_point now, bool encapsulate, std::uint8_t pt, std::uint32_t ssrc, std::uint16_t &rtx_seq);
    void finish(const packet_t &packet, bool sent, time_point now);
    static std::size_t chunk_budget(std::uint64_t rate_bps);
    bool empty() const { return !pending_.load(std::memory_order_relaxed); }
    std::atomic<std::uint64_t> queued {0}, duplicates {0}, dropped {0};

  private:
    struct slot_t {
      std::vector<std::byte> data;
      std::uint64_t generation = 0;
      std::uint16_t seq = 0;
      bool reserved = false;
      time_point last_sent {};
    };
    struct request_t {
      std::uint16_t seq;
      std::size_t bytes;
      time_point at;
    };
    void expire(time_point now);
    void pop();
    std::vector<slot_t> history_ {kWebRtcRtxCacheCapacity};
    std::deque<request_t> requests_;
    std::size_t bytes_ = 0;
    std::uint64_t generation_ = 1;
    bool accepting_ = true;
    std::atomic<bool> pending_ {false};
  };
}  // namespace webrtc
