/**
 * @file src/confighttp/web_files.cpp
 * @brief HTTPS handlers for /api/files sandboxed web file transfer endpoints.
 */
#include "web_files.h"

#include "auth.h"
#include "common.h"
#include "src/config.h"
#include "src/confighttp.h"
#include "src/logging.h"
#include "src/web_files/web_files.h"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>

using namespace std::literals;

namespace confighttp::web_files {
  namespace {

    std::mutex g_config_update_mutex;

    std::vector<std::filesystem::path>
    host_blocked_paths() {
      return {
        ::web_files::path_from_utf8(config::sunshine.credentials_file),
        ::web_files::path_from_utf8(config::sunshine.config_file),
        ::web_files::path_from_utf8(config::nvhttp.file_state),
        ::web_files::path_from_utf8(config::nvhttp.pkey),
        ::web_files::path_from_utf8(config::nvhttp.cert),
        ::web_files::path_from_utf8(config::nvhttp.file_mappings),
      };
    }

    void
    ensure_configured_default_dir_seeded() {
      std::lock_guard<std::mutex> lock(g_config_update_mutex);
      auto &svc = ::web_files::default_service();
      const bool allow_home = config::stream.web_files_allow_home;
      const auto desired_root = ::web_files::default_root_dir(allow_home);
      if (svc.root_dir() != desired_root) {
        svc.set_root_dir(
          desired_root,
          allow_home ? std::string(::web_files::DEFAULT_SUBDIR) : std::string {}
        );
      }
      if (!svc.has_extra_blocked_paths_provider()) {
        svc.set_extra_blocked_paths_provider(host_blocked_paths);
      }
      if (svc.configured_default_dir().empty() && !config::stream.web_file_transfer_dir.empty()) {
        svc.seed_configured_default_dir(config::stream.web_file_transfer_dir);
      }
      static std::once_flag g_cleanup_once;
      std::call_once(g_cleanup_once, [&svc]() {
        svc.cleanup_orphaned_part_files();
      });
    }

    web::StatusCode
    status_from_int(int code) {
      switch (code) {
        case 200:
          return web::StatusCode::ok;
        case 400:
          return web::StatusCode::bad_request;
        case 401:
          return web::StatusCode::unauthorized;
        case 403:
          return web::StatusCode::forbidden;
        case 404:
          return web::StatusCode::not_found;
        case 409:
          return web::StatusCode::conflict;
        case 413:
          return web::StatusCode::payload_too_large;
        case 429:
          return web::StatusCode::too_many_requests;
        case 507:
          return web::StatusCode::insufficient_storage;
        default:
          return web::StatusCode::internal_server_error;
      }
    }

    void
    send_result(resp_https_t response, const ::web_files::api_result_t &res) {
      web::CaseInsensitiveMultimap headers;
      headers.emplace("Content-Type", "application/json");
      headers.emplace("Cache-Control", "no-store");
      headers.emplace("X-Content-Type-Options", "nosniff");
      response->write(status_from_int(res.http_status), res.body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace), headers);
    }

