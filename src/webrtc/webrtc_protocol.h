/**
 * @file src/webrtc/webrtc_protocol.h
 * @brief Host-independent WebRTC protocol, SDP inspection, ICE/TURN, and JSON parsing helpers.
 */
#pragma once

// standard includes
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// lib includes
#include <nlohmann/json_fwd.hpp>

// local includes
#include "webrtc_rtp.h"

#if !defined(SUNSHINE_ENABLE_WEBRTC) || SUNSHINE_ENABLE_WEBRTC
namespace rtc {
  class Description;
}  // namespace rtc
#endif

namespace webrtc {
  constexpr int kDefaultPacketsize = 1200;

  constexpr std::string_view kPlayoutDelayUri = "http://www.webrtc.org/experiments/rtp-hdrext/playout-delay";
  constexpr std::string_view kAbsSendTimeUri = "http://www.webrtc.org/experiments/rtp-hdrext/abs-send-time";
  constexpr std::string_view kMidUri = "urn:ietf:params:rtp-hdrext:sdes:mid";
  constexpr std::string_view kColorSpaceUri = "http://www.webrtc.org/experiments/rtp-hdrext/color-space";
  constexpr std::string_view kHevcFmtp = "level-id=153;profile-id=1;tier-flag=0;tx-mode=SRST";
  constexpr std::string_view kOpusFmtp = "stereo=1;sprop-stereo=1;useinbandfec=1;minptime=10;maxaveragebitrate=510000";

  // ASCII & binary helpers
  std::string to_lower_ascii(std::string_view s);
  std::string_view trim_ascii(std::string_view s) noexcept;
  bool iequals_ascii(std::string_view a, std::string_view b) noexcept;
  bool ends_with_icase(std::string_view text, std::string_view suffix) noexcept;

  std::uint16_t read_be16(const std::byte *p) noexcept;
  std::uint32_t read_be32(const std::byte *p) noexcept;
  void write_be16(std::byte *p, std::uint16_t v) noexcept;
  void write_be32(std::byte *p, std::uint32_t v) noexcept;
  void write_be64(std::byte *p, std::uint64_t v) noexcept;

  std::uint64_t current_ntp_timestamp();
  std::string base64_encode(const std::uint8_t *data, std::size_t size);
  std::optional<std::vector<std::uint8_t>> base64_decode(std::string_view input);
  std::uint32_t random_u32();

  // Origin / authority validation
  struct normalized_authority_t {
    std::string host;
    std::string port;
    bool valid = false;
  };

  normalized_authority_t parse_authority(std::string_view authority);

  /**
   * @brief Validate that an HTTP Origin header matches the request Host for same-origin HTTPS requests.
   */
  bool is_same_origin(std::string_view origin, std::string_view host);

  // SDP cleaning and offer inspection
  /**
   * @brief Strip mDNS `.local` ICE candidate lines from an incoming browser SDP.
   */
  std::string strip_mdns_candidates(std::string_view sdp);

  int parse_apt_from_fmtps(const std::vector<std::string> &fmtps);
  bool has_rtcp_fb(const std::vector<std::string> &fbs, std::string_view token);
  int h264_profile_rank(const std::string &lower_fmtp);
  int hevc_profile_rank(std::string_view lower_fmtp);
  int parse_hevc_profile_id(std::string_view lower_fmtp);
  int parse_av1_profile(std::string_view lower_fmtp);

  /**
   * @brief Select an ITU-T H.265 Annex A level-id Answer fmtp for the target resolution, frame rate, and profile-id.
   */
  std::string select_hevc_answer_fmtp(int width, int height, int fps, std::string_view offer_fmtp = {}, int profile_id = 1);

  enum class media_direction_e {
    send_only,
    recv_only,
    send_recv,
    inactive,
    unknown,
  };

