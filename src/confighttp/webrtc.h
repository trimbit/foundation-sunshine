/**
 * @file src/confighttp/webrtc.h
 * @brief Native WebRTC signaling HTTPS routes (/api/webrtc endpoints).
 */
#pragma once

#include "types.h"

namespace confighttp::webrtc {

  using https_server_t = confighttp::https_server_t;

  void
  register_routes(https_server_t &server);

  void
  shutdown();

}  // namespace confighttp::webrtc
