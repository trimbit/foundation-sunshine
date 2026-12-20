/**
 * @file src/confighttp/webrtc.cpp
 * @brief HTTPS signaling endpoints for browser WebRTC streaming (/api/webrtc endpoints).
 */
#include "webrtc.h"

#include "auth.h"
#include "common.h"
#include "src/clipboard_http.h"
#include "src/config.h"
#include "src/file_transfer/file_transfer_http.h"
#include "src/globals.h"
#include "src/logging.h"
#include "src/network.h"
#include "src/platform/common.h"
#include "src/stream.h"
#include "src/video.h"
#include "src/webrtc/clipboard_wire.h"
#include "src/webrtc/webrtc_host.h"
#include "src/webrtc/webrtc_protocol.h"
#include "src/webrtc/webrtc_transport.h"

#include <atomic>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>
#include <vector>

using namespace std::literals;

namespace confighttp::webrtc {
  namespace {

    int
    json_int_or(const nlohmann::json &obj, const char *key, int fallback) {
      const auto it = obj.find(key);
      if (it == obj.end() || !it->is_number()) {
        return fallback;
      }
      if (it->is_number_integer()) {
        return static_cast<int>(it->get<std::int64_t>());
      }
      return static_cast<int>(it->get<double>());
    }

    double
    json_double_or(const nlohmann::json &obj, const char *key, double fallback) {
      const auto it = obj.find(key);
      if (it == obj.end() || !it->is_number()) {
        return fallback;
      }
      return it->get<double>();
    }

    bool
    json_bool_or(const nlohmann::json &obj, const char *key, bool fallback) {
      const auto it = obj.find(key);
      if (it == obj.end() || !it->is_boolean()) {
        return fallback;
      }
      return it->get<bool>();
    }

    std::string
    json_string_or(const nlohmann::json &obj, const char *key, std::string fallback = {}) {
      const auto it = obj.find(key);
      if (it == obj.end() || !it->is_string()) {
        return fallback;
      }
      return it->get<std::string>();
    }

    void
    write_json_reply(resp_https_t response, web::StatusCode status, const nlohmann::json &body) {
      web::CaseInsensitiveMultimap headers;
      headers.emplace("Content-Type", "application/json");
      headers.emplace("Cache-Control", "no-store");
      response->write(status, body.dump(), headers);
    }

