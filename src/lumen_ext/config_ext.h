/**
 * @file src/lumen_ext/config_ext.h
 * @brief Non-invasive config hooks for Lumen WebRTC and web file transfer extensions.
 */
#pragma once

#include <map>
#include <string>
#include <string_view>
#include <unordered_map>

#include "src/config.h"
#include "src/logging.h"

namespace lumen_ext {
  inline bool
  is_redacted_config_key(std::string_view name) {
    return name == "webrtc_turn_password" || name == "webrtc_turn_secret";
  }

  inline bool
  is_readonly_config_key(std::string_view name) {
    return name == "webrtc_turn_password_configured" || name == "webrtc_turn_secret_configured";
  }

  inline bool
  is_omitted_config_key(std::string_view name) {
    return is_redacted_config_key(name) || is_readonly_config_key(name);
  }

  inline bool
  parse_bool_config_value(std::string_view value) {
    std::string lower(value);
    for (char &c : lower) {
      if (c >= 'A' && c <= 'Z') {
        c = static_cast<char>(c - 'A' + 'a');
      }
    }
    return lower == "enabled" || lower == "true" || lower == "1" || lower == "yes" || lower == "on";
  }

  inline void
  log_and_apply_stream_config(
    std::unordered_map<std::string, std::string> &vars,
    std::unordered_map<std::string, std::string> &modified_settings
  ) {
    using namespace std::literals;
    auto take_string = [&](const std::string &key, std::string &target) {
      auto it = vars.find(key);
      if (it == vars.end()) {
        return;
      }
      const auto log_value = (is_redacted_config_key(key) && !it->second.empty()) ? "<redacted>"s : it->second;
      BOOST_LOG(info) << "config: '"sv << key << "' = "sv << log_value;
      modified_settings[key] = log_value;
      target = std::move(it->second);
      vars.erase(it);
    };

    auto take_bool = [&](const std::string &key, bool &target) {
      auto it = vars.find(key);
      if (it == vars.end()) {
        return;
      }
      const bool val = parse_bool_config_value(it->second);
      BOOST_LOG(info) << "config: '"sv << key << "' = "sv << (val ? "enabled"sv : "disabled"sv);
      modified_settings[key] = val ? "enabled"s : "disabled"s;
      target = val;
      vars.erase(it);
    };

    take_string("webrtc_ice_servers", config::stream.webrtc_ice_servers);
    take_string("webrtc_turn_username", config::stream.webrtc_turn_username);
    take_string("webrtc_turn_password", config::stream.webrtc_turn_password);
    take_string("webrtc_turn_secret", config::stream.webrtc_turn_secret);
    take_string("webrtc_port_range", config::stream.webrtc_port_range);
    take_string("web_file_transfer_dir", config::stream.web_file_transfer_dir);

    take_bool("web_files_allow_home", config::stream.web_files_allow_home);
    take_bool("dscp_tagging", config::stream.dscp_tagging);
  }

  inline void
  preserve_masked_secrets(
    const std::map<std::string, std::string> &fullConfig,
    const std::map<std::string, std::string> &originalMap,
    std::map<std::string, std::string> &resultMap
  ) {
    using namespace std::literals;
    // Preserve saved WebRTC TURN credentials when omitted/blank in Web UI saves,
    // because getConfig() masks them behind *_configured flags.
    for (const auto &secret_key : { "webrtc_turn_password"s, "webrtc_turn_secret"s }) {
      const auto submitted = fullConfig.find(secret_key);
      if (submitted == fullConfig.end() || submitted->second.empty() || submitted->second == "null") {
        const auto saved = originalMap.find(secret_key);
        if (saved != originalMap.end() && !saved->second.empty() && saved->second != "null") {
          resultMap.insert(*saved);
        }
      }
    }
  }

  template <class PTree>
  inline void
  put_config_status_flags(PTree &outputTree) {
    outputTree.put("webrtc_turn_password_configured", !config::stream.webrtc_turn_password.empty());
    outputTree.put("webrtc_turn_secret_configured", !config::stream.webrtc_turn_secret.empty());
  }
}  // namespace lumen_ext
