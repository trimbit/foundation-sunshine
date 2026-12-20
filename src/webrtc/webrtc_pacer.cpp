#include "webrtc_pacer.h"

#include <algorithm>
#include <cmath>

namespace webrtc {
  namespace {
    inline std::chrono::nanoseconds video_frame_interval_ns(double fps) noexcept {
      if (!(fps > 0.0)) {
        return {};
      }
      return std::chrono::nanoseconds {static_cast<std::int64_t>(std::llround(1.0e9 / fps))};
    }

    inline std::uint64_t mul_div_u64(
      std::uint64_t a,
      std::uint64_t b,
      std::uint64_t denom,
      bool round_up = false
    ) noexcept {
      if (denom == 0) {
        return 0;
      }
#ifdef __SIZEOF_INT128__
      const unsigned __int128 prod = static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(b);
      const unsigned __int128 num = round_up ? (prod + static_cast<unsigned __int128>(denom - 1ULL)) : prod;
      return static_cast<std::uint64_t>(num / static_cast<unsigned __int128>(denom));
#else
      const long double prod = static_cast<long double>(a) * static_cast<long double>(b);
      const long double num = round_up ? (prod + static_cast<long double>(denom - 1ULL)) : prod;
      return static_cast<std::uint64_t>(num / static_cast<long double>(denom));
#endif
    }
  }  // namespace
  bool is_pacer_backlog_exceeded(
    std::size_t queued_packets,
    std::chrono::milliseconds head_age,
    std::chrono::milliseconds max_head_age,
    std::size_t max_queued_packets
  ) noexcept {
    if (queued_packets == 0) {
      return false;
    }
    return head_age > max_head_age || queued_packets > max_queued_packets;
  }

  std::uint64_t webrtc_lossy_wire_rate_ceiling_bps(int target_video_bitrate_kbps) noexcept {
    const std::uint64_t target_bps = static_cast<std::uint64_t>(std::max(target_video_bitrate_kbps, 1000)) * 1000ULL;
    const std::uint64_t scaled = target_bps * kWebRtcPacerLossyBurstMultiplier;
    return std::clamp<std::uint64_t>(
      scaled,
      kWebRtcPacerLossyMaxWireRateBps,
      kWebRtcPacerLossyHighBitrateMaxWireRateBps
    );
  }

  std::uint64_t webrtc_pacer_rate_bps(int target_video_bitrate_kbps, bool loss_free_path) noexcept {
    const std::uint64_t target_bps = static_cast<std::uint64_t>(std::max(target_video_bitrate_kbps, 1000)) * 1000ULL;
    const std::uint64_t multiplier = loss_free_path ?
                                       kWebRtcPacerCleanBurstMultiplier :
                                       kWebRtcPacerLossyBurstMultiplier;
    const std::uint64_t ceiling = loss_free_path ?
                                    kWebRtcPacerCleanMaxWireRateBps :
                                    webrtc_lossy_wire_rate_ceiling_bps(target_video_bitrate_kbps);
    return std::min<std::uint64_t>(target_bps * multiplier, ceiling);
  }

  std::uint64_t webrtc_rtx_pacing_rate_bps(int target_video_bitrate_kbps) noexcept {
    constexpr std::uint64_t kRtxBurstMultiplier = 4;
    const std::uint64_t target_bps = static_cast<std::uint64_t>(std::max(target_video_bitrate_kbps, 1000)) * 1000ULL;
    return std::min<std::uint64_t>(
      target_bps * kRtxBurstMultiplier,
      kWebRtcPacerLossyMaxWireRateBps
    );
  }