    void
    getWebRtcConfig(resp_https_t response, req_https_t request) {
      if (!authenticate(response, request)) return;
      print_req(request);

      nlohmann::json apps_json = nlohmann::json::array();
      const auto apps = ::webrtc::list_apps();
      for (std::size_t i = 0; i < apps.size(); ++i) {
        nlohmann::json app_obj {
          { "name", apps[i].name },
          { "index", static_cast<int>(i) },
        };
        try {
          std::size_t pos = 0;
          const int parsed_id = std::stoi(apps[i].id, &pos);
          if (pos == apps[i].id.size()) {
            app_obj["id"] = parsed_id;
          }
        }
        catch (...) {
        }
        apps_json.push_back(std::move(app_obj));
      }

      const auto codec_caps = ::webrtc::probe_host_codec_capabilities();
      nlohmann::json codecs_json = nlohmann::json::array();
      if (codec_caps.hevc_enabled) {
        codecs_json.push_back("hevc");
      }
      if (codec_caps.av1_enabled) {
        codecs_json.push_back("av1");
      }
      codecs_json.push_back("h264");

      nlohmann::json displays_json = nlohmann::json::array();
      const auto displays_snapshot = ::webrtc::list_host_displays();
      for (const auto &d : displays_snapshot.displays) {
        nlohmann::json item {
          { "index", d.index },
          { "name", d.name },
          { "primary", d.primary },
        };
        if (!d.label.empty()) {
          item["label"] = d.label;
        }
        displays_json.push_back(std::move(item));
      }

      nlohmann::json ice_servers_json = nlohmann::json::array();
      bool has_turn_relay = false;
      for (const auto &entry : ::webrtc::configured_ice_servers()) {
        nlohmann::json item {
          { "urls", entry.url },
        };
        if (entry.is_turn) {
          has_turn_relay = true;
          if (!entry.username.empty()) {
            item["username"] = entry.username;
          }
          if (!entry.credential.empty()) {
            item["credential"] = entry.credential;
          }
        }
        ice_servers_json.push_back(std::move(item));
      }

      const auto active_sessions = static_cast<int>(stream::session::get_all_sessions_info().size());
      const bool mic_enabled = config::audio.stream_mic;
      const bool clipboard_enabled = ::webrtc::clipboard_wire::available();

      nlohmann::json capabilities {
#if defined(_WIN32) || defined(__APPLE__)
        { "hidpiScale", true },
#else
        { "hidpiScale", false },
#endif
        { "localCursor", false },
        { "adaptiveResolution", false },
#ifdef _WIN32
        { "virtualDisplay", true },
#else
        { "virtualDisplay", false },
#endif
        { "mic", mic_enabled },
        { "clipboard", clipboard_enabled },
        { "clipboardBlob", clipboard_enabled },
        { "clipboardAck", false },
        { "clipboardFiles", clipboard_enabled },
        { "fileTransfer", true },
        { "displayP3", false },
        { "tenBit", {
          { "h264", codec_caps.h264.supports_10bit },
          { "hevc", codec_caps.hevc.supports_10bit },
          { "av1", codec_caps.av1.supports_10bit },
        } },
        { "yuv444", {
          { "h264", codec_caps.h264.supports_yuv444 },
          { "hevc", codec_caps.hevc.supports_yuv444 },
          { "av1", codec_caps.av1.supports_yuv444 },
        } },
        { "tenBitYuv444", {
          { "h264", codec_caps.h264.supports_10bit_yuv444 },
          { "hevc", codec_caps.hevc.supports_10bit_yuv444 },
          { "av1", codec_caps.av1.supports_10bit_yuv444 },
        } },
        { "hdr", codec_caps.hevc.supports_hdr || codec_caps.av1.supports_hdr },
      };

      nlohmann::json out {
        { "status", true },
#ifdef SUNSHINE_PLATFORM
        { "platform", SUNSHINE_PLATFORM },
#else
        { "platform", "unknown" },
#endif
        { "apps", std::move(apps_json) },
        { "codecs", std::move(codecs_json) },
        { "displays", std::move(displays_json) },
        { "activeDisplayIndex", displays_snapshot.active_index },
        { "hostCursor", std::atomic_ref<bool>(display_cursor).load(std::memory_order_relaxed) },
        { "activeSessions", active_sessions },
        { "micEnabled", mic_enabled },
        { "clipboardEnabled", clipboard_enabled },
        { "defaultPacketsize", ::webrtc::kDefaultPacketsize },
        { "iceServers", std::move(ice_servers_json) },
        { "hasTurnRelay", has_turn_relay },
        { "capabilities", std::move(capabilities) },
      };

      write_json_reply(std::move(response), web::StatusCode::ok, out);
    }

