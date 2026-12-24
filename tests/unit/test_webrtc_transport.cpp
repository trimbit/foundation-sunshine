/**
 * @file tests/unit/test_webrtc_transport.cpp
 * @brief Unit tests for native WebRTC transport, native ABR integration, RTX cache, DTX clock, and clipboard wire codec.
 */
#include "src/config.h"
#include "src/streaming/abr.h"
#include "src/webrtc/clipboard_wire.h"
#include "src/webrtc/webrtc_transport.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
extern "C" {
  void juice_set_dscp_tagging_enabled(int enabled);
  int juice_get_dscp_tagging_enabled(void);
}
#endif

using namespace std::chrono_literals;

namespace webrtc_test_stubs {
  struct captured_launch_session_t {
    std::string client_cert_uuid;
    std::string client_name;
    std::string unique_id;
    bool use_vdd = false;
    int custom_screen_mode = -1;
    bool enable_sops = false;
    std::string env_cert_uuid;
    std::string env_use_vdd;
    std::string env_screen_mode;
  };

  const captured_launch_session_t &last_launch_session();
  int release_stopped_host_session_calls();
  void reset_release_stopped_host_session_calls();
}  // namespace webrtc_test_stubs

namespace {

  std::vector<std::byte>
  make_rtp_packet(
    std::uint8_t payload_type,
    bool marker,
    std::uint16_t seq,
    std::uint32_t ts,
    std::uint32_t ssrc,
    std::initializer_list<std::uint8_t> payload
  ) {
    std::vector<std::byte> pkt(12 + payload.size());
    pkt[0] = static_cast<std::byte>(0x80u);
    pkt[1] = static_cast<std::byte>((marker ? 0x80u : 0x00u) | (payload_type & 0x7Fu));
    pkt[2] = static_cast<std::byte>((seq >> 8) & 0xFFu);
    pkt[3] = static_cast<std::byte>(seq & 0xFFu);
    pkt[4] = static_cast<std::byte>((ts >> 24) & 0xFFu);
    pkt[5] = static_cast<std::byte>((ts >> 16) & 0xFFu);
    pkt[6] = static_cast<std::byte>((ts >> 8) & 0xFFu);
    pkt[7] = static_cast<std::byte>(ts & 0xFFu);
    pkt[8] = static_cast<std::byte>((ssrc >> 24) & 0xFFu);
    pkt[9] = static_cast<std::byte>((ssrc >> 16) & 0xFFu);
    pkt[10] = static_cast<std::byte>((ssrc >> 8) & 0xFFu);
    pkt[11] = static_cast<std::byte>(ssrc & 0xFFu);
    std::size_t idx = 12;
    for (std::uint8_t b : payload) {
      pkt[idx++] = static_cast<std::byte>(b);
    }
    return pkt;
  }

  std::uint16_t
  read_u16_be(const std::vector<std::byte> &buf, std::size_t off) {
    return static_cast<std::uint16_t>(
      (static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(buf[off])) << 8) |
      static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(buf[off + 1])));
  }

  std::uint32_t
  read_u32_be(const std::vector<std::byte> &buf, std::size_t off) {
    return (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(buf[off])) << 24) |
           (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(buf[off + 1])) << 16) |
           (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(buf[off + 2])) << 8) |
           static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(buf[off + 3]));
  }

}  // namespace

TEST(WebRtcTransportTest, StripMdnsCandidatesRemovesLocalHostEntries) {
  const std::string sdp =
    "v=0\r\n"
    "o=- 1 2 IN IP4 127.0.0.1\r\n"
    "a=candidate:1 1 udp 2122260223 aaaa-bbbb.local 54321 typ host\r\n"
    "a=candidate:2 1 udp 2122260223 192.168.1.50 54322 typ host\r\n"
    "a=end-of-candidates\r\n";

  const auto cleaned = webrtc::strip_mdns_candidates(sdp);
  EXPECT_EQ(cleaned.find(".local"), std::string::npos);
  EXPECT_NE(cleaned.find("192.168.1.50"), std::string::npos);
}

TEST(WebRtcTransportTest, FrameGateDropsUntilIdrAndRequestsKeyframe) {
  webrtc::frame_gate_t gate;
  EXPECT_FALSE(gate.dropping_until_idr());

  const auto ok = gate.evaluate(false, false);
  EXPECT_TRUE(ok.admit);
  EXPECT_FALSE(ok.request_idr);

  const auto dropped = gate.evaluate(false, true);
  EXPECT_FALSE(dropped.admit);
  EXPECT_TRUE(dropped.request_idr);
  EXPECT_TRUE(gate.dropping_until_idr());

  const auto suppressed = gate.evaluate(false, false);
  EXPECT_FALSE(suppressed.admit);
  EXPECT_FALSE(suppressed.request_idr);

  const auto idr_reset = gate.evaluate(true, true);
  EXPECT_TRUE(idr_reset.admit);
  EXPECT_FALSE(idr_reset.request_idr);
  EXPECT_FALSE(gate.dropping_until_idr());
}

TEST(WebRtcTransportTest, PacerBacklogUsesHeadOfLineAgeInsteadOfTightPacketCap) {
  // Empty queue never triggers backlog even if caller passes a large duration.
  EXPECT_FALSE(webrtc::is_pacer_backlog_exceeded(0, 500ms));

  // Freshly-enqueued 2K/4K IDR (~550 packets = ~616KB) must not self-trigger a backlog drop
  // on the next 144Hz P-frame (6-7ms later) or while draining within the head-age budget.
  EXPECT_FALSE(webrtc::is_pacer_backlog_exceeded(550, 7ms));
  EXPECT_FALSE(webrtc::is_pacer_backlog_exceeded(550, 50ms));
  EXPECT_FALSE(webrtc::is_pacer_backlog_exceeded(550, 120ms));

  // Sustained congestion where the head-of-line packet ages past 120ms triggers backlog.
  EXPECT_TRUE(webrtc::is_pacer_backlog_exceeded(40, 121ms));
  EXPECT_TRUE(webrtc::is_pacer_backlog_exceeded(550, 121ms));

  // Extreme OOM-guard cap uses unified kWebRtcPacerMaxQueuedPackets (8192) default.
  EXPECT_EQ(webrtc::kWebRtcPacerMaxHeadAge, 120ms);
  EXPECT_EQ(webrtc::kWebRtcPacerMaxQueuedPackets, 8192u);
  EXPECT_FALSE(webrtc::is_pacer_backlog_exceeded(webrtc::kWebRtcPacerMaxQueuedPackets, 1ms));
  EXPECT_TRUE(webrtc::is_pacer_backlog_exceeded(webrtc::kWebRtcPacerMaxQueuedPackets + 1u, 1ms));
}

TEST(WebRtcTransportTest, IdrRecoveryGateRetriesThrottledAndStalledRequestsWithoutDeadlock) {
  webrtc::idr_recovery_gate_t gate(500ms);
  const auto t0 = std::chrono::steady_clock::time_point {} + 10s;

  // Normal P-frame passes straight through.
  const auto a0 = gate.evaluate(false, false, t0);
  EXPECT_TRUE(a0.admit);
  EXPECT_FALSE(a0.log_backlog_drop);
  EXPECT_FALSE(a0.dispatch_idr);

  // Backlog drop latches dropping_until_idr_ and requests an IDR (logging once).
  const auto a1 = gate.evaluate(false, true, t0 + 7ms);
  EXPECT_FALSE(a1.admit);
  EXPECT_TRUE(a1.log_backlog_drop);
  EXPECT_TRUE(a1.dispatch_idr);
  EXPECT_TRUE(gate.dropping_until_idr());
  EXPECT_TRUE(gate.idr_request_pending());

  // Simulate request_idr_throttled() rejecting the dispatch inside the 300ms cooldown window.
  gate.on_idr_dispatch_result(false, t0 + 7ms);
  EXPECT_TRUE(gate.idr_request_pending());

  // Subsequent P-frames keep retrying dispatch silently (without re-logging backlog drop).
  const auto a2 = gate.evaluate(false, false, t0 + 14ms);
  EXPECT_FALSE(a2.admit);
  EXPECT_FALSE(a2.log_backlog_drop);
  EXPECT_TRUE(a2.dispatch_idr);
  gate.on_idr_dispatch_result(false, t0 + 14ms);
  EXPECT_TRUE(gate.idr_request_pending());

  // Once the throttle window expires and dispatch succeeds, subsequent P-frames wait quietly.
  const auto a3 = gate.evaluate(false, false, t0 + 310ms);
  EXPECT_FALSE(a3.admit);
  EXPECT_FALSE(a3.log_backlog_drop);
  EXPECT_TRUE(a3.dispatch_idr);
  gate.on_idr_dispatch_result(true, t0 + 310ms);
  EXPECT_FALSE(gate.idr_request_pending());

  const auto a4 = gate.evaluate(false, false, t0 + 400ms);
  EXPECT_FALSE(a4.admit);
  EXPECT_FALSE(a4.log_backlog_drop);
  EXPECT_FALSE(a4.dispatch_idr);

  // If the in-flight IDR never arrives within retry_interval_ (500ms), retry automatically.
  const auto a5 = gate.evaluate(false, false, t0 + 810ms);
  EXPECT_FALSE(a5.admit);
  EXPECT_FALSE(a5.log_backlog_drop);
  EXPECT_TRUE(a5.dispatch_idr);
  gate.on_idr_dispatch_result(true, t0 + 810ms);
  EXPECT_FALSE(gate.idr_request_pending());

  // Arrival of the IDR clears both dropping_until_idr_ and pending state.
  const auto a6 = gate.evaluate(true, false, t0 + 820ms);
  EXPECT_TRUE(a6.admit);
  EXPECT_FALSE(a6.log_backlog_drop);
  EXPECT_FALSE(a6.dispatch_idr);
  EXPECT_FALSE(gate.dropping_until_idr());
  EXPECT_FALSE(gate.idr_request_pending());

  // Late failed dispatch notification after IDR arrival must not re-arm pending state.
  gate.on_idr_dispatch_result(false, t0 + 821ms);
  EXPECT_FALSE(gate.dropping_until_idr());
  EXPECT_FALSE(gate.idr_request_pending());
}

