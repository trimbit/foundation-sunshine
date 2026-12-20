/**
 * @file tests/unit/webrtc_transport_test_stubs.cpp
 * @brief Minimal host/platform stubs for standalone webrtc_transport_unit_tests.
 */
#include "src/ai/proxy.h"
#include "src/config.h"
#include "src/globals.h"
#include "src/input.h"
#include "src/network.h"
#include "src/platform/common.h"
#include "src/rtsp.h"
#include "src/stream.h"
#include "src/webrtc/webrtc_host.h"

#include <array>
#include <boost/log/sources/severity_logger.hpp>

boost::log::sources::severity_logger<int> verbose;
boost::log::sources::severity_logger<int> debug;
boost::log::sources::severity_logger<int> info;
boost::log::sources::severity_logger<int> warning;
boost::log::sources::severity_logger<int> error;
boost::log::sources::severity_logger<int> fatal;
#ifdef SUNSHINE_TESTS
boost::log::sources::severity_logger<int> tests;
#endif

bool display_cursor = true;
thread_pool_util::ThreadPool task_pool { 2 };

namespace video {
  int active_hevc_mode = 0;
  int active_av1_mode = 0;
  std::array<bool, 3> last_encoder_probe_supported_yuv444_for_codec = {};
}  // namespace video

namespace mail {
  safe::mail_t man = std::make_shared<safe::mail_raw_t>();
}  // namespace mail

namespace config {
  video_t video;
  audio_t audio;
  stream_t stream;
  nvhttp_t nvhttp;
  input_t input;
  sunshine_t sunshine;

  int
  host_max_bitrate_kbps() {
    return video.max_bitrate;
  }

  bool
  update_config(const std::map<std::string, std::string> &) {
    return true;
  }
}  // namespace config

namespace ai {
  bool
  isAiEnabled() {
    return false;
  }

  AiProxyResult
  processAiChat(const std::string &) {
    return { 200, "{}", "application/json" };
  }

  AiProxyResult
  processAiChatStream(const std::string &, std::function<bool(const char *, size_t)>, std::function<bool()>) {
    return { 200, "", "text/event-stream" };
  }
}  // namespace ai

namespace platf {
  void
  adjust_thread_priority(thread_priority_e) {}
}  // namespace platf

namespace net {
  boost::asio::ip::address
  normalize_address(boost::asio::ip::address address) {
    return address;
  }
}  // namespace net

namespace input {
  void
  passthrough(std::shared_ptr<input_t> &, std::vector<std::uint8_t> &&) {}
}  // namespace input

namespace webrtc {
  host_displays_snapshot_t
  list_host_displays() {
    return {};
  }

  std::vector<app_summary_t>
  list_apps() {
    return { { "0", "Desktop" } };
  }

  std::string
  get_app_name(int) {
    return "Desktop";
  }

  int
  running_app_id() {
    return 0;
  }

  host_prepare_result_t
  prepare_host_session(std::shared_ptr<rtsp_stream::launch_session_t>, int, bool) {
    host_prepare_result_t res;
    res.ok = true;
    res.status_code = 200;
    res.pending_token = 1;
    return res;
  }

  int g_release_stopped_host_session_calls = 0;

  void
  release_pending_host_session(std::uint64_t, bool, bool) {}

  void
  release_stopped_host_session() {
    ++g_release_stopped_host_session_calls;
  }

  bool
  has_pending_host_sessions() {
    return false;
  }
}  // namespace webrtc

namespace webrtc_test_stubs {
  int
  release_stopped_host_session_calls() {
    return webrtc::g_release_stopped_host_session_calls;
  }

  void
  reset_release_stopped_host_session_calls() {
    webrtc::g_release_stopped_host_session_calls = 0;
  }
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

  captured_launch_session_t g_last_launch_session {};

  const captured_launch_session_t &
  last_launch_session() {
    return g_last_launch_session;
  }
}  // namespace webrtc_test_stubs

namespace stream {
  struct session_t {};

  namespace session {
    std::shared_ptr<session_t>
    alloc(config_t &, rtsp_stream::launch_session_t &launch_session) {
      auto &dst = webrtc_test_stubs::g_last_launch_session;
      dst.client_cert_uuid = launch_session.client_cert_uuid;
      dst.client_name = launch_session.client_name;
      dst.unique_id = launch_session.unique_id;
      dst.use_vdd = launch_session.use_vdd;
      dst.custom_screen_mode = launch_session.custom_screen_mode;
      dst.enable_sops = launch_session.enable_sops;
      auto get_env = [&](const char *k) -> std::string {
        auto it = launch_session.env.find(k);
        return it != launch_session.env.end() ? it->to_string() : std::string {};
      };
      dst.env_cert_uuid = get_env("SUNSHINE_CLIENT_CERT_UUID");
      dst.env_use_vdd = get_env("SUNSHINE_CLIENT_USE_VDD");
      dst.env_screen_mode = get_env("SUNSHINE_CLIENT_CUSTOM_SCREEN_MODE");
      return std::make_shared<session_t>();
    }

    int
    start(session_t &, const std::string &) {
      return 0;
    }

    void
    stop(session_t &, stop_reason_e) {}

    void
    join(session_t &) {}

    void
    attach_webrtc(session_t &, std::shared_ptr<webrtc::session_sink_t>) {}

    void
    request_idr(session_t &) {}

    std::shared_ptr<input::input_t>
    get_input(const session_t &) {
      return {};
    }

    std::string
    client_key(const session_t &) {
      return "test-client";
    }

    int
    current_total_bitrate_kbps(const session_t &) {
      return 20000;
    }

    bool
    set_session_bitrate(session_t &, int, bool) {
      return true;
    }

    bool
    set_fps_cap(session_t &, int) {
      return true;
    }

    bool
    resize_session(session_t &, int &, int &, double &) {
      return true;
    }

    bool
    enqueue_webrtc_mic_packet(
      std::uint32_t,
      std::vector<std::uint8_t>,
      std::uint16_t,
      std::optional<std::uint32_t>
    ) {
      return true;
    }
  }  // namespace session
}  // namespace stream
