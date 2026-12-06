/**
 * @file src/webrtc/webrtc_transport.h
 * @brief Native WebRTC media/input/clipboard/mic transport reusing Lumen's Moonlight pipeline.
 */
#pragma once

// standard includes
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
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
