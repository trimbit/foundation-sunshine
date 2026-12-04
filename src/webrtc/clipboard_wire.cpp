/**
 * @file src/webrtc/clipboard_wire.cpp
 * @brief Implementation of WebRTC clipboard wire v1 encoding/decoding against Foundation Sunshine bridges.
 */
#include "clipboard_wire.h"

#include "src/config.h"

#include <cstring>
#include <nlohmann/json.hpp>
#include <utility>

namespace webrtc::clipboard_wire {
  namespace {

    std::uint32_t
    read_u32_le(const std::uint8_t *p) noexcept {
      return static_cast<std::uint32_t>(p[0]) |
             (static_cast<std::uint32_t>(p[1]) << 8) |
             (static_cast<std::uint32_t>(p[2]) << 16) |
             (static_cast<std::uint32_t>(p[3]) << 24);
    }

    void
    write_u32_le(std::uint8_t *p, std::uint32_t v) noexcept {
      p[0] = static_cast<std::uint8_t>(v & 0xFFu);
      p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
      p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
      p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
    }

    bool
    is_known_kind(std::uint8_t raw_kind) noexcept {
      return raw_kind >= static_cast<std::uint8_t>(kind_e::text) &&
             raw_kind <= static_cast<std::uint8_t>(kind_e::file_offer);
    }

    std::vector<clipboard_bridge::payload_t>
    encode_flavor_frames(
      kind_e kind,
      std::vector<std::uint8_t> bytes,
      std::string_view mime,
      std::uint32_t token
    ) {
      if (bytes.empty() || bytes.size() > kMaxBlobBytes) {
        return {};
      }
      if (bytes.size() <= kInlineThresholdBytes) {
        auto frame = encode_frame(kind, token, bytes);
        if (frame.empty()) {
          return {};
        }
        std::vector<clipboard_bridge::payload_t> frames;
        frames.push_back(std::move(frame));
        return frames;
      }

      const std::size_t size = bytes.size();
      auto stored = clipboard_blob_store::put(std::move(bytes), std::string(mime));
      if (!stored.ok || stored.id.empty()) {
        return {};
      }

      nlohmann::json ref {
        { "id", stored.id },
        { "mime", mime },
        { "size", size },
      };
      const auto json_str = ref.dump();
      auto frame = encode_frame(
        kind_e::ref,
        token,
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>(json_str.data()), json_str.size()));
      if (frame.empty()) {
        return {};
      }
      std::vector<clipboard_bridge::payload_t> frames;
      frames.push_back(std::move(frame));
      return frames;
    }

  }  // namespace

  bool
  available() noexcept {
    return config::input.clipboard_sync &&
           clipboard_bridge::bridge_t::instance().agent_state() == clipboard_bridge::offer_e::offered;
  }

  clipboard_bridge::payload_t
  encode_frame(kind_e kind, std::uint32_t token, std::span<const std::uint8_t> payload) {
    if (payload.size() > clipboard_bridge::kMaxPayloadBytes - kWireHeaderBytes) {
      return {};
    }
    clipboard_bridge::payload_t out(kWireHeaderBytes + payload.size());
    out[0] = kWireVersion;
    out[1] = static_cast<std::uint8_t>(kind);
    write_u32_le(out.data() + 2, token);
    write_u32_le(out.data() + 6, static_cast<std::uint32_t>(payload.size()));
    if (!payload.empty()) {
      std::memcpy(out.data() + kWireHeaderBytes, payload.data(), payload.size());
    }
    return out;
  }

  std::optional<decoded_frame_t>
  decode_frame(std::span<const std::uint8_t> raw) {
    if (raw.size() < kWireHeaderBytes || raw.size() > clipboard_bridge::kMaxPayloadBytes) {
      return std::nullopt;
    }
    if (raw[0] != kWireVersion || !is_known_kind(raw[1])) {
      return std::nullopt;
    }
    const std::uint32_t token = read_u32_le(raw.data() + 2);
    const std::uint32_t payload_len = read_u32_le(raw.data() + 6);
    if (static_cast<std::size_t>(payload_len) != raw.size() - kWireHeaderBytes) {
      return std::nullopt;
    }

    decoded_frame_t frame;
    frame.kind = static_cast<kind_e>(raw[1]);
    frame.token = token;
    frame.payload.assign(raw.begin() + static_cast<std::ptrdiff_t>(kWireHeaderBytes), raw.end());
    return frame;
  }

  std::vector<clipboard_bridge::payload_t>
  encode_text_frames(std::string_view utf8_text, std::uint32_t token) {
    std::vector<std::uint8_t> bytes(utf8_text.begin(), utf8_text.end());
    return encode_flavor_frames(kind_e::text, std::move(bytes), "text/plain", token);
  }

  std::vector<clipboard_bridge::payload_t>
  encode_image_frames(std::vector<std::uint8_t> png_bytes, std::uint32_t token) {
    return encode_flavor_frames(kind_e::png, std::move(png_bytes), "image/png", token);
  }

}  // namespace webrtc::clipboard_wire
