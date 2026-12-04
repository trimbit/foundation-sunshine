/**
 * @file src/confighttp/play.cpp
 * @brief Serves the standalone Vite-built /play WebRTC web client and its static assets.
 */
#include "play.h"

#include "asset_etag.h"
#include "asset_paths.h"
#include "auth.h"
#include "common.h"
#include "src/confighttp.h"
#include "src/file_handler.h"
#include "src/logging.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>

using namespace std::literals;

namespace confighttp::play {
  namespace fs = std::filesystem;

  namespace {

    constexpr std::size_t kMaxSnapshotSize = 8 * 1024 * 1024;

    const std::map<std::string, std::string> kMimeTypes = {
      { "css", "text/css; charset=utf-8" },
      { "gif", "image/gif" },
      { "htm", "text/html; charset=utf-8" },
      { "html", "text/html; charset=utf-8" },
      { "ico", "image/x-icon" },
      { "jpeg", "image/jpeg" },
      { "jpg", "image/jpeg" },
      { "js", "application/javascript; charset=utf-8" },
      { "json", "application/json; charset=utf-8" },
      { "mjs", "application/javascript; charset=utf-8" },
      { "png", "image/png" },
      { "svg", "image/svg+xml" },
      { "ttf", "font/ttf" },
      { "txt", "text/plain; charset=utf-8" },
      { "webp", "image/webp" },
      { "woff2", "font/woff2" },
    };

    std::optional<std::string>
    read_snapshot(const fs::path &path) {
      std::ifstream input(path, std::ios::binary);
      if (!input) return std::nullopt;
      std::array<char, 16384> buffer {};
      std::string result;
      while (input) {
        input.read(buffer.data(), buffer.size());
        const auto count = static_cast<std::size_t>(input.gcount());
        if (count > kMaxSnapshotSize - result.size()) return std::nullopt;
        result.append(buffer.data(), count);
      }
      if (!input.eof()) return std::nullopt;
      return result;
    }

    bool
    respond_if_cached(
      resp_https_t response,
      req_https_t request,
      web::CaseInsensitiveMultimap &headers,
      const std::string &content
    ) {
      const std::string etag = "\"" + assets::asset_digest(content) + "\"";
      headers.emplace("ETag", etag);
      if (!assets::matches_asset_etag(request->header, etag)) return false;
      response->write(web::StatusCode::not_modified, headers);
      return true;
    }

    fs::path
    play_root_dir() {
      return file_handler::path_from_utf8(SUNSHINE_ASSETS_DIR "/play");
    }

    void
    getPlayPage(resp_https_t response, req_https_t request) {
      if (!authenticate(response, request)) return;
      print_req(request);

      const auto page_path = play_root_dir() / "index.html";
      std::error_code ec;
      if (!fs::is_regular_file(page_path, ec)) {
        BOOST_LOG(error) << "/play page is missing from the installation: "sv << file_handler::path_to_utf8(page_path);
        web::CaseInsensitiveMultimap missing_headers;
        missing_headers.emplace("Content-Type", "text/plain; charset=utf-8");
        missing_headers.emplace("Cache-Control", "no-store");
        response->write(web::StatusCode::service_unavailable, "/play Web UI assets are not installed.", missing_headers);
        return;
      }

      const auto content = read_snapshot(page_path);
      if (!content) {
        response->write(web::StatusCode::internal_server_error);
        return;
      }

      web::CaseInsensitiveMultimap headers;
      headers.emplace("Content-Type", "text/html; charset=utf-8");
      headers.emplace("X-Content-Type-Options", "nosniff");
      headers.emplace("Cache-Control", "private, no-cache");
      if (respond_if_cached(response, request, headers, *content)) return;
      response->write(web::StatusCode::ok, *content, headers);
    }

    void
    getPlayAsset(resp_https_t response, req_https_t request) {
      std::string decoded = web::Percent::decode(request->path);
      constexpr std::string_view kPrefix = "/play/assets/";
      if (!decoded.starts_with(kPrefix)) {
        response->write(web::StatusCode::bad_request, "Bad Request");
        return;
      }

      const auto rel_utf8 = decoded.substr(6);  // "assets/..."
      const auto rel_path = file_handler::path_from_utf8(rel_utf8);
      const auto &native = rel_path.native();
      if (rel_path.empty() || rel_path.has_root_path() ||
          native.find(fs::path::value_type(':')) != fs::path::string_type::npos ||
          native.find(fs::path::value_type('\0')) != fs::path::string_type::npos) {
        response->write(web::StatusCode::bad_request, "Bad Request");
        return;
      }
      for (const auto &part : rel_path) {
        if (part == "..") {
          response->write(web::StatusCode::bad_request, "Bad Request");
          return;
        }
      }

      std::error_code ec;
      const auto assets_base = fs::weakly_canonical(play_root_dir() / "assets", ec);
      if (ec || assets_base.empty()) {
        web::CaseInsensitiveMultimap missing_headers;
        missing_headers.emplace("Cache-Control", "no-store");
        response->write(web::StatusCode::not_found, "", missing_headers);
        return;
      }

      const auto candidate = fs::weakly_canonical(play_root_dir() / rel_path, ec);
      if (ec || !assets::is_child_path(candidate, assets_base)) {
        response->write(web::StatusCode::bad_request, "Bad Request");
        return;
      }

      auto ext = candidate.extension().string();
      if (!ext.empty() && ext.front() == '.') {
        ext.erase(ext.begin());
      }
      const auto mime_it = kMimeTypes.find(ext);
      if (mime_it == kMimeTypes.end()) {
        web::CaseInsensitiveMultimap missing_headers;
        missing_headers.emplace("Cache-Control", "no-store");
        response->write(web::StatusCode::not_found, "", missing_headers);
        return;
      }

      if (!fs::is_regular_file(candidate, ec)) {
        web::CaseInsensitiveMultimap missing_headers;
        missing_headers.emplace("Cache-Control", "no-store");
        response->write(web::StatusCode::not_found, "", missing_headers);
        return;
      }

      web::CaseInsensitiveMultimap headers;
      headers.emplace("Content-Type", mime_it->second);
      headers.emplace("X-Content-Type-Options", "nosniff");
      headers.emplace("Cache-Control", "private, max-age=31536000, immutable");
      if (!response->write_file(web::StatusCode::ok, candidate, headers)) {
        BOOST_LOG(error) << "Failed to open /play asset: " << file_handler::path_to_utf8(candidate);
        response->write(web::StatusCode::internal_server_error);
      }
    }

  }  // namespace

  void
  register_routes(https_server_t &server) {
    server.resource["^/play/?$"]["GET"] = getPlayPage;
    server.resource["^/play/assets\\/.+$"]["GET"] = getPlayAsset;
  }

}  // namespace confighttp::play
