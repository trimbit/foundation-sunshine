/**
 * @file src/webrtc/webrtc_host.h
 * @brief Host display/encoder preparation and teardown helpers for WebRTC sessions,
 *        reusing Foundation Sunshine's nvhttp::stream_start and display_device::session_t.
 */
#pragma once

#include "src/rtsp.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace webrtc {

  struct app_summary_t {
    std::string id;
    std::string name;
  };

  struct host_display_info_t {
    int index = 0;
    std::string name;
    std::string label;
    bool primary = false;
  };

  struct host_displays_snapshot_t {
    std::vector<host_display_info_t> displays;
    int active_index = -1;
  };

  /**
   * @brief Enumerate live capturable host displays along with friendly names,
   *        primary status, and the currently captured display index (-1 if idle/unknown).
   */
  host_displays_snapshot_t
  list_host_displays();

  /**
   * @brief Return the lightweight list of configured host applications (id + name)
   *        without exposing src/process.h transitively to callers.
   */
  std::vector<app_summary_t>
  list_apps();

  /**
   * @brief Look up a configured application name by numeric app ID.
   */
  std::string
  get_app_name(int appid);

  /**
   * @brief Return the numeric ID of the currently running application, or 0 if none.
   */
  int
  running_app_id();

  struct host_prepare_result_t {
    bool ok = false;
    int status_code = 500;
    std::string status_message;
    bool configured_display = false;
    bool launched_app = false;
    std::uint64_t pending_token = 0;
  };

  /**
   * @brief Prepare host display (if no other session is active/pending), probe encoders,
   *        and optionally launch the requested application.
   */
  host_prepare_result_t
  prepare_host_session(
    std::shared_ptr<rtsp_stream::launch_session_t> launch_session,
    int appid,
    bool execute_app
  );

  /**
   * @brief Release a pending host-preparation token and optionally roll back display/app state.
   */
  void
  release_pending_host_session(
    std::uint64_t token,
    bool restore_display,
    bool terminate_launched_app
  );

  /**
   * @brief Tear down WebRTC-owned app/display state once an active session stops and no other sessions remain.
   */
  void
  release_stopped_host_session();

  /**
   * @brief Return true if a WebRTC session is currently holding a pending host-preparation token.
   */
  bool
  has_pending_host_sessions();

}  // namespace webrtc