    void
    postWebRtcOffer(resp_https_t response, req_https_t request) {
      if (!check_content_type(response, request, "application/json")) return;
      if (!authenticate(response, request)) return;
      print_req(request);

      std::stringstream ss;
      ss << request->content.rdbuf();
      const auto body = nlohmann::json::parse(ss.str(), nullptr, false);
      if (body.is_discarded() || !body.is_object()) {
        write_json_reply(std::move(response), web::StatusCode::bad_request, {
          { "status", false },
          { "error", "Invalid JSON body" },
        });
        return;
      }

      ::webrtc::offer_request_t req;
      req.sdp = json_string_or(body, "sdp");
      req.type = json_string_or(body, "type", "offer");
      req.width = json_int_or(body, "width", 1920);
      req.height = json_int_or(body, "height", 1080);
      req.fps = json_int_or(body, "fps", 60);
      int bitrate_kbps = json_int_or(body, "bitrateKbps", 0);
      if (bitrate_kbps <= 0) {
        bitrate_kbps = json_int_or(body, "bitrateMbps", 20) * 1000;
      }
      req.bitrate_kbps = bitrate_kbps;
      req.scale = json_double_or(body, "scale", 1.0);
      req.codec = json_string_or(body, "codec", "auto");
      req.appid = json_int_or(body, "appid", 0);
      req.enable_mic = json_bool_or(body, "enableMic", false);
      req.enable_clipboard = json_bool_or(body, "enableClipboard", true);
      req.host_audio = json_bool_or(body, "hostAudio", false);
      req.audio_bitrate_kbps = json_int_or(body, "audioBitrateKbps", 64);
      req.audio_packet_duration_ms = json_int_or(body, "audioPacketDurationMs", 20);
      req.audio_vbr = json_bool_or(body, "audioVbr", true);
      req.audio_silence_suppression = json_bool_or(body, "audioSilenceSuppression", true);
      req.full_range = json_bool_or(body, "fullRange", false);
      req.bit_depth = json_int_or(body, "bitDepth", 8);
      req.chroma_subsampling = json_string_or(body, "chromaSubsampling", "420");
      req.color_space = json_string_or(body, "colorSpace", "bt709");
      req.hdr_mode = json_string_or(body, "hdrMode", "sdr");
      req.jitter_mode = ::webrtc::normalize_jitter_mode(json_string_or(body, "jitterMode", "ultra"));
      req.enable_abr = json_bool_or(body, "enableAbr", false);
      req.force_relay = json_bool_or(body, "forceRelay", false);
      req.packetsize = json_int_or(body, "packetsize", 0);
      req.client_id = json_string_or(body, "clientId");
      if (const auto use_vdd_it = body.find("useVdd"); use_vdd_it != body.end() && use_vdd_it->is_number_integer()) {
        req.use_vdd = use_vdd_it->get<std::int64_t>() != 0;
      } else {
        req.use_vdd = json_bool_or(body, "useVdd", false);
      }
      req.custom_screen_mode = ::webrtc::normalize_custom_screen_mode(json_int_or(body, "customScreenMode", -1));
      req.remote_address = net::addr_to_normalized_string(request->remote_endpoint().address());
      req.local_address = net::addr_to_normalized_string(request->local_endpoint().address());

      const auto result = ::webrtc::create_session(req);
      if (!result.ok) {
        const auto status = result.status_code == 400 ? web::StatusCode::bad_request :
                            result.status_code == 429 ? web::StatusCode::too_many_requests :
                            result.status_code == 503 ? web::StatusCode::service_unavailable :
                                                        web::StatusCode::internal_server_error;
        write_json_reply(std::move(response), status, {
          { "status", false },
          { "error", result.error.empty() ? "WebRTC session failed" : result.error },
        });
        return;
      }

      nlohmann::json out {
        { "status", true },
        { "sessionId", result.session_id },
        { "sdp", result.sdp },
        { "type", result.type },
        { "negotiated", {
          { "codec", result.negotiated.codec },
          { "width", result.negotiated.width },
          { "height", result.negotiated.height },
          { "fps", result.negotiated.fps },
          { "scale", result.negotiated.scale },
          { "packetsize", result.negotiated.packetsize },
          { "remb", result.negotiated.remb },
          { "forceRelay", result.negotiated.force_relay },
          { "audioBitrateKbps", result.negotiated.audio_bitrate_kbps },
          { "audioPacketDurationMs", result.negotiated.audio_packet_duration_ms },
          { "audioVbr", result.negotiated.audio_vbr },
          { "audioSilenceSuppression", result.negotiated.audio_silence_suppression },
          { "bitDepth", result.negotiated.bit_depth },
          { "chromaSubsampling", result.negotiated.chroma_subsampling },
          { "colorSpace", result.negotiated.color_space },
          { "hdrMode", result.negotiated.hdr_mode },
          { "fullRange", result.negotiated.full_range },
          { "hevcProfileId", result.negotiated.hevc_profile_id },
          { "useVdd", result.negotiated.use_vdd },
          { "customScreenMode", result.negotiated.custom_screen_mode },
        } },
      };
      write_json_reply(std::move(response), web::StatusCode::ok, out);
    }

    void
    postWebRtcStop(resp_https_t response, req_https_t request) {
      if (!check_content_type(response, request, "application/json")) return;
      if (!authenticate(response, request)) return;
      print_req(request);

      std::stringstream ss;
      ss << request->content.rdbuf();
      const auto body = nlohmann::json::parse(ss.str(), nullptr, false);
      if (body.is_discarded() || !body.is_object()) {
        write_json_reply(std::move(response), web::StatusCode::bad_request, {
          { "status", false },
          { "error", "Invalid JSON body" },
        });
        return;
      }

      const auto session_id = json_string_or(body, "sessionId");
      if (session_id.empty()) {
        write_json_reply(std::move(response), web::StatusCode::bad_request, {
          { "status", false },
          { "error", "Missing sessionId" },
        });
        return;
      }

      const bool stopped = ::webrtc::stop_session(session_id);
      write_json_reply(std::move(response), web::StatusCode::ok, {
        { "status", true },
        { "stopped", stopped },
      });
    }

