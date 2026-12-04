/**
 * @file src/confighttp/play.h
 * @brief Standalone /play WebRTC client static page and asset route registration.
 */
#pragma once

#include "types.h"

namespace confighttp::play {
  /**
   * @brief Register /play HTML and static asset routes on the HTTPS server.
   */
  void
  register_routes(https_server_t &server);
}  // namespace confighttp::play