TEST(WebRtcTransportTest, RtxCacheAndAbsSendTimeHandleEncapsulation) {
  auto orig = make_rtp_packet(96, true, 0x1234, 90000u, 0x11223344u, { 0xDE, 0xAD, 0xBE, 0xEF });
  ASSERT_TRUE(webrtc::stamp_abs_send_time_extension(orig, 4, 0x00112233u));
  ASSERT_EQ(orig.size(), 12u + 8u + 4u);

  const auto enc = webrtc::rtx_cache_t::encapsulate_rfc4588(orig, 97, 0x55667788u, 0x0102u);
  ASSERT_TRUE(enc.has_value());
  EXPECT_EQ(std::to_integer<std::uint8_t>((*enc)[1]) & 0x7Fu, 97u);
  EXPECT_EQ(read_u16_be(*enc, 2), 0x0102u);
  EXPECT_EQ(read_u32_be(*enc, 8), 0x55667788u);
  EXPECT_EQ(read_u16_be(*enc, 20), 0x1234u);

  webrtc::rtx_cache_t cache(4, 30ms);
  const auto t0 = std::chrono::steady_clock::time_point {} + 10s;
  cache.store(0x1234u, orig, t0);

  std::uint16_t rtx_seq = 500;
  bool missed = false;
  auto first = cache.build_rtx(0x1234u, 97, 0x55667788u, rtx_seq, true, missed, t0 + 5ms);
  ASSERT_TRUE(first.has_value());
  EXPECT_FALSE(missed);
  EXPECT_EQ(rtx_seq, 501u);

  auto cooldown = cache.build_rtx(0x1234u, 97, 0x55667788u, rtx_seq, true, missed, t0 + 20ms);
  EXPECT_FALSE(cooldown.has_value());
  EXPECT_FALSE(missed);

  auto missing = cache.build_rtx(0x9999u, 97, 0x55667788u, rtx_seq, true, missed, t0 + 40ms);
  EXPECT_FALSE(missing.has_value());
  EXPECT_TRUE(missed);
}

TEST(WebRtcTransportTest, AbsSendTimeUpdatesInPlaceWithoutGrowingPacket) {
  auto pkt = make_rtp_packet(96, false, 1, 90000, 0x12345678u, { 0x01, 0x02 });
  ASSERT_TRUE(webrtc::stamp_abs_send_time_extension(pkt, 4, 0x00112233u));
  ASSERT_EQ(pkt.size(), 22u);
  ASSERT_TRUE(webrtc::stamp_abs_send_time_extension(pkt, 4, 0x00AABBCCu));
  ASSERT_EQ(pkt.size(), 22u);
  EXPECT_EQ(std::to_integer<std::uint8_t>(pkt[17]), 0xAAu);
  EXPECT_EQ(std::to_integer<std::uint8_t>(pkt[18]), 0xBBu);
  EXPECT_EQ(std::to_integer<std::uint8_t>(pkt[19]), 0xCCu);
}

TEST(WebRtcTransportTest, NativeAbrIgnoresRttJitterAndDropsOnHighPacketLoss) {
  const std::string key = "webrtc-test-native-abr";
  abr::cleanup(key);

  abr::config_t cfg {};
  cfg.enabled = true;
  cfg.mode = abr::mode_e::BALANCED;
  cfg.min_bitrate_kbps = 2000;
  cfg.max_bitrate_kbps = 20000;
  cfg.client_min_kbps = 2000;
  cfg.client_max_kbps = 20000;
  abr::enable(key, cfg, 20000, "Desktop");

  // RTT jitter alone with zero packet loss must not trigger bitrate drops.
  const auto rtt_only = abr::process_feedback(key, abr::network_feedback_t {
    .packet_loss = 0.0,
    .rtt_ms = 250.0,
    .decode_fps = 60.0,
    .dropped_frames = 0,
    .current_bitrate_kbps = 20000,
  });
  EXPECT_EQ(rtt_only.new_bitrate_kbps, 0);

  // High packet loss (> 5%) immediately reduces bitrate by 30% (Foundation native policy).
  const auto high_loss = abr::process_feedback(key, abr::network_feedback_t {
    .packet_loss = 8.0,
    .rtt_ms = 12.0,
    .decode_fps = 60.0,
    .dropped_frames = 0,
    .current_bitrate_kbps = 20000,
  });
  EXPECT_EQ(high_loss.new_bitrate_kbps, 14000);
  EXPECT_EQ(high_loss.reason, "fallback: emergency_drop");

  abr::disable(key);
  const auto disabled = abr::process_feedback(key, abr::network_feedback_t {
    .packet_loss = 20.0,
    .rtt_ms = 50.0,
    .decode_fps = 30.0,
    .dropped_frames = 5,
    .current_bitrate_kbps = 14000,
  });
  EXPECT_EQ(disabled.new_bitrate_kbps, 0);
  abr::cleanup(key);
}

TEST(WebRtcTransportTest, ParseRtcpRembBpsDecodesStandardPacketAndValidatesSsrc) {
  std::vector<std::byte> pkt(24, std::byte { 0 });
  pkt[0] = static_cast<std::byte>(0x80u | 15u);
  pkt[1] = static_cast<std::byte>(206u);
  pkt[3] = static_cast<std::byte>(5u);
  pkt[12] = static_cast<std::byte>('R');
  pkt[13] = static_cast<std::byte>('E');
  pkt[14] = static_cast<std::byte>('M');
  pkt[15] = static_cast<std::byte>('B');
  pkt[16] = static_cast<std::byte>(1u);
  // 156250 * 2^6 = 10,000,000 bps
  pkt[17] = static_cast<std::byte>((6u << 2) | (156250u >> 16));
  pkt[18] = static_cast<std::byte>((156250u >> 8) & 0xFFu);
  pkt[19] = static_cast<std::byte>(156250u & 0xFFu);
  pkt[20] = static_cast<std::byte>(0x11u);
  pkt[21] = static_cast<std::byte>(0x22u);
  pkt[22] = static_cast<std::byte>(0x33u);
  pkt[23] = static_cast<std::byte>(0x44u);

  const auto matched = webrtc::parse_rtcp_remb_bps(pkt.data(), pkt.size(), 0x11223344u);
  ASSERT_TRUE(matched.has_value());
  EXPECT_EQ(*matched, 10'000'000ULL);
  EXPECT_FALSE(webrtc::parse_rtcp_remb_bps(pkt.data(), pkt.size(), 0x55667788u).has_value());
}

TEST(WebRtcTransportTest, AudioRtpClockResyncsAcrossSilenceGapAndWraparound) {
  const auto t0 = std::chrono::steady_clock::now();
  webrtc::audio_rtp_clock_t clock(0xFFFFFF00u, 100ms);
  const auto f0 = clock.next(10, t0);
  EXPECT_EQ(f0.timestamp, 0xFFFFFF00u);
  EXPECT_TRUE(f0.marker);

  const auto f1 = clock.next(10, t0 + 12ms);
  EXPECT_EQ(f1.timestamp, static_cast<std::uint32_t>(0xFFFFFF00u + 480u));
  EXPECT_FALSE(f1.marker);

  const auto f2 = clock.next(10, t0 + 1012ms);
  EXPECT_EQ(f2.timestamp, static_cast<std::uint32_t>(0xFFFFFF00u + 480u + 48000u));
  EXPECT_TRUE(f2.marker);
}

TEST(WebRtcTransportTest, NormalizeAudioSettingsAndControlStatsJson) {
  const auto high40 = webrtc::normalize_audio_settings(512, 60, true, false);
  EXPECT_EQ(high40.bitrate_kbps, 128);
  EXPECT_EQ(high40.packet_duration_ms, 40);

  const auto parsed = webrtc::parse_control_stats_json(
    R"({"rttMs":null,"lossPct":"bad","jitterMs":1.5,"bitrateMbps":12.5,"videoWidth":1920,"videoHeight":"bad"})");
  ASSERT_TRUE(parsed.has_value());
  EXPECT_DOUBLE_EQ(parsed->rtt_ms, 0.0);
  EXPECT_DOUBLE_EQ(parsed->jitter_ms, 1.5);
  EXPECT_EQ(parsed->video_width, 1920);
  EXPECT_EQ(parsed->video_height, 0);
  EXPECT_FALSE(webrtc::parse_control_stats_json("{broken").has_value());
}

TEST(WebRtcTransportTest, IceAndPortRangeAndOriginValidation) {
  EXPECT_TRUE(webrtc::is_same_origin("https://localhost:47990", "localhost:47990"));
  EXPECT_FALSE(webrtc::is_same_origin("https://evil.example:47990", "localhost:47990"));

  const auto r1 = webrtc::parse_port_range("48100-48120");
  ASSERT_TRUE(r1.has_value());
  EXPECT_EQ(r1->begin, 48100);
  EXPECT_EQ(r1->end, 48120);
  EXPECT_FALSE(webrtc::parse_port_range("80-443").has_value());

  const auto [user, cred] = webrtc::generate_turn_rest_credentials("my-shared-secret", 1700000000, 3600, "lumen");
  EXPECT_EQ(user, "1700003600:lumen");
  EXPECT_EQ(cred, "QpnxArA9gwUccwY8NgU8kWBSJho=");

  const auto servers = webrtc::resolve_ice_servers(
    "stun:stun.example.com:3478, turn:u:p@turn.example.com:3478", "fallback", "pw", "coturn-secret", 1700000000);
  ASSERT_EQ(servers.size(), 2u);
  EXPECT_FALSE(servers[0].is_turn);
  EXPECT_TRUE(servers[1].is_turn);
  EXPECT_EQ(servers[1].username, "1700003600:lumen");
}