    bool
    is_safe_clipboard_blob_mime(std::string_view raw_mime) {
      const auto semi = raw_mime.find(';');
      const auto media = ::webrtc::to_lower_ascii(::webrtc::trim_ascii(raw_mime.substr(0, semi)));
      return media == "text/plain" ||
             media == "image/png" ||
             media == "image/jpeg" ||
             media == "image/webp" ||
             media == "image/gif" ||
             media == "application/vnd.sunshine.file-offer+json" ||
             media == "application/octet-stream";
    }

    bool
    check_clipboard_same_origin(resp_https_t &response, const req_https_t &request) {
      if (const auto sfs = request->header.find("Sec-Fetch-Site"); sfs != request->header.end()) {
        const auto val = ::webrtc::to_lower_ascii(::webrtc::trim_ascii(sfs->second));
        if (val != "same-origin" && val != "none") {
          write_json_reply(std::move(response), web::StatusCode::forbidden, {
            { "status", false },
            { "error", "Cross-site request forbidden" },
          });
          return false;
        }
      }
      if (const auto origin = request->header.find("Origin"); origin != request->header.end()) {
        const auto host = request->header.find("Host");
        if (host == request->header.end() || !::webrtc::is_same_origin(origin->second, host->second)) {
          write_json_reply(std::move(response), web::StatusCode::forbidden, {
            { "status", false },
            { "error", "Cross-origin request forbidden" },
          });
          return false;
        }
      }
      return true;
    }

    void
    harden_clipboard_blob_headers(web::CaseInsensitiveMultimap &headers) {
      if (const auto ct = headers.find("Content-Type"); ct != headers.end()) {
        if (!is_safe_clipboard_blob_mime(ct->second)) {
          headers.erase("Content-Type");
          headers.emplace("Content-Type", "application/octet-stream");
        }
      }
      headers.erase("Content-Disposition");
      headers.emplace("Content-Disposition", "attachment");
      headers.erase("Content-Security-Policy");
      headers.emplace("Content-Security-Policy", "default-src 'none'; sandbox; frame-ancestors 'none';");
      headers.erase("X-Content-Type-Options");
      headers.emplace("X-Content-Type-Options", "nosniff");
      headers.erase("X-Frame-Options");
      headers.emplace("X-Frame-Options", "DENY");
    }

    void
    postWebRtcClipboardBlob(resp_https_t response, req_https_t request) {
      if (!authenticate(response, request)) return;
      if (!check_clipboard_same_origin(response, request)) return;
      const auto ct = request->header.find("Content-Type");
      if (ct == request->header.end() || !is_safe_clipboard_blob_mime(ct->second)) {
        write_json_reply(std::move(response), web::StatusCode::unsupported_media_type, {
          { "status", false },
          { "error", "Unsupported clipboard MIME type" },
        });
        return;
      }
      auto res = clipboard_http::process_blob_upload(request);
      response->write(res.status, res.body, res.headers);
    }

    void
    getWebRtcClipboardBlob(resp_https_t response, req_https_t request) {
      if (!authenticate(response, request)) return;
      if (!check_clipboard_same_origin(response, request)) return;
      auto res = clipboard_http::process_blob_get(request);
      if (res.status == web::StatusCode::ok) {
        harden_clipboard_blob_headers(res.headers);
      }
      response->write(res.status, res.body, res.headers);
    }

    void
    getWebRtcClipboardFileDownload(resp_https_t response, req_https_t request) {
      if (!authenticate(response, request)) return;
      if (!check_clipboard_same_origin(response, request)) return;
      file_transfer_http::handle_download(*response, *request);
    }

  }  // namespace

  void
  register_routes(https_server_t &server) {
    server.resource["^/api/webrtc/config$"]["GET"] = getWebRtcConfig;
    server.resource["^/api/webrtc/offer$"]["POST"] = postWebRtcOffer;
    server.resource["^/api/webrtc/stop$"]["POST"] = postWebRtcStop;
    server.resource["^/api/webrtc/clipboard/blob$"]["POST"] = postWebRtcClipboardBlob;
    server.resource["^/api/webrtc/clipboard/blob/([A-Za-z0-9_\\-]{1,128})$"]["GET"] = getWebRtcClipboardBlob;
    server.resource["^/api/webrtc/clipboard/file-transfer/([0-9a-f]{64})/([0-9]{1,6})$"]["GET"] = getWebRtcClipboardFileDownload;
    server.resource["^/api/webrtc/clipboard/file-transfer/([0-9a-f]{64})$"]["GET"] = getWebRtcClipboardFileDownload;
  }

  void
  shutdown() {
    ::webrtc::terminate_sessions();
  }

}  // namespace confighttp::webrtc
