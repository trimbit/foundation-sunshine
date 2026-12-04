/**
 * @file tests/unit/web_files_test_stubs.cpp
 * @brief Minimal host stubs for standalone web_files_unit_tests.
 */
#include "src/config.h"
#include "src/platform/common.h"

#include <boost/log/sources/severity_logger.hpp>
#include <filesystem>

boost::log::sources::severity_logger<int> verbose;
boost::log::sources::severity_logger<int> debug;
boost::log::sources::severity_logger<int> info;
boost::log::sources::severity_logger<int> warning;
boost::log::sources::severity_logger<int> error;
boost::log::sources::severity_logger<int> fatal;
#ifdef SUNSHINE_TESTS
boost::log::sources::severity_logger<int> tests;
#endif

namespace config {
  video_t video;
  audio_t audio;
  stream_t stream;
  nvhttp_t nvhttp;
  input_t input;
  sunshine_t sunshine;
}  // namespace config

namespace platf {
  std::filesystem::path
  appdata() {
    return {};
  }
}  // namespace platf