  std::chrono::nanoseconds webrtc_wire_budget_duration(
    std::size_t wire_bytes,
    std::uint64_t rate_bps
  ) noexcept {
    if (wire_bytes == 0 || rate_bps == 0) {
      return {};
    }
    const auto ns = static_cast<std::int64_t>(
      mul_div_u64(static_cast<std::uint64_t>(wire_bytes), 8'000'000'000ULL, rate_bps, true)
    );
    return std::chrono::nanoseconds {std::max<std::int64_t>(ns, 0)};
  }

  void pacer_path_state_t::on_nack(std::size_t seq_count, time_point now) noexcept {
    if (seq_count == 0) {
      return;
    }
    const bool recent_prev = (last_nack_time_ != time_point {}) &&
                             (now >= last_nack_time_) &&
                             ((now - last_nack_time_) <= kWebRtcPacerNackWindow);
    last_nack_time_ = now;
    if (seq_count >= kWebRtcPacerLossySingleNackSeqThreshold || recent_prev) {
      const auto until = now + kWebRtcPacerCleanHoldDuration;
      if (until > lossy_until_) {
        lossy_until_ = until;
      }
    }
  }

  void pacer_path_state_t::on_rr(std::uint8_t fraction_lost, time_point now) noexcept {
    if (fraction_lost >= kWebRtcPacerLossyRrFractionThreshold) {
      const auto until = now + kWebRtcPacerCleanHoldDuration;
      if (until > lossy_until_) {
        lossy_until_ = until;
      }
    }
  }

  void pacer_path_state_t::on_client_loss_pct(double loss_pct, time_point now) noexcept {
    if (loss_pct >= kWebRtcPacerLossyClientLossPctThreshold) {
      const auto until = now + kWebRtcPacerCleanHoldDuration;
      if (until > lossy_until_) {
        lossy_until_ = until;
      }
    }
  }

  bool pacer_path_state_t::is_loss_free(time_point now) const noexcept {
    return lossy_until_ == time_point {} || now >= lossy_until_;
  }

  void token_bucket_pacer_t::refill(
    time_point now,
    std::uint64_t rate_bps,
    std::size_t burst_capacity_bytes
  ) noexcept {
    const double cap = static_cast<double>(burst_capacity_bytes);
    if (!initialized_) {
      initialized_ = true;
      tokens_bytes_ = cap;
      last_refill_ = now;
      return;
    }
    if (now > last_refill_ && rate_bps > 0) {
      const auto elapsed_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now - last_refill_).count();
      const double added = (static_cast<double>(elapsed_ns) * static_cast<double>(rate_bps)) / 8.0e9;
      tokens_bytes_ = std::min(cap, tokens_bytes_ + added);
      last_refill_ = now;
    } else if (tokens_bytes_ > cap) {
      tokens_bytes_ = cap;
    }
  }

