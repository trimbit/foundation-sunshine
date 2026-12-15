#if defined(_WIN32) && !defined(NOMINMAX)
  #define NOMINMAX
#endif

#include "webrtc_pacer.h"

#include <algorithm>
#include "src/streaming/video_pacing.h"
#include "webrtc_rtp.h"

namespace webrtc {
  namespace {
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
    return std::clamp<std::uint64_t>(
      target_bps * kWebRtcPacerLossyBurstMultiplier,
      kWebRtcPacerLossyMinWireRateBps,
      kWebRtcPacerLossyMaxWireRateBps
    );
  }

  void webrtc_loss_state_t::confirm_loss(std::int64_t now_ns) noexcept {
    last_confirmed_loss_ns_.store(now_ns, std::memory_order_relaxed);
  }

  void webrtc_loss_state_t::on_nack(
    std::chrono::steady_clock::time_point now,
    std::size_t seq_count
  ) noexcept {
    if (seq_count == 0) {
      return;
    }
    const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    const auto prev_ns = last_nack_event_ns_.exchange(now_ns, std::memory_order_relaxed);
    if (seq_count >= kWebRtcPacerLossBurstNackSeqs) {
      confirm_loss(now_ns);
      return;
    }
    const auto window_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(kWebRtcPacerLossConfirmWindow).count();
    if (prev_ns != 0 && (now_ns - prev_ns) >= 0 && (now_ns - prev_ns) <= window_ns) {
      confirm_loss(now_ns);
    }
  }

  void webrtc_loss_state_t::on_loss_pct(
    std::chrono::steady_clock::time_point now,
    double loss_pct
  ) noexcept {
    if (loss_pct >= kWebRtcPacerLossPctThreshold) {
      const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
      confirm_loss(now_ns);
    }
  }

  bool webrtc_loss_state_t::is_loss_free(std::chrono::steady_clock::time_point now) const noexcept {
    const auto last_ns = last_confirmed_loss_ns_.load(std::memory_order_relaxed);
    if (last_ns == 0) {
      return true;
    }
    const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    const auto hold_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(kWebRtcPacerCleanHoldDuration).count();
    return (now_ns - last_ns) >= hold_ns;
  }

  void webrtc_loss_state_t::reset() noexcept {
    last_nack_event_ns_.store(0, std::memory_order_relaxed);
    last_confirmed_loss_ns_.store(0, std::memory_order_relaxed);
  }