    bool
    has_config_value_injection(std::string_view value) {
      for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7F) {
          return true;
        }
      }
      return value.find('#') != std::string_view::npos;
    }

    void
    setFileTransferConfig(resp_https_t response, req_https_t request) {
      if (!check_content_type(response, request, "application/json")) return;
      if (!authenticate(response, request)) return;
      print_req(request);
      ensure_configured_default_dir_seeded();

      std::stringstream ss;
      ss << request->content.rdbuf();
      const auto input = nlohmann::json::parse(ss.str(), nullptr, false);
      if (input.is_discarded() || !input.is_object()) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "Request body must be a JSON object");
        return;
      }

      const std::string requested_dir = (input.contains("defaultDir") && input["defaultDir"].is_string()) ?
                                          input["defaultDir"].get<std::string>() :
                                          std::string {};
      if (has_config_value_injection(requested_dir)) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "Invalid characters in directory path");
        return;
      }

      std::lock_guard<std::mutex> lock(g_config_update_mutex);
      auto &svc = ::web_files::default_service();
      const std::string prev_default_dir = svc.configured_default_dir();
      const std::string prev_config_dir = config::stream.web_file_transfer_dir;
      const auto res = svc.set_default_dir(requested_dir);
      if (res.http_status == 200) {
        const std::string config_val = res.body.value("configValue", std::string {});
        if (has_config_value_injection(config_val)) {
          svc.restore_configured_default_dir(prev_default_dir);
          write_json_error(std::move(response), web::StatusCode::bad_request, "Invalid characters in resolved directory path");
          return;
        }
        if (!config::update_config({ { "web_file_transfer_dir", config_val } })) {
          svc.restore_configured_default_dir(prev_default_dir);
          config::stream.web_file_transfer_dir = prev_config_dir;
          write_json_error(std::move(response), web::StatusCode::internal_server_error, "Failed to persist file transfer configuration");
          return;
        }
        config::stream.web_file_transfer_dir = config_val;
      }
      send_result(std::move(response), res);
    }

    void
    listFiles(resp_https_t response, req_https_t request) {
      if (!authenticate(response, request)) return;
      ensure_configured_default_dir_seeded();

      const auto query = request->parse_query_string();
      std::string raw_path;
      if (const auto it = query.find("path"); it != query.end()) {
        raw_path = it->second;
      }
      bool include_hidden = false;
      if (const auto it = query.find("hidden"); it != query.end()) {
        include_hidden = (it->second == "1" || it->second == "true");
      }

      send_result(std::move(response), ::web_files::default_service().list_directory(raw_path, include_hidden));
    }

    void
    downloadFile(resp_https_t response, req_https_t request) {
      if (!authenticate(response, request)) return;
      ensure_configured_default_dir_seeded();

      const auto query = request->parse_query_string();
      std::string raw_path;
      if (const auto it = query.find("path"); it != query.end()) {
        raw_path = it->second;
      }

      auto info = ::web_files::default_service().prepare_download(raw_path);
      if (!info.ok) {
        send_result(
          std::move(response),
          ::web_files::api_result_t {
            info.http_status,
            nlohmann::json {
              { "status", false },
              { "error", info.error },
            },
          });
        return;
      }

      web::CaseInsensitiveMultimap headers;
      headers.emplace("Content-Type", "application/octet-stream");
      headers.emplace("Content-Disposition", ::web_files::content_disposition_attachment(info.filename));
      headers.emplace("X-Content-Type-Options", "nosniff");
      headers.emplace("Cache-Control", "no-store");
      headers.emplace("X-Frame-Options", "DENY");
      headers.emplace("Content-Security-Policy", "frame-ancestors 'none';");

      const auto native_handle = info.release_native_handle();
      if (!response->write_native_file(web::StatusCode::ok, native_handle, 0, headers)) {
        send_result(
          std::move(response),
          ::web_files::api_result_t {
            500,
            nlohmann::json {
              { "status", false },
              { "error", "Failed to open file for streaming" },
            },
          });
      }
    }

    void
    initFileUpload(resp_https_t response, req_https_t request) {
      if (!check_content_type(response, request, "application/json")) return;
      if (!authenticate(response, request)) return;
      ensure_configured_default_dir_seeded();

      std::stringstream ss;
      ss << request->content.rdbuf();
      const auto input = nlohmann::json::parse(ss.str(), nullptr, false);
      if (input.is_discarded() || !input.is_object()) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "Request body must be a JSON object");
        return;
      }

      const std::string dir = (input.contains("dir") && input["dir"].is_string()) ? input["dir"].get<std::string>() : std::string {};
      const std::string filename = (input.contains("filename") && input["filename"].is_string()) ? input["filename"].get<std::string>() : std::string {};
      if (!input.contains("size") || !input["size"].is_number_unsigned()) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "Valid unsigned size is required");
        return;
      }
      const auto size = input["size"].get<std::uint64_t>();
      send_result(std::move(response), ::web_files::default_service().init_upload(dir, filename, size));
    }

    void
    uploadFileChunk(resp_https_t response, req_https_t request) {
      if (!check_content_type(response, request, "application/octet-stream")) return;
      if (!authenticate(response, request)) return;
      ensure_configured_default_dir_seeded();

      const auto query = request->parse_query_string();
      const auto id_it = query.find("uploadId");
      const auto offset_it = query.find("offset");
      if (id_it == query.end() || offset_it == query.end()) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "uploadId and offset query parameters are required");
        return;
      }

      const std::string &offset_str = offset_it->second;
      if (offset_str.empty() || !std::all_of(offset_str.begin(), offset_str.end(), [](unsigned char c) {
            return std::isdigit(c) != 0;
          })) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "Invalid offset");
        return;
      }

      std::uint64_t offset = 0;
      try {
        std::size_t pos = 0;
        offset = std::stoull(offset_str, &pos);
        if (pos != offset_str.size()) {
          write_json_error(std::move(response), web::StatusCode::bad_request, "Invalid offset");
          return;
        }
      }
      catch (const std::exception &) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "Invalid offset");
        return;
      }

      const auto content_size = request->content.size();
      if (content_size > ::web_files::MAX_CHUNK_SIZE) {
        send_result(
          std::move(response),
          ::web_files::api_result_t {
            413,
            nlohmann::json {
              { "status", false },
              { "error", "Chunk exceeds maximum allowed size" },
            },
          });
        return;
      }

      std::string chunk;
      chunk.resize(content_size);
      if (content_size > 0) {
        request->content.read(chunk.data(), static_cast<std::streamsize>(content_size));
        chunk.resize(static_cast<std::size_t>(request->content.gcount()));
      }

      send_result(
        std::move(response),
        ::web_files::default_service().write_chunk(id_it->second, offset, chunk.data(), chunk.size()));
    }

    void
    finishFileUpload(resp_https_t response, req_https_t request) {
      if (!check_content_type(response, request, "application/json")) return;
      if (!authenticate(response, request)) return;
      ensure_configured_default_dir_seeded();

      std::stringstream ss;
      ss << request->content.rdbuf();
      const auto input = nlohmann::json::parse(ss.str(), nullptr, false);
      if (input.is_discarded() || !input.is_object()) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "Request body must be a JSON object");
        return;
      }

      const std::string upload_id = (input.contains("uploadId") && input["uploadId"].is_string()) ? input["uploadId"].get<std::string>() : std::string {};
      send_result(std::move(response), ::web_files::default_service().finish_upload(upload_id));
    }

    void
    abortFileUpload(resp_https_t response, req_https_t request) {
      if (!check_content_type(response, request, "application/json")) return;
      if (!authenticate(response, request)) return;
      ensure_configured_default_dir_seeded();

      std::stringstream ss;
      ss << request->content.rdbuf();
      const auto input = nlohmann::json::parse(ss.str(), nullptr, false);
      if (input.is_discarded() || !input.is_object()) {
        write_json_error(std::move(response), web::StatusCode::bad_request, "Request body must be a JSON object");
        return;
      }

      const std::string upload_id = (input.contains("uploadId") && input["uploadId"].is_string()) ? input["uploadId"].get<std::string>() : std::string {};
      send_result(std::move(response), ::web_files::default_service().abort_upload(upload_id));
    }

  }  // namespace

  void
  register_routes(https_server_t &server) {
    server.resource["^/api/files/config$"]["POST"] = setFileTransferConfig;
    server.resource["^/api/files/list$"]["GET"] = listFiles;
    server.resource["^/api/files/download$"]["GET"] = downloadFile;
    server.resource["^/api/files/upload/init$"]["POST"] = initFileUpload;
    server.resource["^/api/files/upload/chunk$"]["POST"] = uploadFileChunk;
    server.resource["^/api/files/upload/finish$"]["POST"] = finishFileUpload;
    server.resource["^/api/files/upload/abort$"]["POST"] = abortFileUpload;
  }

  void
  shutdown() {
    ::web_files::default_service().cleanup_all();
  }

}  // namespace confighttp::web_files