#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
TEST(WebRtcTransportTest, InspectOfferSdpAndRejectUnsupportedCodecsWithoutThrowing) {
  const std::string vp8_sdp =
    "v=0\r\n"
    "o=- 987654 2 IN IP4 127.0.0.1\r\n"
    "s=-\r\n"
    "t=0 0\r\n"
    "m=video 9 UDP/TLS/RTP/SAVPF 120\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "a=mid:0\r\n"
    "a=recvonly\r\n"
    "a=extmap:2 http://www.webrtc.org/experiments/rtp-hdrext/abs-send-time\r\n"
    "a=rtpmap:120 VP8/90000\r\n";

  const auto inspected = webrtc::inspect_offer_sdp(vp8_sdp);
  EXPECT_TRUE(inspected.valid);
  EXPECT_TRUE(inspected.has_video);
  EXPECT_EQ(inspected.h264_pt, -1);

  webrtc::offer_request_t req {};
  req.sdp = vp8_sdp;
  const auto resp = webrtc::create_session(req);
  EXPECT_FALSE(resp.ok);
  EXPECT_EQ(resp.status_code, 400);
}
#endif

TEST(ClipboardWireTest, RoundTripsInlineAndSpillsLargePayloadsToBlobStore) {
  const std::string text = "Hello \xE4\xB8\xAD\xE6\x96\x87";
  const auto small_frames = webrtc::clipboard_wire::encode_text_frames(text, 0x12345678u);
  ASSERT_EQ(small_frames.size(), 1u);
  const auto decoded = webrtc::clipboard_wire::decode_frame(small_frames.front());
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->kind, webrtc::clipboard_wire::kind_e::text);
  EXPECT_EQ(decoded->token, 0x12345678u);
  EXPECT_EQ(std::string(decoded->payload.begin(), decoded->payload.end()), text);

  // Payload > 60 KiB spills into clipboard_blob_store as kind=ref JSON.
  std::vector<std::uint8_t> large_png(70 * 1024, 0x5Au);
  const auto large_frames = webrtc::clipboard_wire::encode_image_frames(large_png, 77u);
  ASSERT_EQ(large_frames.size(), 1u);
  const auto ref_decoded = webrtc::clipboard_wire::decode_frame(large_frames.front());
  ASSERT_TRUE(ref_decoded.has_value());
  EXPECT_EQ(ref_decoded->kind, webrtc::clipboard_wire::kind_e::ref);
  EXPECT_EQ(ref_decoded->token, 77u);
  EXPECT_EQ(webrtc::clipboard_wire::kMaxBlobBytes, clipboard_blob_store::kMaxBlobBytes);
}

TEST(WebRtcTransportTest, RtpTimestampUnwrapperSurvives32BitWraparound) {
  webrtc::rtp_timestamp_unwrapper_t unwrapper(48000u);
  EXPECT_EQ(unwrapper.to_timestamp_ms(0xFFFFFFC0u), 0u);
  // +960 samples (20 ms) wraps across 2^32 boundary cleanly.
  EXPECT_EQ(unwrapper.to_timestamp_ms(0x00000380u), 20u);
  // +960 samples (40 ms).
  EXPECT_EQ(unwrapper.to_timestamp_ms(0x00000740u), 40u);
  // Slightly out-of-order earlier packet (480 samples = 10ms behind head) yields 30ms without resetting.
  EXPECT_EQ(unwrapper.to_timestamp_ms(0x00000560u), 30u);
  // Next in-order packet continues from 40ms -> 60ms.
  EXPECT_EQ(unwrapper.to_timestamp_ms(0x00000B00u), 60u);
}

TEST(WebRtcTransportTest, SanitizeClientIdAndNormalizeCustomScreenMode) {
  EXPECT_EQ(webrtc::sanitize_client_id("  550e8400-e29b-41d4-a716-446655440000  "),
            "550e8400-e29b-41d4-a716-446655440000");
  EXPECT_EQ(webrtc::sanitize_client_id("web_client-01"), "web_client-01");
  EXPECT_TRUE(webrtc::sanitize_client_id("").empty());
  EXPECT_TRUE(webrtc::sanitize_client_id("short").empty());
  EXPECT_TRUE(webrtc::sanitize_client_id("../bad/path").empty());
  EXPECT_TRUE(webrtc::sanitize_client_id("has space 1234").empty());
  EXPECT_TRUE(webrtc::sanitize_client_id(std::string(65, 'a')).empty());

  const auto id_persisted = webrtc::resolve_launch_identity("browser-client-1234", "fallback-session-uuid");
  EXPECT_EQ(id_persisted.client_cert_uuid, "browser-client-1234");
  EXPECT_EQ(id_persisted.client_name, "Web-browser-");
  EXPECT_EQ(id_persisted.unique_id, "webrtc-browser-client-1234");

  const auto id_fallback = webrtc::resolve_launch_identity("bad!", "fallback-session-uuid");
  EXPECT_EQ(id_fallback.client_cert_uuid, "fallback-session-uuid");
  EXPECT_EQ(id_fallback.client_name, "Web-fallback");
  EXPECT_EQ(id_fallback.unique_id, "webrtc-fallback-session-uuid");

  EXPECT_EQ(webrtc::normalize_custom_screen_mode(-1), -1);
  EXPECT_EQ(webrtc::normalize_custom_screen_mode(0), 0);
  EXPECT_EQ(webrtc::normalize_custom_screen_mode(3), 3);
  EXPECT_EQ(webrtc::normalize_custom_screen_mode(4), 4);
  EXPECT_EQ(webrtc::normalize_custom_screen_mode(-2), -1);
  EXPECT_EQ(webrtc::normalize_custom_screen_mode(5), -1);
}

#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
TEST(WebRtcTransportTest, CreateSessionPropagatesClientIdUseVddAndCustomScreenMode) {
  const std::string h264_sdp =
    "v=0\r\n"
    "o=- 123456 2 IN IP4 127.0.0.1\r\n"
    "s=-\r\n"
    "t=0 0\r\n"
    "m=video 9 UDP/TLS/RTP/SAVPF 96\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "a=mid:0\r\n"
    "a=recvonly\r\n"
    "a=ice-ufrag:testufrag\r\n"
    "a=ice-pwd:testpassword123456789012\r\n"
    "a=fingerprint:sha-256 00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF\r\n"
    "a=setup:actpass\r\n"
    "a=rtpmap:96 H264/90000\r\n"
    "a=fmtp:96 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f\r\n";

  webrtc::offer_request_t req {};
  req.sdp = h264_sdp;
  req.codec = "h264";
  req.client_id = "stable-browser-id-001";
  req.use_vdd = true;
  req.custom_screen_mode = 3;

  webrtc_test_stubs::reset_release_stopped_host_session_calls();

  const auto resp = webrtc::create_session(req);
  ASSERT_TRUE(resp.ok) << resp.error;
  EXPECT_TRUE(resp.negotiated.use_vdd);
  EXPECT_EQ(resp.negotiated.custom_screen_mode, 3);

  const auto &captured = webrtc_test_stubs::last_launch_session();
  EXPECT_EQ(captured.client_cert_uuid, "stable-browser-id-001");
  EXPECT_EQ(captured.env_cert_uuid, "stable-browser-id-001");
  EXPECT_EQ(captured.unique_id, "webrtc-stable-browser-id-001");
  EXPECT_TRUE(captured.use_vdd);
  EXPECT_EQ(captured.custom_screen_mode, 3);
  EXPECT_TRUE(captured.enable_sops);
  EXPECT_EQ(captured.env_use_vdd, "true");
  EXPECT_EQ(captured.env_screen_mode, "3");

  // Wait for the async startup thread to mark host_prepared before testing stop_session teardown.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (webrtc::session_count() < 1 && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ASSERT_EQ(webrtc::session_count(), 1);

  EXPECT_TRUE(webrtc::stop_session(resp.session_id));
  EXPECT_EQ(webrtc_test_stubs::release_stopped_host_session_calls(), 1);
  EXPECT_FALSE(webrtc::stop_session(resp.session_id));
  EXPECT_EQ(webrtc_test_stubs::release_stopped_host_session_calls(), 1);
}

TEST(WebRtcTransportTest, CreateSessionDoesNotNegotiateRembOrAbsSendTime) {
  const std::string h264_remb_sdp =
    "v=0\r\n"
    "o=- 123457 2 IN IP4 127.0.0.1\r\n"
    "s=-\r\n"
    "t=0 0\r\n"
    "m=video 9 UDP/TLS/RTP/SAVPF 96\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "a=mid:0\r\n"
    "a=recvonly\r\n"
    "a=ice-ufrag:testufrag\r\n"
    "a=ice-pwd:testpassword123456789012\r\n"
    "a=fingerprint:sha-256 00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF\r\n"
    "a=setup:actpass\r\n"
    "a=extmap:2 http://www.webrtc.org/experiments/rtp-hdrext/abs-send-time\r\n"
    "a=rtpmap:96 H264/90000\r\n"
    "a=rtcp-fb:96 goog-remb\r\n"
    "a=fmtp:96 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f\r\n";

  for (const bool enable_abr : {false, true}) {
    webrtc::offer_request_t req {};
    req.sdp = h264_remb_sdp;
    req.codec = "h264";
    req.enable_abr = enable_abr;
    const auto resp = webrtc::create_session(req);
    ASSERT_TRUE(resp.ok) << resp.error;
    EXPECT_FALSE(resp.negotiated.remb);
    EXPECT_EQ(resp.sdp.find("goog-remb"), std::string::npos);
    EXPECT_EQ(resp.sdp.find("abs-send-time"), std::string::npos);
    EXPECT_TRUE(webrtc::stop_session(resp.session_id));
  }
}