  struct offer_video_info_t {
    bool present = false;
    std::string mid = "0";
    int av1_pt = -1;
    std::string av1_fmtp;
    int av1_rtx_pt = -1;
    bool av1_remb = false;
    int av1_high_pt = -1;  ///< AV1 High profile (profile=1, supports 4:4:4)
    std::string av1_high_fmtp;
    int av1_high_rtx_pt = -1;
    int h265_pt = -1;
    std::string h265_fmtp;
    int h265_rtx_pt = -1;
    bool h265_remb = false;
    int h265_main10_pt = -1;  ///< HEVC Main 10 profile (profile-id=2, 10-bit 4:2:0)
    std::string h265_main10_fmtp;
    int h265_main10_rtx_pt = -1;
    int h265_rext_pt = -1;  ///< HEVC Format Range Extensions (profile-id=4, 4:4:4 8/10-bit)
    std::string h265_rext_fmtp;
    int h265_rext_rtx_pt = -1;
    int h264_pt = -1;
    std::string h264_fmtp;
    int h264_rtx_pt = -1;
    bool h264_remb = false;
    std::string offered_codecs;
    std::uint8_t playout_delay_ext_id = 0;
    std::uint8_t abs_send_time_ext_id = 0;
    std::uint8_t mid_ext_id = 0;
    std::uint8_t color_space_ext_id = 0;
  };

  struct video_profile_request_t {
    video_codec_e codec = video_codec_e::h264;
    int bit_depth = 8;  ///< 8 or 10
    std::string chroma = "420";  ///< "420" or "444"
    std::string color_space = "bt709";  ///< "bt709" | "p3" | "bt2020"
    std::string hdr_mode = "sdr";  ///< "sdr" | "pq" | "hlg"
    bool full_range = false;
  };

  struct host_video_capabilities_t {
    bool supports_10bit = false;
    bool supports_yuv444 = false;
    bool supports_10bit_yuv444 = false;
    bool supports_hdr = true;
  };

  struct negotiated_video_profile_t {
    int payload_type = -1;
    int rtx_payload_type = -1;
    std::string offer_fmtp;
    int hevc_profile_id = 1;  ///< 1=Main, 2=Main10, 4=RExt(4:4:4)
    int bit_depth = 8;
    std::string chroma = "420";
    std::string color_space = "bt709";
    std::string hdr_mode = "sdr";
    bool full_range = false;
    int encoder_csc_mode = 2;  ///< video::config_t::encoderCscMode
    int dynamic_range = 0;  ///< video::config_t::dynamicRange
    int chroma_sampling_type = 0;  ///< video::config_t::chromaSamplingType
    rtp_color_space_t rtp_color_space {};
  };

  /**
   * @brief Normalize a client jitter buffer mode ("ultra" | "balanced" | "smooth").
   */
  std::string normalize_jitter_mode(std::string_view mode);

  /**
   * @brief Resolve RTP playout-delay (min, max) bounds in 10ms units for a jitter mode.
   *        "ultra" uses (0, 0) to activate Chromium/WebKit zero-delay rendering; "balanced" and
   *        "smooth" use (0, 4095) so W3C RTCRtpReceiver.jitterBufferTarget and native JitterEstimator
   *        operate without an artificially capped ceiling.
   */
  std::pair<std::uint16_t, std::uint16_t> resolve_playout_delay_bounds_10ms(std::string_view mode);

  /**
   * @brief Negotiate concrete WebRTC video payload type, profile, bit depth, chroma, color space, and HDR settings
   *        against both the browser's SDP offer and the host encoder's probed hardware capabilities.
   */
  negotiated_video_profile_t negotiate_video_profile(
    const offer_video_info_t &video_info,
    const video_profile_request_t &req,
    const host_video_capabilities_t &host_caps
  );

  struct offer_audio_info_t {
    bool present = false;
    std::string mid = "1";
    int opus_pt = -1;
    media_direction_e direction = media_direction_e::recv_only;
  };

#if !defined(SUNSHINE_ENABLE_WEBRTC) || SUNSHINE_ENABLE_WEBRTC
  void inspect_offer(
    const rtc::Description &desc,
    offer_video_info_t &video_info,
    offer_audio_info_t &audio_info
  );
#endif