  token_bucket_pacer_t::frame_plan_t token_bucket_pacer_t::prepare_frame(
    std::size_t packet_count,
    std::size_t wire_bytes,
    int target_video_bitrate_kbps,
    int target_fps,
    bool next_frame_waiting,
    bool loss_free_path,
    time_point now
  ) noexcept {
    frame_plan_t plan {};
    if (packet_count == 0) {
      return plan;
    }
    plan.chunk_packets = packet_count;

    const int safe_fps = std::max(target_fps, 1);
    const auto frame_interval = video_frame_interval_ns(static_cast<double>(safe_fps));
    const std::uint64_t target_bps = static_cast<std::uint64_t>(std::max(target_video_bitrate_kbps, 1000)) * 1000ULL;
    const double avg_frame_bytes =
      (static_cast<double>(target_bps) * static_cast<double>(frame_interval.count())) / 8.0e9;

    // On clean >60fps paths (120Hz/144Hz), anchor burst capacity at 60fps so higher refresh rates
    // do not halve burst headroom and chop normal LAN frames into tiny paced chunks.
    const double burst_ref_bytes = (loss_free_path && safe_fps > 60) ?
                                     ((static_cast<double>(target_bps) *
                                       static_cast<double>(video_frame_interval_ns(60.0).count())) / 8.0e9) :
                                     avg_frame_bytes;
    const double burst_mult = loss_free_path ? 2.0 : 1.25;
    const std::size_t max_burst = loss_free_path ? kWebRtcPacerCleanMaxBurstBytes : kWebRtcPacerLossyMaxBurstBytes;
    const std::size_t burst_capacity = static_cast<std::size_t>(std::clamp(
      burst_ref_bytes * burst_mult + 0.5,
      static_cast<double>(kWebRtcPacerUnpacedThresholdBytes),
      static_cast<double>(max_burst)
    ));

    const std::size_t preempt_flush = static_cast<std::size_t>(std::clamp(
      avg_frame_bytes * 2.0 + 0.5,
      static_cast<double>(kWebRtcPacerUnpacedThresholdBytes),
      static_cast<double>(kWebRtcPacerPreemptFlushBytes)
    ));

    const std::uint64_t base_rate_bps = webrtc_pacer_rate_bps(target_video_bitrate_kbps, loss_free_path);
    const std::uint64_t wire_ceiling_bps = loss_free_path ?
                                             kWebRtcPacerCleanMaxWireRateBps :
                                             webrtc_lossy_wire_rate_ceiling_bps(target_video_bitrate_kbps);
    // Raise effective pacing rate up to wire ceiling if needed to honor the 25ms max frame spread.
    const auto max_spread_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(kWebRtcPacerMaxFrameSpread).count();
    const std::uint64_t min_spread_rate_bps = (max_spread_ns > 0) ?
                                                mul_div_u64(
                                                  static_cast<std::uint64_t>(wire_bytes),
                                                  8'000'000'000ULL,
                                                  static_cast<std::uint64_t>(max_spread_ns),
                                                  false
                                                ) :
                                                base_rate_bps;
    const std::uint64_t effective_rate_bps = std::min<std::uint64_t>(
      std::max<std::uint64_t>(base_rate_bps, min_spread_rate_bps),
      wire_ceiling_bps
    );

    plan.preempt_flush_bytes = preempt_flush;
    plan.rate_bps = effective_rate_bps;
    plan.burst_capacity_bytes = burst_capacity;
    plan.max_carryover = (frame_interval.count() > 0) ?
                           std::min(frame_interval / 2, std::chrono::duration_cast<std::chrono::nanoseconds>(kWebRtcPacerMaxFrameSpread)) :
                           std::chrono::nanoseconds {4'000'000};

    refill(now, effective_rate_bps, burst_capacity);

    if (packet_count <= 1 ||
        wire_bytes <= kWebRtcPacerUnpacedThresholdBytes ||
        (next_frame_waiting && wire_bytes <= preempt_flush) ||
        static_cast<double>(wire_bytes) <= tokens_bytes_) {
      return plan;
    }

    const std::size_t chunks = std::clamp<std::size_t>(
      (wire_bytes + kWebRtcPacerTargetChunkBytes - 1) / kWebRtcPacerTargetChunkBytes,
      1,
      packet_count
    );
    if (chunks <= 1) {
      return plan;
    }
    const std::size_t chunk_packets = (packet_count + chunks - 1) / chunks;
    if (chunk_packets >= packet_count) {
      return plan;
    }

    plan.paced = true;
    plan.chunk_packets = chunk_packets;
    return plan;
  }

  token_bucket_pacer_t::time_point token_bucket_pacer_t::consume(
    std::size_t wire_bytes,
    std::uint64_t rate_bps,
    std::size_t burst_capacity_bytes,
    time_point now,
    std::chrono::nanoseconds max_wait
  ) noexcept {
    refill(now, rate_bps, burst_capacity_bytes);
    tokens_bytes_ -= static_cast<double>(wire_bytes);
    if (tokens_bytes_ >= 0.0 || rate_bps == 0) {
      return {};
    }

    const std::size_t deficit_bytes = static_cast<std::size_t>(-tokens_bytes_ + 0.5);
    auto wait_ns = webrtc_wire_budget_duration(deficit_bytes, rate_bps);
    if (max_wait.count() > 0 && wait_ns > max_wait) {
      wait_ns = max_wait;
      // Bound debt so one oversized burst can never starve subsequent frames.
      const double max_debt_bytes = (static_cast<double>(max_wait.count()) * static_cast<double>(rate_bps)) / 8.0e9;
      tokens_bytes_ = -max_debt_bytes;
    }
    if (wait_ns <= std::chrono::duration_cast<std::chrono::nanoseconds>(kWebRtcPacerMinSleepDuration)) {
      return {};
    }
    return now + wait_ns;
  }
}  // namespace webrtc
