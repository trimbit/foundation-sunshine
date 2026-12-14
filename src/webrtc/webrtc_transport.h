/**
 * @file src/webrtc/webrtc_transport.h
 * @brief Native WebRTC media/input/clipboard/mic transport reusing Lumen's Moonlight pipeline.
 */
#pragma once

// standard includes
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// local includes
#include "src/clipboard_bridge.h"
#include "webrtc_protocol.h"
#include "webrtc_rtp.h"

namespace webrtc {
  struct offer_request_t {
    std::string sdp;
    std::string type = "offer";
    int width = 1920;
    int height = 1080;
    int fps = 60;
    int bitrate_kbps = 20000;
    double scale = 1.0;
    std::string codec = "auto";  // "auto" | "hevc" | "h264"
    int appid = 0;
    bool enable_mic = false;
    bool enable_clipboard = true;
    bool host_audio = false;
    int audio_bitrate_kbps = 64;
    int audio_packet_duration_ms = 20;
    bool audio_vbr = true;
    bool audio_silence_suppression = true;
    bool full_range = false;
    bool enable_abr = false;
    bool force_relay = false;
    int packetsize = 0;  // 0 = default (kDefaultPacketsize)
    std::string client_id;
    bool use_vdd = false;
    int custom_screen_mode = -1;  // -1 = follow host display_device_prep config, 0..4 = explicit override
    std::string remote_address;
    std::string local_address;
  };

  struct negotiated_params_t {
    std::string codec;  // "hevc" | "h264"
    int width = 0;
    int height = 0;
    int fps = 0;
    double scale = 1.0;
    int packetsize = 0;
    bool remb = false;
    bool force_relay = false;
    int audio_bitrate_kbps = 64;
    int audio_packet_duration_ms = 20;
    bool audio_vbr = true;
    bool audio_silence_suppression = true;
    bool use_vdd = false;
    int custom_screen_mode = -1;
  };

  struct offer_response_t {
    bool ok = false;
    int status_code = 200;
    std::string error;
    std::string session_id;
    std::string sdp;
    std::string type = "answer";
    negotiated_params_t negotiated;
  };

