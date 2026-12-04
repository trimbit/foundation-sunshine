/**
 * @file src/webrtc/clipboard_wire.h
 * @brief Clipboard wire v1 codec adapting Foundation Sunshine's clipboard_bridge & blob store for WebRTC.
 */
#pragma once

#include "src/clipboard_blob_store.h"
#include "src/clipboard_bridge.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace webrtc::clipboard_wire {

  inline constexpr std::uint8_t kWireVersion = 1;
  inline constexpr std::size_t kWireHeaderBytes = 10;
  inline constexpr std::size_t kInlineThresholdBytes = 60 * 1024;
  inline constexpr std::size_t kMaxBlobBytes = clipboard_blob_store::kMaxBlobBytes;

  enum class kind_e : std::uint8_t {
    text = 1,
    png = 2,
    ref = 3,
    file_offer = 4,
  };

  struct decoded_frame_t {
    kind_e kind {};
    std::uint32_t token = 0;
    clipboard_bridge::payload_t payload;
  };

  /**
   * @brief Returns true when clipboard sync is enabled and the GUI agent bridge is active.
   */
  bool
  available() noexcept;

  /**
   * @brief Encode a single v1 clipboard wire frame (10-byte little-endian header + payload).
   */
  clipboard_bridge::payload_t
  encode_frame(kind_e kind, std::uint32_t token, std::span<const std::uint8_t> payload);

  /**
   * @brief Decode a v1 clipboard wire frame; returns nullopt on version, length, or size violations.
   */
  std::optional<decoded_frame_t>
  decode_frame(std::span<const std::uint8_t> raw);

  inline std::optional<decoded_frame_t>
  decode_frame(std::string_view raw) {
    return decode_frame(std::span<const std::uint8_t>(
      reinterpret_cast<const std::uint8_t *>(raw.data()),
      raw.size()));
  }

  /**
   * @brief Encode UTF-8 text into wire frames, spilling to clipboard_blob_store above 60 KiB.
   */
  std::vector<clipboard_bridge::payload_t>
  encode_text_frames(std::string_view utf8_text, std::uint32_t token);

  /**
   * @brief Encode PNG bytes into wire frames, spilling to clipboard_blob_store above 60 KiB.
   */
  std::vector<clipboard_bridge::payload_t>
  encode_image_frames(std::vector<std::uint8_t> png_bytes, std::uint32_t token);

}  // namespace webrtc::clipboard_wire
