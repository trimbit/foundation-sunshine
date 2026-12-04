/**
 * @file src/confighttp/web_files.h
 * @brief HTTPS /api/files endpoints for the /play sandboxed file transfer drawer.
 */
#pragma once

#include "types.h"

namespace confighttp::web_files {
  /**
   * @brief Register /api/files routes on the HTTPS Web UI server and prune orphan temp files.
   */
  void
  register_routes(https_server_t &server);

  /**
   * @brief Clean up any in-flight upload staging files on server shutdown.
   */
  void
  shutdown();
}  // namespace confighttp::web_files