  webrtc_pacer_plan_t plan_webrtc_frame_pacing(
    std::size_t packet_count,
    std::size_t wire_bytes,
    int target_video_bitrate_kbps,
    int target_fps,
    bool next_frame_waiting,
    std::size_t unpaced_threshold_bytes,
    std::chrono::microseconds max_frame_spread,
    bool loss_free_path,
    bool is_idr
  ) noexcept {
    webrtc_pacer_plan_t plan {};
    if (packet_count == 0) {
      return plan;
    }
    plan.chunk_packets = packet_count;

    if (packet_count <= 1 || target_fps <= 0) {
      return plan;
    }

    const auto frame_interval = streaming::video_frame_interval(static_cast<double>(target_fps));
    if (frame_interval.count() <= 0) {
      return plan;
    }

    const std::uint64_t target_bps = static_cast<std::uint64_t>(std::max(target_video_bitrate_kbps, 1000)) * 1000ULL;
    const long double avg_frame_bytes =
      static_cast<long double>(target_bps) * static_cast<long double>(frame_interval.count()) / 8.0e9L;

    const std::size_t preempt_upper = std::max(kWebRtcPacerPreemptFlushBytes, unpaced_threshold_bytes);
    const std::size_t preempt_flush_bytes = static_cast<std::size_t>(std::clamp(
      avg_frame_bytes * 2.0L + 0.5L,
      static_cast<long double>(unpaced_threshold_bytes),
      static_cast<long double>(preempt_upper)
    ));
    plan.preempt_flush_bytes = preempt_flush_bytes;

    if (next_frame_waiting && wire_bytes <= preempt_flush_bytes) {
      return plan;
    }

    std::size_t effective_unpaced_threshold = unpaced_threshold_bytes;
    if (loss_free_path) {
      const std::size_t clean_upper = std::max(kWebRtcPacerCleanPathMaxUnpacedBytes, unpaced_threshold_bytes);
      const auto scaled = static_cast<std::size_t>(std::clamp(
        avg_frame_bytes * 2.0L + 0.5L,
        static_cast<long double>(unpaced_threshold_bytes),
        static_cast<long double>(clean_upper)
      ));
      effective_unpaced_threshold = std::max(unpaced_threshold_bytes, scaled);
    } else {
      const std::size_t lossy_upper = std::max(kWebRtcPacerLossyMaxUnpacedBytes, unpaced_threshold_bytes);
      const auto scaled = static_cast<std::size_t>(std::clamp(
        avg_frame_bytes * 1.25L + 0.5L,
        static_cast<long double>(unpaced_threshold_bytes),
        static_cast<long double>(lossy_upper)
      ));
      effective_unpaced_threshold = std::max(unpaced_threshold_bytes, scaled);
    }
    if (wire_bytes <= effective_unpaced_threshold) {
      return plan;
    }

    const auto cap_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(max_frame_spread);
    const auto min_interval_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(kWebRtcPacerMinChunkInterval);
    if (cap_ns < min_interval_ns) {
      return plan;
    }

    const std::uint64_t burst_multiplier = loss_free_path ?
                                             kWebRtcPacerCleanBurstMultiplier :
                                             kWebRtcPacerLossyBurstMultiplier;
    const std::uint64_t max_wire_rate_bps = loss_free_path ?
                                              kWebRtcPacerCleanMaxWireRateBps :
                                              webrtc_lossy_wire_rate_ceiling_bps(target_video_bitrate_kbps);
    const std::uint64_t pacing_rate_bps = std::min<std::uint64_t>(
      target_bps * burst_multiplier,
      max_wire_rate_bps
    );

    const auto ideal_spread_ns = webrtc_wire_budget_duration(wire_bytes, pacing_rate_bps);
    // Bound non-IDR paced spread (and all clean-path frames) to <= frame_interval / 2 so normal
    // frames never spill across their frame interval, while respecting proportional WAN safety
    // (<= 16x on clean/IDR, <= 5x on lossy non-IDR) and the wire-rate ceiling (900M clean / 350-750M lossy).
    const auto spread_cap_ns = (loss_free_path || !is_idr) ? std::min(cap_ns, frame_interval / 2) : cap_ns;
    const std::uint64_t min_spread_rate_bps = (loss_free_path || is_idr) ?
                                                std::min<std::uint64_t>(max_wire_rate_bps, target_bps * 16ULL) :
                                                pacing_rate_bps;
    const auto wire_floor_ns = webrtc_wire_budget_duration(wire_bytes, min_spread_rate_bps);
    const auto effective_spread_ns = std::max(
      std::min(ideal_spread_ns, spread_cap_ns),
      wire_floor_ns
    );
    if (effective_spread_ns < min_interval_ns) {
      return plan;
    }

    const std::size_t target_chunk_bytes = loss_free_path ?
                                             kWebRtcPacerTargetChunkBytes :
                                             kWebRtcPacerLossyTargetChunkBytes;
    const std::size_t chunks_by_size = (wire_bytes + target_chunk_bytes - 1) / target_chunk_bytes;
    const std::size_t max_sleeps = static_cast<std::size_t>(effective_spread_ns.count() / min_interval_ns.count());
    const std::size_t max_chunks_by_timer = max_sleeps + 1;
    const std::size_t desired_chunks = std::clamp<std::size_t>(
      std::min(chunks_by_size, max_chunks_by_timer),
      1,
      packet_count
    );
    if (desired_chunks <= 1) {
      return plan;
    }

    const std::size_t chunk_packets = (packet_count + desired_chunks - 1) / desired_chunks;
    if (chunk_packets >= packet_count) {
      return plan;
    }

    const std::uint64_t effective_rate_bps = std::max<std::uint64_t>(
      pacing_rate_bps,
      mul_div_u64(
        static_cast<std::uint64_t>(wire_bytes),
        8'000'000'000ULL,
        static_cast<std::uint64_t>(effective_spread_ns.count()),
        false
      )
    );

    plan.paced = true;
    plan.chunk_packets = chunk_packets;
    plan.rate_bps = effective_rate_bps;
    plan.target_spread = effective_spread_ns;
    return plan;
  }