TEST(WebRtcTransportTest, DeferredPacketizationAvoidsRtpSequenceHolesOnSkippedFrame) {
  auto built = webrtc::create_video_rtp_packetizer(webrtc::video_rtp_packetizer_config_t {
    .use_hevc = false,
    .codec = webrtc::video_codec_e::h264,
    .ssrc = 0x12345678u,
    .cname = "test-video",
    .payload_type = 96,
    .packetsize = 1120,
  });
  ASSERT_NE(built.packetizer, nullptr);

  // Annex-B H.264 IDR + P-frame payloads.
  const std::vector<std::uint8_t> frame_a = { 0x00, 0x00, 0x00, 0x01, 0x65, 0xAA, 0xBB, 0xCC, 0xDD };
  const std::vector<std::uint8_t> frame_b = { 0x00, 0x00, 0x00, 0x01, 0x41, 0x11, 0x22, 0x33, 0x44 };

  const auto pkts_a = webrtc::packetize_video_frame(*built.packetizer, 96, 90000u, frame_a.data(), frame_a.size());
  ASSERT_FALSE(pkts_a.empty());
  const auto last_seq_a = read_u16_be(*pkts_a.back(), 2);

  // An intermediate dropped frame is never packetized; next transmitted frame stays strictly contiguous.
  const auto pkts_b = webrtc::packetize_video_frame(*built.packetizer, 96, 93000u, frame_b.data(), frame_b.size());
  ASSERT_FALSE(pkts_b.empty());
  const auto first_seq_b = read_u16_be(*pkts_b.front(), 2);
  EXPECT_EQ(first_seq_b, static_cast<std::uint16_t>(last_seq_a + 1u));
}
#endif

TEST(WebRtcTransportTest, PacerBacklogOomGuardAllows8192PacketsWithoutFalseDrop) {
  EXPECT_EQ(webrtc::kWebRtcPacerMaxQueuedPackets, 8192u);
  EXPECT_EQ(webrtc::kWebRtcIdrThrottleInterval, 150ms);

  // Back-to-back noise scene-cuts (~4000-8192 packets) within 120ms head age must not false-drop.
  EXPECT_FALSE(webrtc::is_pacer_backlog_exceeded(4096, 30ms, 120ms, webrtc::kWebRtcPacerMaxQueuedPackets));
  EXPECT_FALSE(webrtc::is_pacer_backlog_exceeded(8192, 10ms, 120ms, webrtc::kWebRtcPacerMaxQueuedPackets));
  EXPECT_TRUE(webrtc::is_pacer_backlog_exceeded(8193, 1ms, 120ms, webrtc::kWebRtcPacerMaxQueuedPackets));
  EXPECT_TRUE(webrtc::is_pacer_backlog_exceeded(100, 121ms, 120ms, webrtc::kWebRtcPacerMaxQueuedPackets));
}

TEST(WebRtcTransportTest, FrameAwarePacerSmallFramesUnpacedAndPreemptedWhenNextWaiting) {
  // Small frames <= 24 KB send immediately with zero sleeps.
  const auto small = webrtc::plan_webrtc_frame_pacing(16, 19 * 1024, 30000, 60, false);
  EXPECT_FALSE(small.paced);
  EXPECT_EQ(small.chunk_packets, 16u);

  const auto boundary = webrtc::plan_webrtc_frame_pacing(20, webrtc::kWebRtcPacerUnpacedThresholdBytes, 30000, 60, false);
  EXPECT_FALSE(boundary.paced);
  EXPECT_EQ(boundary.chunk_packets, 20u);

  // Single-packet frames never pace.
  const auto single = webrtc::plan_webrtc_frame_pacing(1, 32 * 1024, 30000, 60, false);
  EXPECT_FALSE(single.paced);
  EXPECT_EQ(single.chunk_packets, 1u);

  // Medium frames within 2x avg_frame_bytes (30 Mbps @ 60fps -> ~125 KB) preempt immediately when next frame is queued.
  const auto preempted = webrtc::plan_webrtc_frame_pacing(80, 96 * 1024, 30000, 60, true);
  EXPECT_FALSE(preempted.paced);
  EXPECT_EQ(preempted.chunk_packets, 80u);

  // Low-bitrate WAN (5 Mbps @ 60fps, avg ~10.4 KB): preemption budget stays bounded at 24 KB so
  // a 96 KB IDR is NOT flushed unpaced at line rate just because the next P-frame arrived;
  // it spreads across the full 25ms max-spread cap (~31.5 Mbps, well below the 350 Mbps ceiling).
  const auto wan_waiting = webrtc::plan_webrtc_frame_pacing(
    80, 96 * 1024, 5000, 60, true, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), false, true
  );
  EXPECT_TRUE(wan_waiting.paced);
  EXPECT_EQ(wan_waiting.preempt_flush_bytes, webrtc::kWebRtcPacerUnpacedThresholdBytes);
  EXPECT_EQ(wan_waiting.target_spread, webrtc::kWebRtcPacerMaxFrameSpread);
  EXPECT_LE(wan_waiting.rate_bps, 35'000'000ULL);

  // Oversized bursts (> 256 KB) still enforce pacing even on high-bitrate links when a next frame is queued.
  const auto oversized_waiting = webrtc::plan_webrtc_frame_pacing(500, 600 * 1024, 30000, 60, true);
  EXPECT_TRUE(oversized_waiting.paced);
  EXPECT_LE(oversized_waiting.rate_bps, webrtc::webrtc_lossy_wire_rate_ceiling_bps(30000));

  // Defensive bounds: unpaced_threshold_bytes > 192 KB must not invert std::clamp bounds, and
  // bitrate_kbps == 0 safely clamps to the 1 Mbps floor.
  const auto large_thresh = webrtc::plan_webrtc_frame_pacing(
    260, 300 * 1024, 30000, 60, false, 384 * 1024,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_FALSE(large_thresh.paced);
  EXPECT_EQ(large_thresh.preempt_flush_bytes, 384u * 1024u);

  const auto zero_bitrate = webrtc::plan_webrtc_frame_pacing(40, 48 * 1024, 0, 60, false);
  EXPECT_TRUE(zero_bitrate.paced);
  EXPECT_EQ(zero_bitrate.rate_bps, 1'000'000ULL * webrtc::kWebRtcPacerLossyBurstMultiplier);
  EXPECT_EQ(zero_bitrate.target_spread, webrtc::webrtc_wire_budget_duration(48 * 1024, zero_bitrate.rate_bps));
}