  struct offer_inspect_result_t {
    bool valid = false;
    bool has_video = false;
    bool has_audio = false;
    int av1_pt = -1;
    int h265_pt = -1;
    int h264_pt = -1;
    int opus_pt = -1;
  };

  /**
   * @brief Inspect an incoming SDP offer for negotiated video/audio payload types.
   */
  offer_inspect_result_t inspect_offer_sdp(std::string_view sdp);

  // Tolerant JSON helpers & control stats parsing
  std::string json_string_or(const nlohmann::json &obj, const char *key, std::string def = {});
  int json_int_or(const nlohmann::json &obj, const char *key, int def = 0);
  double json_double_or(const nlohmann::json &obj, const char *key, double def = 0.0);
  bool json_bool_or(const nlohmann::json &obj, const char *key, bool def = false);

  struct control_stats_t {
    double rtt_ms = 0.0;
    double loss_pct = 0.0;
    double jitter_ms = 0.0;
    double decode_ms = 0.0;
    double jitter_buffer_ms = 0.0;
    int frames_dropped = 0;
    int freeze_count = 0;
    double fps = 0.0;
    double rx_mbps = 0.0;
    int video_width = 0;
    int video_height = 0;
    int render_width = 0;
    int render_height = 0;
    double dpr = 1.0;
    std::string ice_route;
  };

  control_stats_t parse_control_stats_object(const nlohmann::json &msg);

  /**
   * @brief Safely parse a DataChannel `"stats"` JSON payload, tolerating `null` or mistyped fields without throwing.
   */
  std::optional<control_stats_t> parse_control_stats_json(std::string_view text) noexcept;

  // Audio, client identity, and screen-mode normalization
  struct audio_settings_t {
    int bitrate_kbps = 64;
    int packet_duration_ms = 20;
    bool vbr = true;
    bool silence_suppression = true;
  };

  /**
   * @brief Clamp and normalize WebRTC Opus audio settings to safe MTU-friendly values.
   */
  audio_settings_t normalize_audio_settings(
    int bitrate_kbps,
    int packet_duration_ms,
    bool vbr,
    bool silence_suppression
  ) noexcept;

  struct launch_identity_t {
    std::string client_cert_uuid;
    std::string client_name;
    std::string unique_id;
  };

  /**
   * @brief Validate and sanitize a browser-provided persistent clientId (8-64 ASCII [A-Za-z0-9_-]).
   */
  std::string sanitize_client_id(std::string_view raw_client_id);

  /**
   * @brief Normalize customScreenMode to -1 (follow host) or 0..4 (explicit display_device_prep).
   */
  int normalize_custom_screen_mode(int mode) noexcept;

  /**
   * @brief Resolve launch_session client_cert_uuid / client_name / unique_id using persistent clientId when valid.
   */
  launch_identity_t resolve_launch_identity(std::string_view raw_client_id, std::string_view fallback_session_id);

  // ICE/TURN URI & port-range & ephemeral credential helpers
  struct ice_server_entry_t {
    std::string url;
    std::string username;
    std::string credential;
    bool is_turn = false;
  };

  struct port_range_t {
    std::uint16_t begin = 0;
    std::uint16_t end = 0;
  };

  /**
   * @brief Parse a WebRTC ICE UDP port range such as "48100-48120" or "48100".
   */
  std::optional<port_range_t> parse_port_range(std::string_view text);

  /**
   * @brief Generate Coturn REST API time-limited TURN credentials (HMAC-SHA1 + Base64).
   */
  std::pair<std::string, std::string> generate_turn_rest_credentials(
    std::string_view secret,
    std::int64_t now_epoch_sec,
    std::int64_t ttl_sec = 3600,
    std::string_view user_tag = "lumen"
  );

  /**
   * @brief Resolve STUN/TURN servers with optional static or Coturn HMAC-SHA1 ephemeral credentials.
   */
  std::vector<ice_server_entry_t> resolve_ice_servers(
    std::string_view servers_spec,
    std::string_view static_username,
    std::string_view static_password,
    std::string_view turn_secret,
    std::int64_t now_epoch_sec = 0
  );
}  // namespace webrtc
