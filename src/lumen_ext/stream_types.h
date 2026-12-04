/**
 * @file src/lumen_ext/stream_types.h
 * @brief Minimal data types embedded in stream.cpp structs for Lumen WebRTC support.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

namespace lumen_ext {
  struct webrtc_mic_packet_t {
    std::uint32_t session_id;
    std::vector<std::uint8_t> opus_data;
    std::uint16_t sequence_number;
    std::optional<std::uint32_t> timestamp_ms;
  };

  struct webrtc_mic_queue_t {
    std::mutex mutex;
    std::deque<webrtc_mic_packet_t> queue;

    void
    clear() {
      std::lock_guard<std::mutex> lock(mutex);
      queue.clear();
    }

    void
    erase_session(std::uint32_t session_id) {
      std::lock_guard<std::mutex> lock(mutex);
      std::erase_if(queue, [session_id](const auto &pkt) {
        return pkt.session_id == session_id;
      });
    }

    void
    push(webrtc_mic_packet_t pkt, std::size_t max_queued = 128) {
      std::lock_guard<std::mutex> lock(mutex);
      if (queue.size() >= max_queued) {
        queue.pop_front();
      }
      queue.push_back(std::move(pkt));
    }

    std::deque<webrtc_mic_packet_t>
    take_all() {
      std::deque<webrtc_mic_packet_t> out;
      std::lock_guard<std::mutex> lock(mutex);
      out.swap(queue);
      return out;
    }
  };
}  // namespace lumen_ext
