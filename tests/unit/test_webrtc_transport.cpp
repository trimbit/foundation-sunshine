/**
 * @file tests/unit/test_webrtc_transport.cpp
 * @brief Unit tests for native WebRTC transport, native ABR integration, RTX cache, DTX clock, and clipboard wire codec.
 */
#include "src/streaming/abr.h"
#include "src/webrtc/clipboard_wire.h"
#include "src/webrtc/webrtc_transport.h"

#include <chrono>
#include <thread>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>
#include <vector>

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

  // Extreme OOM-guard cap still bounds memory even if packets arrived in a single instant.
  EXPECT_FALSE(webrtc::is_pacer_backlog_exceeded(2048, 1ms));
  EXPECT_TRUE(webrtc::is_pacer_backlog_exceeded(2049, 1ms));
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
#endif