TEST(WebRtcTransportTest, FrameAwarePacerScalesProportionallyAcrossWanAndHighBitrateLan) {
  // Low-bitrate WAN (5 Mbps @ 60fps): NO 240/350 Mbps hard floor!
  // Lossy path paces at 5x = 25 Mbps; 40 KB frame spreads ~13.1ms (no line-rate blast).
  const auto wan_lossy = webrtc::plan_webrtc_frame_pacing(34, 40 * 1024, 5000, 60, false);
  EXPECT_TRUE(wan_lossy.paced);
  EXPECT_EQ(wan_lossy.rate_bps, 25'000'000ULL);
  EXPECT_GE(wan_lossy.target_spread, 12ms);
  EXPECT_LE(wan_lossy.target_spread, 15ms);

  // Clean low-bitrate WAN (5 Mbps @ 60fps, avg ~10.4 KB): clean unpaced threshold stays 24 KB
  // (does not inflate to 64 KB), and 40 KB burst paces proportionally at 8x = 40 Mbps (~8.2ms).
  const auto wan_clean = webrtc::plan_webrtc_frame_pacing(
    34, 40 * 1024, 5000, 60, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_TRUE(wan_clean.paced);
  EXPECT_EQ(wan_clean.rate_bps, 40'000'000ULL);
  EXPECT_GE(wan_clean.target_spread, 7ms);
  EXPECT_LE(wan_clean.target_spread, 10ms);

  // Ultra-low-bitrate cellular (2 Mbps @ 30fps): 60 KB IDR clamps cleanly at 25ms max spread (~19.7 Mbps).
  const auto cellular_idr = webrtc::plan_webrtc_frame_pacing(
    50, 60 * 1024, 2000, 30, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), false, true
  );
  EXPECT_TRUE(cellular_idr.paced);
  EXPECT_EQ(cellular_idr.target_spread, webrtc::kWebRtcPacerMaxFrameSpread);
  EXPECT_LT(cellular_idr.rate_bps, 22'000'000ULL);

  // C02 (1080p60 15M, 31 KB avg): lossy steady P-frames (<= 1.25x avg = 39 KB) go unpaced,
  // while 60 KB spikes pace at 5x = 75 Mbps (~6.6ms <= frame_interval/2).
  const auto c02_steady = webrtc::plan_webrtc_frame_pacing(26, 31 * 1024, 15000, 60, false);
  EXPECT_FALSE(c02_steady.paced);
  const auto c02_spike = webrtc::plan_webrtc_frame_pacing(50, 60 * 1024, 15000, 60, false);
  EXPECT_TRUE(c02_spike.paced);
  EXPECT_GT(c02_spike.chunk_packets, 0u);
  EXPECT_LT(c02_spike.chunk_packets, 50u);
  EXPECT_EQ(c02_spike.rate_bps, 75'000'000ULL);
  EXPECT_LE(c02_spike.target_spread, 8334us);

  // C05 (1080p60 30M): lossy 84 KB spike (> 78 KB) paces at 5x = 150 Mbps (~4.6ms <= 350 Mbps ceiling).
  const auto c05_lossy = webrtc::plan_webrtc_frame_pacing(70, 84 * 1024, 30000, 60, false);
  EXPECT_TRUE(c05_lossy.paced);
  EXPECT_EQ(c05_lossy.rate_bps, 150'000'000ULL);
  EXPECT_LE(c05_lossy.rate_bps, webrtc::webrtc_lossy_wire_rate_ceiling_bps(30000));

  // Clean zero-loss path skips pacing for steady 62 KB C05 frames (<= 125 KB threshold)
  // while pacing 240 KB - 2.44 MB scene-cut spikes smoothly below Wi-Fi/LAN limits.
  const auto c05_clean_steady = webrtc::plan_webrtc_frame_pacing(
    52, 62 * 1024, 30000, 60, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_FALSE(c05_clean_steady.paced);
  EXPECT_EQ(c05_clean_steady.chunk_packets, 52u);

  const auto c05_clean_spike = webrtc::plan_webrtc_frame_pacing(
    200, 240 * 1024, 30000, 60, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_TRUE(c05_clean_spike.paced);
  EXPECT_EQ(c05_clean_spike.rate_bps, 240'000'000ULL);
  EXPECT_LE(c05_clean_spike.target_spread, 8334us);

  // 1.36 MB scene cut at 30M clean stays bounded at <= 16x target (480 Mbps, ~22.7ms <= 25ms cap).
  const auto c05_cut_1350k = webrtc::plan_webrtc_frame_pacing(
    1115, 1364451, 30000, 60, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_TRUE(c05_cut_1350k.paced);
  EXPECT_LE(c05_cut_1350k.rate_bps, 480'000'000ULL);
  EXPECT_LE(c05_cut_1350k.target_spread, webrtc::kWebRtcPacerMaxFrameSpread);

  // Extreme 2.44 MB monster scene-cut spike at 150M 120fps clean respects 900 Mbps wire ceiling (~21.7ms <= 25ms).
  const auto monster = webrtc::plan_webrtc_frame_pacing(
    1996, 2440000, 150000, 120, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_TRUE(monster.paced);
  EXPECT_LE(monster.target_spread, webrtc::kWebRtcPacerMaxFrameSpread);
  EXPECT_LE(monster.rate_bps, webrtc::kWebRtcPacerCleanMaxWireRateBps);

  EXPECT_EQ(webrtc::webrtc_wire_budget_duration(240 * 1024, c05_clean_spike.rate_bps), c05_clean_spike.target_spread);

  // S01 (4K60 60M, 125 KB avg): clean steady frames up to 192 KB send unpaced with zero sleeps.
  const auto s01_clean = webrtc::plan_webrtc_frame_pacing(
    110, 130 * 1024, 60000, 60, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_FALSE(s01_clean.paced);
  EXPECT_EQ(s01_clean.chunk_packets, 110u);

  // C10 / S04 (4K120 150M, 156 KB avg): clean steady frames up to 192 KB send unpaced (0 sleeps),
  // while 500 KB IDRs pace at the 900 Mbps clean wire ceiling (~4.55ms).
  const auto c10_steady = webrtc::plan_webrtc_frame_pacing(
    130, 156 * 1024, 150000, 120, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_FALSE(c10_steady.paced);
  EXPECT_EQ(c10_steady.chunk_packets, 130u);

  const auto c10_idr = webrtc::plan_webrtc_frame_pacing(
    420, 500 * 1024, 150000, 120, false, webrtc::kWebRtcPacerUnpacedThresholdBytes,
    std::chrono::duration_cast<std::chrono::microseconds>(webrtc::kWebRtcPacerMaxFrameSpread), true
  );
  EXPECT_TRUE(c10_idr.paced);
  EXPECT_EQ(c10_idr.rate_bps, webrtc::kWebRtcPacerCleanMaxWireRateBps);
  EXPECT_LE(c10_idr.target_spread, 5000us);

  // High-refresh 240fps 100M lossy: steady 50 KB frames (< 65 KB = 1.25x avg) go unpaced;
  // 150 KB spikes pace proportionally at 5x = 500 Mbps (~2.46ms <= 350-750M lossy ceiling).
  const auto fps240_steady = webrtc::plan_webrtc_frame_pacing(42, 50 * 1024, 100000, 240, false);
  EXPECT_FALSE(fps240_steady.paced);
  const auto fps240_spike = webrtc::plan_webrtc_frame_pacing(125, 150 * 1024, 100000, 240, false);
  EXPECT_TRUE(fps240_spike.paced);
  EXPECT_EQ(fps240_spike.rate_bps, 500'000'000ULL);
  EXPECT_LE(fps240_spike.target_spread, 2600us);

  // 4K120 150M lossy (S05 WATER): steady 156 KB frames go unpaced (<= 192 KB) so transient loss
  // never causes 7ms starvation on an 8.33ms budget; 300 KB spikes pace at 750 Mbps (~3.28ms).
  const auto s05_lossy_steady = webrtc::plan_webrtc_frame_pacing(130, 156 * 1024, 150000, 120, false);
  EXPECT_FALSE(s05_lossy_steady.paced);
  const auto s05_lossy_spike = webrtc::plan_webrtc_frame_pacing(250, 300 * 1024, 150000, 120, false);
  EXPECT_TRUE(s05_lossy_spike.paced);
  EXPECT_EQ(s05_lossy_spike.rate_bps, 750'000'000ULL);
  EXPECT_LE(s05_lossy_spike.target_spread, 4167us);
}

TEST(WebRtcTransportTest, LossStateHysteresisIgnoresSingleSmallNackAndRecoversInTwoSeconds) {
  webrtc::webrtc_loss_state_t state;
  const auto t0 = std::chrono::steady_clock::now();
  EXPECT_TRUE(state.is_loss_free(t0));

  // Single isolated tiny NACK (3 seqs) must NOT snap into lossy mode.
  state.on_nack(t0 + 100ms, 3);
  EXPECT_TRUE(state.is_loss_free(t0 + 200ms));

  // Second tiny NACK > 1.0s later still counts as isolated.
  state.on_nack(t0 + 1500ms, 3);
  EXPECT_TRUE(state.is_loss_free(t0 + 1600ms));

  // Two NACKs within 1.0s confirm congestion -> lossy for 2.0s, then clean again.
  state.on_nack(t0 + 2000ms, 3);
  EXPECT_FALSE(state.is_loss_free(t0 + 2100ms));
  EXPECT_FALSE(state.is_loss_free(t0 + 3900ms));
  EXPECT_TRUE(state.is_loss_free(t0 + 4001ms));

  // Single burst NACK >= 64 seqs confirms congestion immediately.
  state.on_nack(t0 + 5000ms, 64);
  EXPECT_FALSE(state.is_loss_free(t0 + 5100ms));
  EXPECT_TRUE(state.is_loss_free(t0 + 7001ms));

  // RR/stats loss < 2.0% ignored; >= 2.0% confirms congestion for 2.0s.
  state.on_loss_pct(t0 + 8000ms, 0.5);
  EXPECT_TRUE(state.is_loss_free(t0 + 8100ms));
  state.on_loss_pct(t0 + 8200ms, 2.0);
  EXPECT_FALSE(state.is_loss_free(t0 + 8300ms));
  EXPECT_TRUE(state.is_loss_free(t0 + 10201ms));
}

TEST(WebRtcTransportTest, WireCeilingWinsWhenFrameCannotFitInMaxSpread) {
  for (bool clean : {false, true}) {
    const auto plan = webrtc::plan_webrtc_frame_pacing(
      4500, 5000000, 150000, 120, false,
      webrtc::kWebRtcPacerUnpacedThresholdBytes, 25ms, clean, true
    );
    const auto ceiling = clean ? webrtc::kWebRtcPacerCleanMaxWireRateBps : webrtc::webrtc_lossy_wire_rate_ceiling_bps(150000);
    EXPECT_TRUE(plan.paced);
    EXPECT_LE(plan.rate_bps, ceiling);
    EXPECT_GE(plan.target_spread, webrtc::webrtc_wire_budget_duration(5000000, ceiling));
  }
}

TEST(WebRtcTransportTest, VideoRtpTimestampClockEnforcesStrictMonotonicityAcrossJitterAndWrap) {
  const auto t0 = std::chrono::steady_clock::time_point {} + 100s;
  webrtc::video_rtp_timestamp_clock_t clock(0xFFFFFF00u);
  EXPECT_FALSE(clock.epoch_set());

  const std::uint32_t ts0 = clock.next(t0);
  EXPECT_TRUE(clock.epoch_set());
  EXPECT_EQ(ts0, 0xFFFFFF00u);

  // Normal +10ms = +900 ticks (wraps cleanly across 32-bit boundary).
  const std::uint32_t ts1 = clock.next(t0 + 10ms);
  EXPECT_EQ(static_cast<std::int32_t>(ts1 - ts0), 900);

  // Duplicate timestamp must strictly advance by +1 tick.
  const std::uint32_t ts2 = clock.next(t0 + 10ms);
  EXPECT_EQ(static_cast<std::int32_t>(ts2 - ts1), 1);

  // Backwards timestamp must never move backwards.
  const std::uint32_t ts3 = clock.next(t0 + 5ms);
  EXPECT_EQ(static_cast<std::int32_t>(ts3 - ts2), 1);

  // Next real frame at +20ms snaps right back to exact 90kHz clock (+1800 from epoch).
  const std::uint32_t ts4 = clock.next(t0 + 20ms);
  EXPECT_EQ(static_cast<std::int32_t>(ts4 - ts0), 1800);
}

TEST(WebRtcTransportTest, RtxReservationSurvivesQueueAndSendUntilSuccessfulHandoff) {
  using result = webrtc::rtx_queue_t::result;
  webrtc::rtx_queue_t q;
  const auto t = std::chrono::steady_clock::now();
  const auto rate = webrtc::webrtc_rtx_pacing_rate_bps(11300);
  std::uint16_t rtx_seq = 9;
  q.store(42, make_rtp_packet(96, true, 42, 90000, 11, {1, 2}));
  EXPECT_EQ(q.enqueue(42, rate, t), result::queued);
  EXPECT_EQ(q.enqueue(42, rate, t + 20ms), result::duplicate);
  auto pkt = q.take(t + 22ms, true, 97, 12, rtx_seq);
  ASSERT_TRUE(pkt);
  EXPECT_EQ(rtx_seq, 10);
  EXPECT_EQ(q.enqueue(42, rate, t + 24ms), result::duplicate);
  q.finish(*pkt, true, t + 25ms);
  EXPECT_EQ(q.enqueue(42, rate, t + 39ms), result::duplicate);
  EXPECT_EQ(q.enqueue(42, rate, t + 40ms), result::queued);
  pkt = q.take(t + 41ms, false, 0, 0, rtx_seq);
  ASSERT_TRUE(pkt);
  q.finish(*pkt, false, t + 42ms);
  EXPECT_EQ(q.enqueue(42, rate, t + 43ms), result::queued);
  EXPECT_EQ(q.duplicates.load(), 3u);
}

TEST(WebRtcTransportTest, RtxBurstHasIndependentWireAndAgeBudgetsAndRetiresOnIdr) {
  using result = webrtc::rtx_queue_t::result;
  webrtc::rtx_queue_t q;
  const auto t = std::chrono::steady_clock::now();
  const auto rate = webrtc::webrtc_rtx_pacing_rate_bps(11300);
  const std::vector<std::byte> data(1200);
  for (int i = 0; i < 900; ++i) {
    q.store(static_cast<std::uint16_t>(i), data);
    q.enqueue(static_cast<std::uint16_t>(i), rate, t);
  }
  EXPECT_GT(q.queued.load(), 0u);
  EXPECT_LT(q.queued.load(), 200u);
  EXPECT_LE(webrtc::webrtc_wire_budget_duration(q.queued.load() * (data.size() + 2), rate), webrtc::kWebRtcRtxQueueBudget);
  EXPECT_EQ(q.queued.load() + q.dropped.load(), 900u);
  EXPECT_LE(webrtc::webrtc_wire_budget_duration(q.chunk_budget(rate) + data.size(), rate), 3ms);
  std::uint16_t seq = 0;
  EXPECT_FALSE(q.take(t + 33ms, false, 0, 0, seq));
  EXPECT_EQ(q.enqueue(1, rate, t + 34ms), result::queued);
  q.reset(false);
  EXPECT_TRUE(q.empty());
  EXPECT_EQ(q.enqueue(1, rate, t + 35ms), result::dropped);
  q.reset(true);
  q.store(900, data);
  EXPECT_EQ(q.enqueue(1, rate, t + 36ms), result::dropped);
  EXPECT_EQ(q.enqueue(900, rate, t + 36ms), result::queued);
  auto next = q.take(t + 37ms, false, 0, 0, seq);
  ASSERT_TRUE(next);
  EXPECT_EQ(next->seq, 900);
}

TEST(WebRtcTransportTest, RtxPacingBudgetScalesWithBitrateAndCapsAtLossyCeiling) {
  // Low-bitrate WAN (5 Mbps): RTX paces at 5x = 25 Mbps (no hardcoded 250 Mbps blast).
  EXPECT_EQ(webrtc::webrtc_rtx_pacing_rate_bps(5000), 25'000'000ULL);
  // 30 Mbps LAN: RTX paces at 5x = 150 Mbps.
  EXPECT_EQ(webrtc::webrtc_rtx_pacing_rate_bps(30000), 150'000'000ULL);
  // High-bitrate 150 Mbps: RTX caps at kWebRtcPacerLossyMaxWireRateBps (750 Mbps).
  EXPECT_EQ(webrtc::webrtc_rtx_pacing_rate_bps(150000), webrtc::kWebRtcPacerLossyMaxWireRateBps);
  // Lossy ceiling clamps proportionally between 350 Mbps and 750 Mbps.
  EXPECT_EQ(webrtc::webrtc_lossy_wire_rate_ceiling_bps(30000), webrtc::kWebRtcPacerLossyMinWireRateBps);
  EXPECT_EQ(webrtc::webrtc_lossy_wire_rate_ceiling_bps(100000), 500'000'000ULL);
  EXPECT_EQ(webrtc::webrtc_lossy_wire_rate_ceiling_bps(150000), webrtc::kWebRtcPacerLossyMaxWireRateBps);

  // Wire serialization duration helper
  EXPECT_EQ(webrtc::webrtc_wire_budget_duration(0, 20'000'000ULL), 0ns);
  EXPECT_EQ(webrtc::webrtc_wire_budget_duration(24 * 1024, 0), 0ns);
  // 24 KB at 20 Mbps = 24576 * 8 / 20e6 = 9.8304ms
  EXPECT_EQ(webrtc::webrtc_wire_budget_duration(24 * 1024, 20'000'000ULL), 9'830'400ns);
}

TEST(WebRtcTransportTest, RtxCacheCapacityCoversLargeBurstWindowWithoutEviction) {
  EXPECT_EQ(webrtc::kWebRtcRtxCacheCapacity, 4096u);
  EXPECT_EQ(webrtc::kWebRtcRtxCooldown, 15ms);

  webrtc::rtx_cache_t cache(webrtc::kWebRtcRtxCacheCapacity, webrtc::kWebRtcRtxCooldown);
  const auto t0 = std::chrono::steady_clock::time_point {} + 10s;

  // Store 3500 packets spanning 16-bit sequence wraparound (2 back-to-back ~2MB spikes).
  constexpr std::uint16_t kStartSeq = 64000u;
  constexpr std::size_t kBurstPackets = 3500u;
  for (std::size_t i = 0; i < kBurstPackets; ++i) {
    const auto seq = static_cast<std::uint16_t>(kStartSeq + i);
    cache.store(seq, make_rtp_packet(96, false, seq, 90000u + static_cast<std::uint32_t>(i), 0x11223344u, { 0x42 }), t0);
  }

  std::uint16_t rtx_seq = 1u;
  bool missed = false;
  auto first_hit = cache.build_rtx(kStartSeq, 97, 0x55667788u, rtx_seq, true, missed, t0 + 1ms);
  ASSERT_TRUE(first_hit.has_value());
  EXPECT_FALSE(missed);
  EXPECT_EQ(read_u16_be(*first_hit, 12), kStartSeq);

  // Cooldown suppresses duplicate within 15ms, then allows fast retry.
  auto suppressed = cache.build_rtx(kStartSeq, 97, 0x55667788u, rtx_seq, true, missed, t0 + 5ms);
  EXPECT_FALSE(suppressed.has_value());
  EXPECT_FALSE(missed);

  auto retried = cache.build_rtx(kStartSeq, 97, 0x55667788u, rtx_seq, true, missed, t0 + 1ms + webrtc::kWebRtcRtxCooldown);
  ASSERT_TRUE(retried.has_value());
  EXPECT_FALSE(missed);

  const auto last_seq = static_cast<std::uint16_t>(kStartSeq + kBurstPackets - 1u);
  auto last_hit = cache.build_rtx(last_seq, 97, 0x55667788u, rtx_seq, true, missed, t0 + 2ms);
  ASSERT_TRUE(last_hit.has_value());
  EXPECT_FALSE(missed);
  EXPECT_EQ(read_u16_be(*last_hit, 12), last_seq);
}

TEST(WebRtcTransportTest, RembPathRemovedNegotiatedDefaultsFalse) {
  webrtc::negotiated_params_t params {};
  EXPECT_FALSE(params.remb);
}

#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
TEST(WebRtcTransportTest, LibjuiceDscpToggleUpdatesGlobalState) {
  const int initial = juice_get_dscp_tagging_enabled();
  juice_set_dscp_tagging_enabled(0);
  EXPECT_EQ(juice_get_dscp_tagging_enabled(), 0);
  juice_set_dscp_tagging_enabled(1);
  EXPECT_EQ(juice_get_dscp_tagging_enabled(), 1);
  juice_set_dscp_tagging_enabled(initial);
}
#endif

TEST(WebRtcTransportTest, StartupIdrReinforcerHandlesColdStartRacesAndBoundsDispatches) {
  // Ordering A: video track opens BEFORE stream::session::start finishes.
  {
    webrtc::startup_idr_reinforcer_t r(250ms, 200ms, 550ms);
    const auto a_open = r.on_video_open();
    EXPECT_FALSE(a_open.request_idr_now);
    EXPECT_TRUE(a_open.schedule_delays.empty());

    const auto a_start = r.on_stream_started();
    EXPECT_TRUE(a_start.request_idr_now);
    ASSERT_EQ(a_start.schedule_delays.size(), 2u);
    const auto pre_gen = r.generation();

    const auto a_idr = r.on_first_idr_sent();
    EXPECT_TRUE(a_idr.cancel_timers);
    ASSERT_EQ(a_idr.schedule_delays.size(), 2u);
    EXPECT_EQ(a_idr.schedule_delays[0], 200ms);
    EXPECT_EQ(a_idr.schedule_delays[1], 550ms);
    const auto post_gen = r.generation();
    EXPECT_NE(post_gen, pre_gen);

    EXPECT_FALSE(r.on_timer_fired(pre_gen).request_idr_now);
    EXPECT_EQ(r.reinforcements_dispatched(), 0u);

    EXPECT_TRUE(r.on_timer_fired(post_gen).request_idr_now);
    EXPECT_TRUE(r.on_timer_fired(post_gen).request_idr_now);
    EXPECT_EQ(r.reinforcements_dispatched(), 2u);

    const auto a_idr2 = r.on_first_idr_sent();
    EXPECT_FALSE(a_idr2.request_idr_now);
    EXPECT_TRUE(a_idr2.schedule_delays.empty());
  }

  // Ordering B: stream starts before video track opens, client confirms early via stats.
  {
    webrtc::startup_idr_reinforcer_t r(250ms, 200ms, 550ms);
    EXPECT_TRUE(r.on_stream_started().schedule_delays.empty());
    const auto a_open = r.on_video_open();
    ASSERT_EQ(a_open.schedule_delays.size(), 2u);

    const auto a_idr = r.on_first_idr_sent();
    ASSERT_EQ(a_idr.schedule_delays.size(), 2u);
    const auto post_gen = r.generation();

    const auto a_confirm = r.on_client_confirmed();
    EXPECT_TRUE(a_confirm.cancel_timers);
    EXPECT_TRUE(r.confirmed());

    EXPECT_FALSE(r.on_timer_fired(post_gen).request_idr_now);
    EXPECT_EQ(r.reinforcements_dispatched(), 0u);
  }

  // Close cancels all timers and prevents any further IDR dispatches.
  {
    webrtc::startup_idr_reinforcer_t r(250ms, 200ms, 550ms);
    (void) r.on_stream_started();
    (void) r.on_video_open();
    const auto gen = r.generation();
    const auto a_close = r.on_close();
    EXPECT_TRUE(a_close.cancel_timers);
    EXPECT_FALSE(r.on_timer_fired(gen).request_idr_now);
    EXPECT_TRUE(r.on_first_idr_sent().schedule_delays.empty());
  }
}

TEST(WebRtcTransportTest, PacerWaiterSupportsInterruptibleWakeAndSubMillisecondTimeout) {
  webrtc::pacer_waiter_t waiter;
  std::mutex mtx;

  // 1. Timed wait expires cleanly when predicate stays false.
  {
    std::unique_lock lk { mtx };
    const auto start = std::chrono::steady_clock::now();
    const bool pred_met = waiter.wait_until(lk, start + 2ms, []() { return false; });
    const auto elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_FALSE(pred_met);
    EXPECT_GE(elapsed, 1500us);
    EXPECT_LT(elapsed, 50ms);
  }

  // 2. Interruptible wake breaks out of a long timed wait immediately without waiting for timeout.
  {
    bool ready = false;
    std::thread producer([&]() {
      std::this_thread::sleep_for(5ms);
      {
        std::lock_guard lg { mtx };
        ready = true;
      }
      waiter.notify_one();
    });

    std::unique_lock lk { mtx };
    const auto start = std::chrono::steady_clock::now();
    const bool pred_met = waiter.wait_until(lk, start + 500ms, [&]() { return ready; });
    const auto elapsed = std::chrono::steady_clock::now() - start;
    lk.unlock();
    producer.join();

    EXPECT_TRUE(pred_met);
    EXPECT_LT(elapsed, 150ms);
  }

  // 3. Spurious/unrelated notify while predicate stays false still waits until deadline.
  {
    std::thread spawner([&]() {
      std::this_thread::sleep_for(2ms);
      waiter.notify_one();
    });

    std::unique_lock lk { mtx };
    const auto start = std::chrono::steady_clock::now();
    const bool pred_met = waiter.wait_until(lk, start + 10ms, []() { return false; });
    const auto elapsed = std::chrono::steady_clock::now() - start;
    lk.unlock();
    spawner.join();

    EXPECT_FALSE(pred_met);
    EXPECT_GE(elapsed, 8ms);
  }

  // 4. Idle wait wakes promptly via notify_all().
  {
    bool stopped = false;
    std::thread stopper([&]() {
      std::this_thread::sleep_for(5ms);
      {
        std::lock_guard lg { mtx };
        stopped = true;
      }
      waiter.notify_all();
    });

    std::unique_lock lk { mtx };
    const auto start = std::chrono::steady_clock::now();
    waiter.wait(lk, [&]() { return stopped; });
    const auto elapsed = std::chrono::steady_clock::now() - start;
    lk.unlock();
    stopper.join();

    EXPECT_TRUE(stopped);
    EXPECT_LT(elapsed, 150ms);
  }

  // 5. Idle wait wakes promptly via notify_one(), and sub-millisecond wait_until returns cleanly.
  {
    bool woken = false;
    std::thread waker([&]() {
      std::this_thread::sleep_for(3ms);
      {
        std::lock_guard lg { mtx };
        woken = true;
      }
      waiter.notify_one();
    });

    std::unique_lock lk { mtx };
    waiter.wait(lk, [&]() { return woken; });
    EXPECT_TRUE(woken);

    const auto sub_start = std::chrono::steady_clock::now();
    const bool sub_met = waiter.wait_until(lk, sub_start + 400us, []() { return false; });
    const auto sub_elapsed = std::chrono::steady_clock::now() - sub_start;
    lk.unlock();
    waker.join();
    EXPECT_FALSE(sub_met);
    EXPECT_LT(sub_elapsed, 50ms);
  }

#ifdef _WIN32
  EXPECT_TRUE(waiter.high_resolution());
#endif
}

#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
TEST(WebRtcTransportTest, ExactVideoRtpPacketCountMatchesLibDataChannelPacketizer) {
  auto make_annexb = [](const std::vector<std::vector<std::uint8_t>> &nalus) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i < nalus.size(); ++i) {
      if (i % 2 == 0) {
        out.insert(out.end(), {0x00, 0x00, 0x00, 0x01});
      } else {
        out.insert(out.end(), {0x00, 0x00, 0x01});
      }
      out.insert(out.end(), nalus[i].begin(), nalus[i].end());
    }
    return out;
  };

  for (const int mtu : {1120, 1200}) {
    for (const auto codec : {webrtc::video_codec_e::h264, webrtc::video_codec_e::hevc}) {
      auto built = webrtc::create_video_rtp_packetizer(webrtc::video_rtp_packetizer_config_t {
        .use_hevc = (codec == webrtc::video_codec_e::hevc),
        .codec = codec,
        .ssrc = 0x12345678u,
        .cname = "test",
        .payload_type = 96,
        .packetsize = mtu,
      });
      ASSERT_TRUE(built.packetizer);

      for (const std::size_t slice_size : {std::size_t {64}, std::size_t {1119}, std::size_t {1120}, std::size_t {1121}, std::size_t {1199}, std::size_t {1200}, std::size_t {1201}, std::size_t {2399}, std::size_t {2400}, std::size_t {2401}, std::size_t {35000}}) {
        std::vector<std::uint8_t> param_set(24, 0x42);
        std::vector<std::uint8_t> slice(slice_size, 0x55);
        if (codec == webrtc::video_codec_e::hevc) {
          param_set[0] = 0x42;
          param_set[1] = 0x01;
          slice[0] = 0x26;
          slice[1] = 0x01;
        } else {
          param_set[0] = 0x67;
          slice[0] = 0x65;
        }
        const auto frame = make_annexb({param_set, slice});
        const auto exact = webrtc::count_video_rtp_packets(codec, frame.data(), frame.size(), mtu);
        const auto actual = webrtc::packetize_video_frame(*built.packetizer, 96, 90000, frame.data(), frame.size());
        EXPECT_EQ(exact, actual.size()) << "codec=" << static_cast<int>(codec)
                                        << " mtu=" << mtu << " slice_size=" << slice_size;
      }
    }

    auto av1_built = webrtc::create_video_rtp_packetizer(webrtc::video_rtp_packetizer_config_t {
      .use_hevc = false,
      .codec = webrtc::video_codec_e::av1,
      .ssrc = 0x87654321u,
      .cname = "test-av1",
      .payload_type = 98,
      .packetsize = mtu,
    });
    ASSERT_TRUE(av1_built.packetizer);
    std::vector<std::uint8_t> av1_tu = {0x12, 0x00};
    av1_tu.push_back(0x0A);
    av1_tu.push_back(8);
    av1_tu.insert(av1_tu.end(), 8, 0x11);
    av1_tu.push_back(0x32);
    av1_tu.push_back(0xB8);
    av1_tu.push_back(0x17);
    av1_tu.insert(av1_tu.end(), 3000, 0x22);
    const auto av1_exact = webrtc::count_video_rtp_packets(webrtc::video_codec_e::av1, av1_tu.data(), av1_tu.size(), mtu);
    const auto av1_actual = webrtc::packetize_video_frame(*av1_built.packetizer, 98, 90000, av1_tu.data(), av1_tu.size());
    EXPECT_EQ(av1_exact, av1_actual.size()) << "av1 mtu=" << mtu;
  }
}
#endif

TEST(WebRtcTransportTest, OversizedIdrGuardStepsDownBitrateAndRestoresOnCompliantIdr) {
  static_assert(webrtc::kWebRtcMaxReceiverFramePackets <= 1850);
  static_assert(webrtc::kWebRtcMaxReceiverFramePackets >= 1600);

  const auto t0 = std::chrono::steady_clock::time_point {} + 10s;
  webrtc::oversized_idr_guard_t guard {1800, 2000, 3, 3000ms};

  const auto ok0 = guard.on_frame(true, 1500, 80000, t0);
  EXPECT_FALSE(ok0.drop_oversized_idr);
  EXPECT_EQ(ok0.apply_bitrate_kbps, 0);
  EXPECT_FALSE(guard.backoff_active());

  const auto b1 = guard.on_frame(true, 2100, 80000, t0 + 16ms);
  EXPECT_TRUE(b1.drop_oversized_idr);
  EXPECT_TRUE(b1.request_idr);
  EXPECT_EQ(b1.apply_bitrate_kbps, 40000);
  EXPECT_FALSE(b1.restoring_bitrate);
  EXPECT_TRUE(guard.backoff_active());

  const auto b2 = guard.on_frame(true, 1950, 40000, t0 + 180ms);
  EXPECT_TRUE(b2.drop_oversized_idr);
  EXPECT_EQ(b2.apply_bitrate_kbps, 20000);

  const auto rec = guard.on_frame(true, 950, 20000, t0 + 340ms);
  EXPECT_FALSE(rec.drop_oversized_idr);
  EXPECT_TRUE(rec.restoring_bitrate);
  EXPECT_EQ(rec.apply_bitrate_kbps, 80000);
  EXPECT_FALSE(guard.backoff_active());

  const auto b_timeout = guard.on_frame(true, 2200, 60000, t0 + 1000ms);
  EXPECT_EQ(b_timeout.apply_bitrate_kbps, 30000);
  const auto restored = guard.on_frame(false, 100, 30000, t0 + 4000ms);
  EXPECT_TRUE(restored.restoring_bitrate);
  EXPECT_EQ(restored.apply_bitrate_kbps, 60000);
  EXPECT_FALSE(guard.backoff_active());

  (void) guard.on_frame(true, 2200, 60000, t0 + 5000ms);
  guard.cancel();
  EXPECT_FALSE(guard.backoff_active());
}

#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
TEST(WebRtcTransportTest, CreateSessionNegotiatesHevc4k120LevelAndColorSpaceExtension) {
  const std::string hevc_offer_sdp =
    "v=0\r\n"
    "o=- 234567 2 IN IP4 127.0.0.1\r\n"
    "s=-\r\n"
    "t=0 0\r\n"
    "m=video 9 UDP/TLS/RTP/SAVPF 100 98 99\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "a=mid:0\r\n"
    "a=recvonly\r\n"
    "a=ice-ufrag:testufrag\r\n"
    "a=ice-pwd:testpassword123456789012\r\n"
    "a=fingerprint:sha-256 00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:AA:BB:CC:DD:EE:FF\r\n"
    "a=setup:actpass\r\n"
    "a=extmap:6 http://www.webrtc.org/experiments/rtp-hdrext/color-space\r\n"
    "a=rtpmap:100 H265/90000\r\n"
    "a=fmtp:100 profile-id=2;tier-flag=0;level-id=153\r\n"
    "a=rtpmap:98 H265/90000\r\n"
    "a=fmtp:98 profile-id=1;tier-flag=0;level-id=153\r\n"
    "a=rtpmap:99 rtx/90000\r\n"
    "a=fmtp:99 apt=98\r\n";

  webrtc::offer_request_t req {};
  req.sdp = hevc_offer_sdp;
  req.codec = "hevc";
  req.width = 3840;
  req.height = 2160;
  req.fps = 120;
  req.full_range = true;

  const auto resp = webrtc::create_session(req);
  ASSERT_TRUE(resp.ok) << resp.error;
  EXPECT_EQ(resp.negotiated.codec, "hevc");
  EXPECT_NE(resp.sdp.find("level-id=156;profile-id=1;tier-flag=0;tx-mode=SRST"), std::string::npos);
  EXPECT_NE(resp.sdp.find("apt=98"), std::string::npos);
  EXPECT_NE(resp.sdp.find("a=extmap:6 http://www.webrtc.org/experiments/rtp-hdrext/color-space"), std::string::npos);
  EXPECT_TRUE(webrtc::stop_session(resp.session_id));
}

TEST(WebRtcTransportTest, IdrMarkerPacketStampsColorSpaceWithoutCorruptingPayload) {
  auto built = webrtc::create_video_rtp_packetizer(webrtc::video_rtp_packetizer_config_t {
    .use_hevc = true,
    .codec = webrtc::video_codec_e::hevc,
    .ssrc = 0x12345678u,
    .cname = "test-cs",
    .payload_type = 98,
    .packetsize = 1200,
    .playout_delay_ext_id = 5,
    .mid_ext_id = 3,
    .mid = "0",
  });
  ASSERT_NE(built.packetizer, nullptr);

  const std::vector<std::uint8_t> hevc_idr = {
    0x00, 0x00, 0x00, 0x01, 0x40, 0x01, 0x0C, 0x01,
    0x00, 0x00, 0x00, 0x01, 0x26, 0x01, 0xAF, 0x11, 0x22, 0x33, 0x44,
  };
  auto packets = webrtc::packetize_video_frame(*built.packetizer, 98, 90000u, hevc_idr.data(), hevc_idr.size());
  ASSERT_FALSE(packets.empty());
  ASSERT_GE(packets.back()->size(), 12u);
  ASSERT_NE(std::to_integer<std::uint8_t>((*packets.back())[1]) & 0x80u, 0u);

  const auto before = webrtc::parse_rtp_packet(packets.back()->data(), packets.back()->size());
  ASSERT_TRUE(before.has_value());
  ASSERT_TRUE(webrtc::stamp_color_space_extension(*packets.back(), 6, true));

  const auto after = webrtc::parse_rtp_packet(packets.back()->data(), packets.back()->size());
  ASSERT_TRUE(after.has_value());
  EXPECT_TRUE(after->marker);
  EXPECT_EQ(after->seq, before->seq);
  EXPECT_EQ(after->payload_size, before->payload_size);
}

TEST(WebRtcTransportTest, FastAbrTrackerAndRtcpRrHandlerDriveEmergencyDrop) {
  std::optional<webrtc::rtcp_rr_report_t> captured_rr;
  webrtc::video_rtcp_handler_t handler(
    0x11223344u,
    {},
    {},
    {},
    [&](const webrtc::rtcp_rr_report_t &rr) {
      captured_rr = rr;
    }
  );

  // Build RFC 3550 PT=201 RTCP RR (RC=1, length=7 -> 32 bytes).
  auto rr_msg = rtc::make_message(32, rtc::Message::Control);
  auto *b = rr_msg->data();
  b[0] = static_cast<std::byte>(0x81u);  // V=2, RC=1
  b[1] = static_cast<std::byte>(201u);   // PT=RR
  webrtc::write_be16(b + 2, 7u);
  webrtc::write_be32(b + 4, 0x55667788u);   // sender SSRC
  webrtc::write_be32(b + 8, 0x11223344u);   // media SSRC
  b[12] = static_cast<std::byte>(26u);      // fraction_lost = 26/256 (~10.16%)
  b[13] = std::byte {0};
  b[14] = std::byte {0};
  b[15] = static_cast<std::byte>(10u);      // cumulative_lost = 10
  webrtc::write_be32(b + 16, 100u);         // extended_highest_seq = 100
  webrtc::write_be32(b + 20, 0u);
  webrtc::write_be32(b + 24, 0u);           // lsr
  webrtc::write_be32(b + 28, 0u);           // dlsr

  rtc::message_vector incoming { rr_msg };
  handler.incoming(incoming, [](rtc::message_ptr) {});
  ASSERT_TRUE(captured_rr.has_value());
  EXPECT_EQ(captured_rr->fraction_lost, 26u);

  const std::string key = "webrtc-test-fast-abr";
  abr::cleanup(key);
  abr::config_t cfg {};
  cfg.enabled = true;
  cfg.mode = abr::mode_e::BALANCED;
  cfg.min_bitrate_kbps = 2000;
  cfg.max_bitrate_kbps = 20000;
  cfg.client_min_kbps = 2000;
  cfg.client_max_kbps = 20000;
  abr::enable(key, cfg, 20000, "Desktop");

  webrtc::fast_abr_tracker_t tracker(200ms, 40);
  const auto t0 = std::chrono::steady_clock::now();
  // Baseline sample (not ready yet).
  EXPECT_FALSE(tracker.evaluate(t0, 0, 0, 0, std::nullopt, 0).ready);

  // Clean sample (<= 2.0%) is NOT fed into abr::process_feedback so stable_ticks isn't skewed.
  webrtc::rtcp_rr_report_t clean_rr = *captured_rr;
  clean_rr.fraction_lost = 2u;  // 0.78%
  clean_rr.extended_highest_seq = 150u;
  const auto clean_res = tracker.evaluate(t0 + 250ms, 50, 0, 0, clean_rr, 0);
  EXPECT_TRUE(clean_res.ready);
  EXPECT_LE(clean_res.effective_loss_pct, 2.0);

  // Emergency loss from RTCP RR (> 5%) immediately triggers 30% drop in abr::process_feedback.
  captured_rr->extended_highest_seq = 250u;
  const auto loss_res = tracker.evaluate(t0 + 500ms, 150, 0, 0, captured_rr, 0);
  ASSERT_TRUE(loss_res.ready);
  EXPECT_GT(loss_res.effective_loss_pct, 5.0);

  const auto decision = abr::process_feedback(key, abr::network_feedback_t {
    .packet_loss = loss_res.effective_loss_pct,
    .rtt_ms = loss_res.rtt_ms,
    .decode_fps = 60.0,
    .dropped_frames = 0,
    .current_bitrate_kbps = 20000,
  });
  EXPECT_EQ(decision.new_bitrate_kbps, 14000);
  EXPECT_EQ(decision.reason, "fallback: emergency_drop");

  // Rapid follow-up high-loss burst within EMERGENCY_DROP_COOLDOWN_MS (1000ms) must not
  // compound another 0.70x drop before the first bitrate change propagates over the wire.
  const auto suppressed = abr::process_feedback(key, abr::network_feedback_t {
    .packet_loss = loss_res.effective_loss_pct,
    .rtt_ms = loss_res.rtt_ms,
    .decode_fps = 60.0,
    .dropped_frames = 0,
    .current_bitrate_kbps = 14000,
  });
  EXPECT_EQ(suppressed.new_bitrate_kbps, 0);

  abr::cleanup(key);
}
#endif
