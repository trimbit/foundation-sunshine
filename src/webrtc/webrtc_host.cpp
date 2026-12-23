/**
 * @file src/webrtc/webrtc_host.cpp
 * @brief Host display/encoder preparation and teardown helpers for WebRTC sessions,
 *        reusing Foundation Sunshine's nvhttp::stream_start and display_device::session_t.
 */
#include "webrtc_host.h"

#include "src/display_device/display_device.h"
#include "src/display_device/session.h"
#include "src/globals.h"
#include "src/logging.h"
#include "src/nvhttp_stream_start.h"
#include "src/platform/common.h"
#include "src/process.h"
#include "src/rtsp.h"
#include "src/stream.h"
#include "src/utility.h"
#include "webrtc_transport.h"

#include <boost/property_tree/ptree.hpp>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace webrtc {
  namespace {

    std::mutex g_host_prepare_mutex;
    std::uint64_t g_next_pending_host_token { 1 };
    std::unordered_set<std::uint64_t> g_pending_host_tokens;
    bool g_webrtc_launched_app { false };
    bool g_webrtc_configured_display { false };

    bool
    has_no_other_active_or_pending_sessions_locked() {
      return rtsp_stream::session_count() == 0 &&
             rtsp_stream::pending_session_count() == 0 &&
             !stream::session::has_active_video_sessions() &&
             g_pending_host_tokens.empty();
    }

    void
    cleanup_host_session_if_idle_locked(
      bool force_restore_display,
      bool force_terminate_app
    ) {
      if (!has_no_other_active_or_pending_sessions_locked()) {
        return;
      }

      if ((force_terminate_app || g_webrtc_launched_app) && proc::proc.running() > 0) {
        BOOST_LOG(info) << "WebRTC host teardown terminating launched application (id=" << proc::proc.running() << ')';
        proc::proc.terminate();
      }
      g_webrtc_launched_app = false;

      if (force_restore_display || g_webrtc_configured_display) {
        try {
          BOOST_LOG(info) << "WebRTC host teardown restoring display state";
          display_device::session_t::get().restore_state();
        }
        catch (const std::exception &e) {
          BOOST_LOG(warning) << "WebRTC teardown display restore failed: " << e.what();
        }
        g_webrtc_configured_display = false;
      }
    }

  }  // namespace

  host_displays_snapshot_t
  list_host_displays() {
    host_displays_snapshot_t snapshot {};

    std::vector<std::string> display_names;
#ifdef _WIN32
    display_names = platf::display_names(platf::mem_type_e::dxgi);
#elif defined(__linux__)
    for (auto mem_type : { platf::mem_type_e::vaapi, platf::mem_type_e::cuda, platf::mem_type_e::system }) {
      display_names = platf::display_names(mem_type);
      if (!display_names.empty()) {
        break;
      }
    }
#elif defined(__APPLE__)
    display_names = platf::display_names(platf::mem_type_e::videotoolbox);
#else
    display_names = platf::display_names(platf::mem_type_e::system);
#endif

    struct display_meta_t {
      std::string friendly_name;
      bool primary = false;
    };
    std::unordered_map<std::string, display_meta_t> meta_by_display_name;
    try {
      const auto devices = display_device::enum_available_devices();
      for (const auto &[id, dev] : devices) {
        if (dev.display_name.empty()) {
          continue;
        }
        auto &entry = meta_by_display_name[dev.display_name];
        if (entry.friendly_name.empty() && !dev.friendly_name.empty()) {
          entry.friendly_name = dev.friendly_name;
        }
        if (dev.device_state == display_device::device_state_e::primary) {
          entry.primary = true;
        }
      }
    }
    catch (const std::exception &e) {
      BOOST_LOG(debug) << "WebRTC display metadata lookup failed: " << e.what();
    }

    std::string active_display_name;
    if (mail::man && stream::session::has_active_video_sessions()) {
      const auto active_event = mail::man->event<std::string>(mail::active_display);
      if (active_event) {
        if (const auto active = active_event->view(std::chrono::milliseconds { 0 }); active && !active->empty()) {
          active_display_name = *active;
        }
      }
    }

    snapshot.displays.reserve(display_names.size());
    for (std::size_t i = 0; i < display_names.size(); ++i) {
      host_display_info_t info {};
      info.index = static_cast<int>(i);
      info.name = display_names[i];
      if (const auto it = meta_by_display_name.find(info.name); it != meta_by_display_name.end()) {
        info.label = it->second.friendly_name;
        info.primary = it->second.primary;
      }
      if (!active_display_name.empty() && info.name == active_display_name) {
        snapshot.active_index = static_cast<int>(i);
      }
      snapshot.displays.push_back(std::move(info));
    }

    return snapshot;
  }

  std::vector<app_summary_t>
  list_apps() {
    std::vector<app_summary_t> result;
    const auto &apps = proc::proc.get_apps();
    result.reserve(apps.size());
    for (const auto &app : apps) {
      result.push_back(app_summary_t { app.id, app.name });
    }
    return result;
  }

  std::string
  get_app_name(int appid) {
    return proc::proc.get_app_name(appid);
  }

  int
  running_app_id() {
    return proc::proc.running();
  }

  host_prepare_result_t
  prepare_host_session(
    std::shared_ptr<rtsp_stream::launch_session_t> launch_session,
    int appid,
    bool execute_app
  ) {
    std::lock_guard lg { g_host_prepare_mutex };

    host_prepare_result_t result {};
    if (!launch_session) {
      result.status_code = 400;
      result.status_message = "Missing launch session";
      return result;
    }

    const bool no_other_sessions = has_no_other_active_or_pending_sessions_locked();
    bool configured_display = false;
    bool launched_app = false;
    auto rollback_guard = util::fail_guard([&]() {
      if (launched_app && proc::proc.running() > 0) {
        proc::proc.terminate();
      }
      if (configured_display && has_no_other_active_or_pending_sessions_locked()) {
        try {
          display_device::session_t::get().restore_state();
        }
        catch (const std::exception &e) {
          BOOST_LOG(warning) << "WebRTC host prepare rollback display restore failed: " << e.what();
        }
      }
    });

    if (no_other_sessions) {
      boost::property_tree::ptree error_tree;
      if (!nvhttp::stream_start::prepare_display_and_probe_encoders(error_tree, *launch_session, false)) {
        result.status_code = error_tree.get("root.<xmlattr>.status_code", 503);
        result.status_message = error_tree.get(
          "root.<xmlattr>.status_message",
          std::string { "Failed to initialize display capture or video encoding." });
        return result;
      }
      configured_display = true;
      result.configured_display = true;
    }

    if (execute_app && appid > 0) {
      const auto &apps = proc::proc.get_apps();
      const auto app_id_str = std::to_string(appid);
      const auto app_it = std::find_if(apps.begin(), apps.end(), [&](const auto &item) {
        return item.id == app_id_str;
      });
      if (app_it == apps.end()) {
        result.status_code = 404;
        result.status_message = "Requested application not found";
        return result;
      }
      const auto err = proc::proc.execute_if_idle(*app_it, launch_session);
      if (err) {
        result.status_code = 500;
        result.status_message = "Failed to launch requested application";
        return result;
      }
      launched_app = true;
      result.launched_app = true;
    }

    const auto token = g_next_pending_host_token++;
    g_pending_host_tokens.insert(token);
    result.pending_token = token;
    result.ok = true;
    result.status_code = 200;

    rollback_guard.disable();
    g_webrtc_configured_display |= configured_display;
    g_webrtc_launched_app |= launched_app;
    return result;
  }

  void
  release_pending_host_session(
    std::uint64_t token,
    bool restore_display,
    bool terminate_launched_app
  ) {
    std::lock_guard lg { g_host_prepare_mutex };
    if (token != 0) {
      g_pending_host_tokens.erase(token);
    }

    cleanup_host_session_if_idle_locked(restore_display, terminate_launched_app);
  }

  void
  release_stopped_host_session() {
    std::lock_guard lg { g_host_prepare_mutex };
    cleanup_host_session_if_idle_locked(false, false);
  }

  bool
  has_pending_host_sessions() {
    std::lock_guard lg { g_host_prepare_mutex };
    return !g_pending_host_tokens.empty();
  }

}  // namespace webrtc
