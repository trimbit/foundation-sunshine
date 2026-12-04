/**
 * @file src/lumen_ext/confighttp_ext.h
 * @brief Single-point route registration and lifecycle hooks for Lumen extensions.
 */
#pragma once

#include "src/confighttp/play.h"
#include "src/confighttp/web_files.h"
#include "src/confighttp/webrtc.h"

namespace lumen_ext {
  inline void
  register_confighttp_routes(confighttp::https_server_t &server) {
    confighttp::webrtc::register_routes(server);
    confighttp::play::register_routes(server);
    confighttp::web_files::register_routes(server);
  }

  inline void
  shutdown_confighttp() {
    confighttp::web_files::shutdown();
    confighttp::webrtc::shutdown();
  }
}  // namespace lumen_ext