  /**
   * @brief Resolve configured ICE servers from runtime config using fresh ephemeral TURN credentials when configured.
   */
  std::vector<ice_server_entry_t> configured_ice_servers();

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
    std::chrono::milliseconds max_head_age = std::chrono::milliseconds(120),
    std::size_t max_queued_packets = 2048
  ) noexcept;

  /// OOM-guard queued packet ceiling used by the live WebRTC video pacer so back-to-back noise
  /// scene cuts never false-trigger backlog drops.
  constexpr std::size_t kWebRtcPacerMaxQueuedPackets = 8192;
  /// Small/medium frames up to this byte size transmit immediately with zero sleeps.
  constexpr std::size_t kWebRtcPacerUnpacedThresholdBytes = 24 * 1024;
  /// Clean zero-loss path unpaced floor/ceiling (aligned with src/streaming/video_pacing.h so
  /// steady LAN frames transmit without artificial sleep jitter while scene-cut spikes stay smoothed).
  constexpr std::size_t kWebRtcPacerCleanPathMinThresholdBytes = 64 * 1024;
  constexpr std::size_t kWebRtcPacerCleanPathMaxThresholdBytes = 128 * 1024;
  /// Target burst chunk size (~24 KB) for paced video frames.
  constexpr std::size_t kWebRtcPacerTargetChunkBytes = 24 * 1024;
  /// Target upper burst chunk size (~32 KB).
  constexpr std::size_t kWebRtcPacerMaxChunkBytes = 32 * 1024;
  /// Hard ceiling on single-frame pacing spread for frames that fit within the wire-safe burst rate.
  constexpr std::chrono::microseconds kWebRtcPacerMaxFrameSpread { 2000 };
  /// Upper bound on wire-safe spread for extreme multi-megabyte scene-cut bursts (keeps 2.4MB frames
  /// within <=450 Mbps over Wi-Fi while staying well below the 120ms backlog drop and 167ms freeze thresholds).
  constexpr std::chrono::milliseconds kWebRtcPacerMaxWireSafeSpread { 50 };
  /// Maximum fraction of a frame interval that a normal paced frame may span.
  constexpr int kWebRtcPacerFrameSharePercent = 25;
  /// Wire-safe burst pacing rate bounds on clean LAN/Wi-Fi paths (prevents >1 Gbps single-frame UDP blasts).
  constexpr std::uint64_t kWebRtcPacerMinWireSafeRateBps = 450'000'000ULL;
  constexpr std::uint64_t kWebRtcPacerMaxWireSafeRateBps = 700'000'000ULL;
  /// Conservative burst pacing ceiling when recent NACK/loss indicates a tighter Wi-Fi/WAN bottleneck.
  constexpr std::uint64_t kWebRtcPacerLossyWireSafeRateBps = 350'000'000ULL;
  /// Maximum remaining bytes safe to flush unpaced when preempted by a queued next frame.
  constexpr std::size_t kWebRtcPacerPreemptFlushBytes = 128 * 1024;
  /// Minimum interval between paced chunks to avoid OS timer coalescing jitter.
  constexpr std::chrono::microseconds kWebRtcPacerMinChunkInterval { 400 };
  /// Skip timed waits when remaining wait is below this threshold.
  constexpr std::chrono::microseconds kWebRtcPacerMinSleepDuration { 150 };
  /// RTX retransmit cache capacity (covers ~260ms at 4K120 150 Mbps and >1.3s at 30 Mbps).
  constexpr std::size_t kWebRtcRtxCacheCapacity = 4096;
  /// RTX per-sequence cooldown (suppresses duplicate burst NACKs while allowing fast LAN retry).
  constexpr std::chrono::milliseconds kWebRtcRtxCooldown { 15 };
  /// Threshold above which an RTX retransmission burst is paced to avoid secondary link saturation.
  constexpr std::size_t kWebRtcRtxPacedBatchPackets = 24;
  /// Wire rate ceiling for paced large RTX retransmission bursts.
  constexpr std::uint64_t kWebRtcRtxPacingRateBps = 250'000'000ULL;
  /// Throttled IDR dispatch cooldown aligned with fast PLI recovery.
  constexpr std::chrono::milliseconds kWebRtcIdrThrottleInterval { 150 };

  struct webrtc_pacer_plan_t {
    bool paced = false;
    std::size_t chunk_packets = 0;
    std::uint64_t rate_bps = 0;
    std::chrono::nanoseconds target_spread {};
  };

  /**
   * @brief Compute frame-aware WebRTC pacing plan for a single packetized video frame.
   *
   * - Small frames (<= effective unpaced threshold), single-packet frames, or medium frames
   *   (<= 128 KB) with another frame already waiting behind them are sent immediately.
   * - On confirmed zero-loss paths (`loss_free_path == true`), raises the unpaced threshold to
   *   `clamp(1.5 * avg_frame_bytes, 64KB, 128KB)` so steady LAN frames avoid wakeup jitter while
   *   scene-cut spikes remain paced; any NACK/loss drops back to 24 KB immediately.
   * - Large frames are smoothed in 24-32 KB chunks with wire-safe rate ceilings (450-700 Mbps
   *   clean / 350-450 Mbps lossy), normal spread capped at `min(max_frame_spread, frame_interval * 25%)`,
   *   and monster-frame spread capped at `kWebRtcPacerMaxWireSafeSpread` (50ms).
   */
  [[nodiscard]] webrtc_pacer_plan_t plan_webrtc_frame_pacing(
    std::size_t packet_count,
    std::size_t wire_bytes,
    int target_video_bitrate_kbps,
    int target_fps,
    bool next_frame_waiting,
    std::size_t unpaced_threshold_bytes = kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::microseconds max_frame_spread = kWebRtcPacerMaxFrameSpread,
    bool loss_free_path = false
  ) noexcept;

  /**
   * @brief Compute the relative due offset for a paced chunk starting after `bytes_sent` bytes.
   */
  [[nodiscard]] std::chrono::nanoseconds webrtc_pacer_chunk_offset(
    std::size_t bytes_sent,
    std::size_t total_wire_bytes,
    const webrtc_pacer_plan_t &plan
  ) noexcept;

  /**
   * @brief Compute the inter-batch pacing delay for a large RTX retransmission burst.
   */
  [[nodiscard]] std::chrono::nanoseconds compute_rtx_batch_pacing_delay(
    std::size_t batch_bytes,
    std::uint64_t rate_bps = kWebRtcRtxPacingRateBps
  ) noexcept;

  /**
   * @brief High-resolution interruptible wait primitive for the WebRTC pacer thread.
   *
   * On Windows, uses `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` paired with an auto-reset Win32 wake
   * event (`WaitForMultipleObjects`) so sub-millisecond chunk pacing is not quantized to integer
   * milliseconds by MinGW/Win32 `condition_variable::wait_until`, while still waking immediately
   * on frame enqueue, preemption, or shutdown. Falls back cleanly to `std::condition_variable` on
   * non-Windows platforms or if Win32 handle creation fails.
   */
  class pacer_waiter_t {
  public:
    pacer_waiter_t() noexcept;
    ~pacer_waiter_t();

    pacer_waiter_t(const pacer_waiter_t &) = delete;
    pacer_waiter_t &operator=(const pacer_waiter_t &) = delete;

    [[nodiscard]] bool high_resolution() const noexcept {
      return high_resolution_;
    }

    void notify_one() noexcept;
    void notify_all() noexcept;

    template <class Pred>
    void wait(std::unique_lock<std::mutex> &lk, Pred &&pred) {
      while (!pred()) {
        wait_once(lk);
      }
    }

    template <class Pred>
    bool wait_until(
      std::unique_lock<std::mutex> &lk,
      std::chrono::steady_clock::time_point due,
      Pred &&pred
    ) {
      while (!pred()) {
        if (std::chrono::steady_clock::now() >= due) {
          return false;
        }
        if (wait_until_once(lk, due)) {
          return pred();
        }
      }
      return true;
    }

  private:
    void wait_once(std::unique_lock<std::mutex> &lk);
    bool wait_until_once(std::unique_lock<std::mutex> &lk, std::chrono::steady_clock::time_point due);

    std::condition_variable cv_;
#ifdef _WIN32
    void *wake_handle_ = nullptr;
    void *timer_handle_ = nullptr;
#endif
    bool high_resolution_ = false;
  };

  /**
   * @brief Maps steady_clock frame timestamps onto a strictly monotonic 90 kHz RTP clock.
   *
   * Prevents duplicate or backward RTP timestamps when pre-open cached IDRs or synthetic
   * duplicate frames interleave with earlier capture timestamps.
   */
  class video_rtp_timestamp_clock_t {
  public:
    explicit video_rtp_timestamp_clock_t(std::uint32_t start_timestamp = 0) noexcept:
        start_timestamp_ { start_timestamp } {}

    void set_start_timestamp(std::uint32_t start_timestamp) noexcept {
      start_timestamp_ = start_timestamp;
    }

    [[nodiscard]] std::uint32_t next(std::chrono::steady_clock::time_point frame_ts) noexcept;

    [[nodiscard]] bool epoch_set() const noexcept {
      return epoch_set_;
    }

    [[nodiscard]] std::chrono::steady_clock::time_point epoch() const noexcept {
      return epoch_;
    }

  private:
    std::uint32_t start_timestamp_ = 0;
    bool epoch_set_ = false;
    std::chrono::steady_clock::time_point epoch_ {};
    std::uint32_t last_rtp_ts_ = 0;
  };

  /**
   * @brief Decide whether RTCP REMB and abs-send-time RTP header extension should be negotiated.
   */
  [[nodiscard]] bool should_negotiate_remb(bool enable_abr, bool offer_supports_remb) noexcept;

  struct startup_idr_action_t {
    bool request_idr_now = false;
    bool cancel_timers = false;
    std::vector<std::chrono::milliseconds> schedule_delays;
  };

  /**
   * @brief Bounded deterministic startup IDR reinforcement state machine.
   *
   * Eliminates cold-start zero-decoded-frame hangs from DTLS/SRTP handshake races or encoder
   * startup latency by scheduling at most a short bounded burst of follow-up IDRs until the
   * client confirms decoded frames (or the short startup window expires).
   */
  class startup_idr_reinforcer_t {
  public:
    explicit startup_idr_reinforcer_t(
      std::chrono::milliseconds pre_idr_nudge_delay = std::chrono::milliseconds(250),
      std::chrono::milliseconds post_idr_delay_1 = std::chrono::milliseconds(200),
      std::chrono::milliseconds post_idr_delay_2 = std::chrono::milliseconds(550)
    ) noexcept:
        pre_idr_nudge_delay_ { pre_idr_nudge_delay },
        post_idr_delay_1_ { post_idr_delay_1 },
        post_idr_delay_2_ { post_idr_delay_2 } {}

    [[nodiscard]] startup_idr_action_t on_video_open();
    [[nodiscard]] startup_idr_action_t on_stream_started();
    [[nodiscard]] startup_idr_action_t on_first_idr_sent();
    [[nodiscard]] startup_idr_action_t on_timer_fired(std::uint64_t generation);
    [[nodiscard]] startup_idr_action_t on_client_confirmed();
    [[nodiscard]] startup_idr_action_t on_close();

    [[nodiscard]] std::uint64_t generation() const noexcept {
      return generation_;
    }

    [[nodiscard]] bool confirmed() const noexcept {
      return confirmed_;
    }

    [[nodiscard]] bool first_idr_sent() const noexcept {
      return first_idr_sent_;
    }

    [[nodiscard]] std::size_t reinforcements_dispatched() const noexcept {
      return dispatched_;
    }

  private:
    std::chrono::milliseconds pre_idr_nudge_delay_;
    std::chrono::milliseconds post_idr_delay_1_;
    std::chrono::milliseconds post_idr_delay_2_;
    bool video_open_ = false;
    bool stream_started_ = false;
    bool first_idr_sent_ = false;
    bool pre_idr_armed_ = false;
    bool post_idr_armed_ = false;
    bool confirmed_ = false;
    bool closed_ = false;
    std::uint64_t generation_ = 0;
    std::size_t dispatched_ = 0;
  };

  /**
   * @brief Decision returned by `idr_recovery_gate_t::evaluate`.
   */
  struct idr_gate_action_t {
    bool admit = false;
    bool log_backlog_drop = false;
    bool dispatch_idr = false;
  };

  /**
   * @brief Coordinates `frame_gate_t` with throttled IDR dispatch to prevent lost-wakeup stalls.
   *
   * Maintains the invariant that whenever `dropping_until_idr()` is true, an IDR request has either
   * been dispatched recently or remains pending for automatic retry once the throttle window expires.
   */
  class idr_recovery_gate_t {
  public:
    explicit idr_recovery_gate_t(
      std::chrono::milliseconds retry_interval = std::chrono::milliseconds(500)
    ) noexcept:
        retry_interval_ {retry_interval} {}

    [[nodiscard]] idr_gate_action_t evaluate(
      bool is_idr,
      bool backlog_exceeded,
      std::chrono::steady_clock::time_point now
    ) noexcept;

    void on_idr_dispatch_result(bool sent, std::chrono::steady_clock::time_point now) noexcept;
    void require_idr(bool idr_already_requested, std::chrono::steady_clock::time_point now) noexcept;
    void reset() noexcept;

    [[nodiscard]] bool dropping_until_idr() const noexcept {
      return gate_.dropping_until_idr();
    }

    [[nodiscard]] bool idr_request_pending() const noexcept {
      return idr_request_pending_;
    }

  private:
    frame_gate_t gate_;
    std::chrono::milliseconds retry_interval_;
    bool idr_request_pending_ = false;
    std::chrono::steady_clock::time_point last_dispatched_at_ {};
  };

  /**
   * @brief WebRTC sink attached to a standard `stream::session_t`.
   */
  class session_sink_t {
  public:
    virtual ~session_sink_t() = default;

    virtual void send_video(
      const std::uint8_t *data,
      std::size_t size,
      bool is_idr,
      std::optional<std::chrono::steady_clock::time_point> frame_timestamp
    ) = 0;

    virtual void send_audio(
      const std::uint8_t *data,
      std::size_t size,
      int packet_duration_ms
    ) = 0;

    virtual bool send_clipboard(const clipboard_bridge::payload_t &wire_bytes) = 0;

    virtual void on_bitrate_updated(int video_bitrate_kbps) = 0;

    [[nodiscard]] virtual bool abr_enabled() const noexcept {
      return false;
    }

    virtual void close() = 0;
  };

  /**
   * @brief Number of currently active WebRTC sessions.
   */
  int session_count();

  /**
   * @brief Create and start a new WebRTC streaming session from a browser SDP offer.
   */
  offer_response_t create_session(const offer_request_t &req);

  /**
   * @brief Stop and clean up a WebRTC session by ID.
   */
  bool stop_session(const std::string &session_id);

  /**
   * @brief Terminate all active WebRTC sessions.
   */
  void terminate_sessions();
}  // namespace webrtc