  std::uint64_t webrtc_rtx_pacing_rate_bps(int target_video_bitrate_kbps) noexcept {
    const std::uint64_t target_bps = static_cast<std::uint64_t>(std::max(target_video_bitrate_kbps, 1000)) * 1000ULL;
    return std::min<std::uint64_t>(
      target_bps * kWebRtcPacerLossyBurstMultiplier,
      webrtc_lossy_wire_rate_ceiling_bps(target_video_bitrate_kbps)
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

  std::size_t rtx_queue_t::chunk_budget(std::uint64_t rate_bps) {
    // One 2ms turn, rounded up to a whole packet by the sender.
    return std::min<std::size_t>(kWebRtcPacerLossyTargetChunkBytes, static_cast<std::size_t>(rate_bps * 2 / 8000));
  }

  void rtx_queue_t::reset(bool accepting) {
    ++generation_;
    accepting_ = accepting;
    dropped += requests_.size();
    requests_.clear();
    bytes_ = 0;
    pending_ = false;
  }

  void rtx_queue_t::store(std::uint16_t seq, const std::vector<std::byte> &packet) {
    if (!accepting_) {
      return;
    }
    auto &slot = history_[seq % history_.size()];
    slot.data = packet;
    slot.generation = generation_;
    slot.seq = seq;
    slot.reserved = false;
    slot.last_sent = {};
  }

  void rtx_queue_t::pop() {
    bytes_ -= requests_.front().bytes;
    requests_.pop_front();
    pending_ = !requests_.empty();
  }

  void rtx_queue_t::expire(time_point now) {
    while (!requests_.empty() && now - requests_.front().at >= kWebRtcRtxQueueBudget) {
      const auto seq = requests_.front().seq;
      auto &slot = history_[seq % history_.size()];
      if (slot.seq == seq) {
        slot.reserved = false;
      }
      pop();
      ++dropped;
    }
  }

  rtx_queue_t::result rtx_queue_t::enqueue(std::uint16_t seq, std::uint64_t rate_bps, time_point now) {
    expire(now);
    auto &slot = history_[seq % history_.size()];
    if (!accepting_ || (slot.seq == seq && slot.generation && slot.generation != generation_)) {
      ++dropped;  // A retired reference chain must not trigger another IDR.
      return result::dropped;
    }
    if (slot.seq != seq || !slot.generation) {
      return result::miss;
    }
    if (slot.reserved || (slot.last_sent != time_point {} && now - slot.last_sent < kWebRtcRtxCooldown)) {
      ++duplicates;
      return result::duplicate;
    }
    const auto bytes = slot.data.size() + 2;  // RFC 4588 OSN
    if (requests_.size() >= kWebRtcRtxMaxQueuedPackets ||
        webrtc_wire_budget_duration(bytes_ + bytes, rate_bps) > kWebRtcRtxQueueBudget) {
      ++dropped;
      return result::dropped;
    }
    slot.reserved = true;
    requests_.push_back({seq, bytes, now});
    bytes_ += bytes;
    pending_ = true;
    ++queued;
    return result::queued;
  }

  std::optional<rtx_queue_t::packet_t> rtx_queue_t::take(
    time_point now, bool encapsulate, std::uint8_t pt, std::uint32_t ssrc, std::uint16_t &rtx_seq
  ) {
    expire(now);
    while (!requests_.empty()) {
      const auto seq = requests_.front().seq;
      pop();
      auto &slot = history_[seq % history_.size()];
      if (slot.seq != seq) {
        ++dropped;  // Cache slot overwritten before this request was serviced.
        continue;
      }
      if (!encapsulate) {
        return packet_t {seq, generation_, slot.data};
      }
      auto data = rtx_cache_t::encapsulate_rfc4588(slot.data, pt, ssrc, rtx_seq);
      if (data) {
        ++rtx_seq;
        return packet_t {seq, generation_, std::move(*data)};
      }
      slot.reserved = false;
      ++dropped;
    }
    return std::nullopt;
  }

  void rtx_queue_t::finish(const packet_t &packet, bool sent, time_point now) {
    auto &slot = history_[packet.seq % history_.size()];
    if (slot.seq == packet.seq && slot.generation == packet.generation) {
      slot.reserved = false;
      if (sent) {
        slot.last_sent = now;
      }
    }
  }
}  // namespace webrtc
