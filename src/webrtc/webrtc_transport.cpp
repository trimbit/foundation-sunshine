/**
 * @file src/webrtc_transport.cpp
 * @brief Native WebRTC media/input/clipboard/mic transport reusing Lumen's Moonlight pipeline.
 */

#if defined(_WIN32) && !defined(NOMINMAX)
  #define NOMINMAX
#endif

// standard includes
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

// lib includes
#include <boost/asio/ip/address.hpp>
#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
  #ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    #define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
  #endif
#elif defined(__APPLE__) || defined(__linux__)
  #include <pthread.h>
#endif
#include <nlohmann/json.hpp>
#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
#include <rtc/rtc.hpp>
#endif

// local includes
#include "clipboard_wire.h"
#include "webrtc_host.h"
#include "webrtc_protocol.h"
#include "webrtc_rtp.h"
#include "webrtc_transport.h"
#include "src/audio.h"
#include "src/clipboard_blob_store.h"
#include "src/clipboard_bridge.h"
#include "src/config.h"
#include "src/crypto.h"
#include "src/globals.h"
#include "src/input.h"
#include "src/logging.h"
#include "src/network.h"
#include "src/platform/common.h"
#include "src/rtsp.h"
#include "src/stream.h"
#include "src/streaming/abr.h"
#include "src/streaming/bitrate.h"
#include "src/streaming/capture_target.h"
#include "src/streaming/client_framerate.h"
#include "src/streaming/video_pacing.h"
#include "src/uuid.h"
#include "src/video.h"

using namespace std::literals;

#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
extern "C" void juice_set_dscp_tagging_enabled(int enabled);
#endif

namespace webrtc {
  namespace {
#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
    void set_current_thread_name(const char *name) noexcept {
      if (!name || *name == '\0') {
        return;
      }
#ifdef _WIN32
      using set_thread_description_fn = HRESULT(WINAPI *)(HANDLE, PCWSTR);
      static const auto fn_set_thread_description = reinterpret_cast<set_thread_description_fn>(
        reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription"))
      );
      if (fn_set_thread_description) {
        std::wstring wide;
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(name); *p != '\0'; ++p) {
          wide.push_back(static_cast<wchar_t>(*p));
        }
        (void) fn_set_thread_description(GetCurrentThread(), wide.c_str());
      }
#elif defined(__APPLE__)
      pthread_setname_np(name);
#elif defined(__linux__)
      pthread_setname_np(pthread_self(), name);
#endif
    }

    constexpr int kMinBitrateKbps = 500;

    std::atomic<std::uint32_t> g_next_launch_session_id {0x80000001u};

    int resolve_appid(int requested_appid) {
      const auto apps = webrtc::list_apps();
      if (apps.empty()) {
        return 0;
      }

      if (requested_appid > 0) {
        const auto target_str = std::to_string(requested_appid);
        for (const auto &app : apps) {
          if (app.id == target_str) {
            return requested_appid;
          }
        }
      }

      if (requested_appid >= 0 && static_cast<std::size_t>(requested_appid) < apps.size()) {
        try {
          return std::stoi(apps[static_cast<std::size_t>(requested_appid)].id);
        } catch (...) {
        }
      }

      try {
        return std::stoi(apps.front().id);
      } catch (...) {
        return 0;
      }
    }

    class webrtc_session_sink_t;

    struct managed_session_t {
      std::string session_id;
      std::shared_ptr<stream::session_t> stream_session;
      std::shared_ptr<webrtc_session_sink_t> sink;
      std::atomic<bool> host_prepared {false};
      std::atomic<bool> stream_started {false};
      std::atomic<bool> startup_cancelled {false};
      std::mutex startup_mutex;
      std::thread startup_thread;
    };

    std::mutex g_sessions_mutex;
    std::unordered_map<std::string, std::shared_ptr<managed_session_t>> g_sessions;

    void schedule_async_stop(std::string session_id) {
      std::thread([sid = std::move(session_id)]() {
        stop_session(sid);
      }).detach();
    }

    class webrtc_session_sink_t final: public session_sink_t, public std::enable_shared_from_this<webrtc_session_sink_t> {
    public:
      struct init_t {
        std::string session_id;
        std::string client_key;
        std::string app_name;
        std::uint32_t launch_session_id = 0;
        video_codec_e video_codec = video_codec_e::h264;
        bool enable_mic = false;
        bool enable_clipboard = true;
        bool enable_abr = false;
        bool full_range = false;
        rtp_color_space_t rtp_color_space {};
        std::uint16_t playout_delay_min_10ms = 0;
        std::uint16_t playout_delay_max_10ms = 0;
        int target_fps = 60;
        double scale = 1.0;
        int packetsize = 1120;
        int initial_video_bitrate_kbps = 15000;
        int configured_total_bitrate_kbps = 20000;
        std::uint8_t video_pt = 96;
        std::uint8_t video_rtx_pt = 0;
        bool rtx_negotiated = false;
        std::uint32_t video_ssrc = 0;
        std::uint32_t video_rtx_ssrc = 0;
        std::uint8_t playout_delay_ext_id = 0;
        std::uint8_t color_space_ext_id = 0;
        std::uint8_t mid_ext_id = 0;
        std::string video_mid;
        std::uint8_t audio_pt = 111;
        std::uint32_t audio_ssrc = 0;
        std::string cname;
      };

      explicit webrtc_session_sink_t(init_t cfg):
          cfg_ {std::move(cfg)},
          target_video_bitrate_kbps_ {std::max(1000, cfg_.initial_video_bitrate_kbps)},
          configured_total_bitrate_kbps_ {std::max(kMinBitrateKbps, cfg_.configured_total_bitrate_kbps)},
          playout_delay_min_10ms_ {cfg_.playout_delay_min_10ms},
          playout_delay_max_10ms_ {cfg_.playout_delay_max_10ms},
          enable_abr_ {cfg_.enable_abr} {
        auto built = create_video_rtp_packetizer(video_rtp_packetizer_config_t {
          .use_hevc = (cfg_.video_codec == video_codec_e::hevc),
          .codec = cfg_.video_codec,
          .ssrc = cfg_.video_ssrc,
          .cname = cfg_.cname,
          .payload_type = cfg_.video_pt,
          .packetsize = cfg_.packetsize,
          .playout_delay_ext_id = cfg_.playout_delay_ext_id,
          .playout_delay_min_10ms = cfg_.playout_delay_min_10ms,
          .playout_delay_max_10ms = cfg_.playout_delay_max_10ms,
          .mid_ext_id = cfg_.mid_ext_id,
          .mid = cfg_.video_mid,
        });
        video_rtp_config_ = std::move(built.config);
        packetizer_ = std::move(built.packetizer);
        if (video_rtp_config_) {
          video_rtp_clock_.set_start_timestamp(video_rtp_config_->startTimestamp);
        }
      }

      ~webrtc_session_sink_t() override {
        close();
      }

      [[nodiscard]] bool has_peer_failed() const noexcept {
        return peer_failed_.load(std::memory_order_acquire);
      }

      void start_connect_timeout() {
        if (closed_.load(std::memory_order_acquire) || ever_connected_.load(std::memory_order_acquire)) {
          return;
        }
        auto self_weak = weak_from_this();
        std::lock_guard lg {connect_timeout_mutex_};
        if (connect_timeout_task_id_) {
          return;
        }
        connect_timeout_task_id_ = task_pool.pushDelayed([self_weak]() {
          if (auto s = self_weak.lock()) {
            {
              std::lock_guard tlg {s->connect_timeout_mutex_};
              s->connect_timeout_task_id_.reset();
            }
            if (!s->closed_.load(std::memory_order_acquire) &&
                !s->ever_connected_.load(std::memory_order_acquire)) {
              BOOST_LOG(warning) << "WebRTC ["sv << s->cfg_.session_id
                                 << "]: PeerConnection failed to reach Connected within 30s, stopping session"sv;
              schedule_async_stop(s->cfg_.session_id);
            }
          }
        }, 30s).task_id;
      }

      void bind_stream_session(std::weak_ptr<stream::session_t> stream_session) {
        std::lock_guard lg {session_ref_mutex_};
        stream_session_ = std::move(stream_session);
      }

      void bind_peer_and_tracks(
        std::shared_ptr<rtc::PeerConnection> pc,
        std::shared_ptr<rtc::Track> video_track,
        std::shared_ptr<rtc::Track> audio_track
      ) {
        pc_ = std::move(pc);
        video_track_ = std::move(video_track);
        audio_track_ = std::move(audio_track);

        auto self_weak = weak_from_this();

        if (video_track_) {
          auto rtcp_handler = std::make_shared<video_rtcp_handler_t>(
            cfg_.video_ssrc,
            [self_weak](const std::vector<std::uint16_t> &seqs, const rtc::message_callback &) {
              if (auto self = self_weak.lock()) {
                self->handle_nack(seqs);
              }
            },
            [self_weak]() {
              if (auto self = self_weak.lock()) {
                const auto total = self->pli_received_count_.fetch_add(1, std::memory_order_relaxed) + 1;
                const bool dispatched = self->request_idr_throttled();
                BOOST_LOG(info) << "WebRTC ["sv << self->cfg_.session_id
                                << "]: RTCP PLI/FIR received (total="sv << total
                                << ", idr_dispatched="sv << (dispatched ? "yes"sv : "throttled"sv) << ")"sv;
              }
            },
            video_rtcp_handler_t::remb_callback_t {},
            [self_weak](const rtcp_rr_report_t &rr) {
              if (auto self = self_weak.lock()) {
                self->handle_rr(rr);
              }
            }
          );
          video_track_->setMediaHandler(rtcp_handler);
          video_track_->onOpen([self_weak]() {
            if (auto self = self_weak.lock()) {
              bool need_idr = true;
              bool flushed_cached_idr = false;
              {
                std::lock_guard vlock {self->video_send_mutex_};
                if (self->closed_.load(std::memory_order_acquire)) {
                  return;
                }
                self->video_open_.store(true, std::memory_order_release);
                const auto now = std::chrono::steady_clock::now();
                const bool has_fresh_idr =
                  !self->preopen_idr_.empty() &&
                  self->preopen_idr_time_ != std::chrono::steady_clock::time_point {} &&
                  (now - self->preopen_idr_time_) < 3s;
                if (has_fresh_idr) {
                  auto cached_frame_ts = now;
                  if (self->preopen_idr_frame_ts_ != std::chrono::steady_clock::time_point {} &&
                      self->preopen_idr_frame_ts_ <= now) {
                    cached_frame_ts = std::max(self->preopen_idr_frame_ts_, now - 50ms);
                  }
                  flushed_cached_idr = self->enqueue_video_frame_locked(
                    self->preopen_idr_.data(),
                    self->preopen_idr_.size(),
                    true,
                    false,
                    cached_frame_ts,
                    now
                  );
                  need_idr = self->preopen_pframe_seen_;
                  {
                    std::lock_guard glock {self->gate_mutex_};
                    if (need_idr) {
                      self->idr_gate_.require_idr(false, now);
                    } else {
                      self->idr_gate_.reset();
                    }
                  }
                } else {
                  std::lock_guard glock {self->gate_mutex_};
                  self->idr_gate_.require_idr(false, now);
                }
                self->preopen_idr_.clear();
                self->preopen_idr_.shrink_to_fit();
                self->preopen_idr_frame_ts_ = {};
                self->preopen_pframe_seen_ = false;
              }
              self->on_startup_video_open();
              if (flushed_cached_idr) {
                self->pacer_waiter_.notify_one();
              }
              BOOST_LOG(info) << "WebRTC ["sv << self->cfg_.session_id
                              << "]: video track open (cached_idr="sv << (flushed_cached_idr ? "flushed"sv : "none"sv)
                              << ", request_idr="sv << (need_idr ? "yes"sv : "no"sv) << ")"sv;
              if (need_idr) {
                const bool sent = self->request_idr_now();
                std::lock_guard glock {self->gate_mutex_};
                self->idr_gate_.on_idr_dispatch_result(sent, std::chrono::steady_clock::now());
              }
            }
          });
          video_track_->onClosed([self_weak]() {
            if (auto self = self_weak.lock()) {
              self->video_open_.store(false, std::memory_order_release);
            }
          });
        }

        if (audio_track_) {
          audio_track_->onOpen([self_weak]() {
            if (auto self = self_weak.lock()) {
              self->audio_open_.store(true, std::memory_order_release);
              BOOST_LOG(info) << "WebRTC ["sv << self->cfg_.session_id << "]: audio track open"sv;
            }
          });
          audio_track_->onClosed([self_weak]() {
            if (auto self = self_weak.lock()) {
              self->audio_open_.store(false, std::memory_order_release);
            }
          });
          if (cfg_.enable_mic && config::audio.stream_mic) {
            audio_track_->onMessage(
              [self_weak](rtc::binary message) {
                if (auto self = self_weak.lock()) {
                  self->handle_incoming_mic_rtp(message);
                }
              },
              nullptr
            );
          }
        }

        if (pc_) {
          pc_->onDataChannel([self_weak](std::shared_ptr<rtc::DataChannel> dc) {
            if (auto self = self_weak.lock()) {
              self->attach_datachannel(std::move(dc));
            }
          });
          pc_->onStateChange([self_weak](rtc::PeerConnection::State state) {
            auto self = self_weak.lock();
            if (!self) {
              return;
            }
            BOOST_LOG(info) << "WebRTC ["sv << self->cfg_.session_id << "]: PeerConnection state="sv << state;
            if (state == rtc::PeerConnection::State::Connected) {
              self->ever_connected_.store(true, std::memory_order_release);
              self->cancel_connect_timeout();
              const auto prev = self->disconnect_gen_.fetch_add(1, std::memory_order_acq_rel);
              if (prev > 0 && !self->closed_.load(std::memory_order_acquire)) {
                BOOST_LOG(info) << "WebRTC ["sv << self->cfg_.session_id << "]: ICE recovered within grace period, requesting IDR"sv;
                self->request_idr_now();
              }
            } else if (state == rtc::PeerConnection::State::Disconnected) {
              if (!self->closed_.load(std::memory_order_acquire)) {
                const auto gen = self->disconnect_gen_.fetch_add(1, std::memory_order_acq_rel) + 1;
                std::thread([self_weak, gen]() {
                  for (int i = 0; i < 20; ++i) {
                    std::this_thread::sleep_for(250ms);
                    auto s = self_weak.lock();
                    if (!s || s->closed_.load(std::memory_order_acquire) ||
                        s->disconnect_gen_.load(std::memory_order_acquire) != gen) {
                      return;
                    }
                  }
                  if (auto s = self_weak.lock()) {
                    if (!s->closed_.load(std::memory_order_acquire) &&
                        s->disconnect_gen_.load(std::memory_order_acquire) == gen) {
                      BOOST_LOG(warning) << "WebRTC ["sv << s->cfg_.session_id << "]: ICE still disconnected after 5s grace period, stopping session"sv;
                      schedule_async_stop(s->cfg_.session_id);
                    }
                  }
                }).detach();
              }
            } else if (state == rtc::PeerConnection::State::Failed ||
                       state == rtc::PeerConnection::State::Closed) {
              self->peer_failed_.store(true, std::memory_order_release);
              self->cancel_connect_timeout();
              if (!self->closed_.load(std::memory_order_acquire)) {
                schedule_async_stop(self->cfg_.session_id);
              }
            }
          });
        }

        pacer_running_.store(true, std::memory_order_release);
        pacer_thread_ = std::thread([this]() {
          pacer_loop();
        });
      }

      bool enqueue_video_frame_locked(
        const std::uint8_t *data,
        std::size_t size,
        bool is_idr,
        bool backlog_exceeded,
        std::chrono::steady_clock::time_point frame_ts,
        std::chrono::steady_clock::time_point enqueue_now
      ) {
        if (!data || size == 0) {
          return false;
        }
        const bool was_epoch_set = video_rtp_clock_.epoch_set();
        const std::uint32_t rtp_ts = video_rtp_clock_.next(frame_ts);
        if (!was_epoch_set && video_rtp_clock_.epoch_set()) {
          video_epoch_steady_ns_.store(
            std::chrono::duration_cast<std::chrono::nanoseconds>(video_rtp_clock_.epoch().time_since_epoch()).count(),
            std::memory_order_relaxed
          );
          video_epoch_ready_.store(true, std::memory_order_release);
        }

        const std::size_t max_frag = static_cast<std::size_t>(std::clamp(cfg_.packetsize, 512, 1200));
        const std::size_t approx_packets = std::max<std::size_t>(1u, (size + max_frag - 1u) / max_frag);

        // Allocate rtc::Message once on enqueue so pacer_thread_ moves it straight into
        // libdatachannel's packetizer with zero second full-frame copy and zero duplicate NAL scan.
        auto frame_msg = rtc::make_message(size);
        std::memcpy(frame_msg->data(), data, size);

        queued_video_frame_t frame {};
        frame.frame_msg = std::move(frame_msg);
        frame.is_idr = is_idr;
        frame.rtp_timestamp = rtp_ts;
        frame.enqueued_at = enqueue_now;
        frame.approx_packets = approx_packets;

        {
          std::lock_guard qlock {pacer_mutex_};
          // Dropping stale unpacketized frames on IDR backlog recovery guarantees contiguous RTP
          // sequence numbers (packetization happens strictly on pacer_thread_ right before transmit).
          if (is_idr && backlog_exceeded) {
            rtx_.reset_queue(false);
            pacer_queue_.clear();
            pacer_queued_approx_packets_ = 0;
          }
          pacer_queued_approx_packets_ += frame.approx_packets;
          pacer_queue_.push_back(std::move(frame));
          pacer_queued_frames_.store(pacer_queue_.size(), std::memory_order_release);
        }
        return true;
      }

      void send_video(
        const std::uint8_t *data,
        std::size_t size,
        bool is_idr,
        std::optional<std::chrono::steady_clock::time_point> frame_timestamp
      ) override {
        if (closed_.load(std::memory_order_acquire) || !data || size == 0) {
          return;
        }

        const auto enqueue_now = std::chrono::steady_clock::now();
        const auto frame_ts = frame_timestamp.value_or(enqueue_now);

        bool should_notify_pacer = false;
        idr_gate_action_t action {};
        std::chrono::milliseconds head_age {0};
        std::size_t queued_packets = 0;
        bool backlog_exceeded = false;

        {
          std::lock_guard vlock {video_send_mutex_};
          if (closed_.load(std::memory_order_acquire)) {
            return;
          }
          if (!video_open_.load(std::memory_order_acquire)) {
            // Cache the most recent compliant IDR encoded while DTLS/SRTP is still finishing so
            // onOpen() can deliver an immediately decodable first frame without overflowing receiver buffers.
            constexpr std::size_t kMaxPreopenIdrBytes = 4 * 1024 * 1024;
            const std::size_t max_frag = static_cast<std::size_t>(std::clamp(cfg_.packetsize, 512, 1200));
            const std::size_t approx_packets = std::max<std::size_t>(1u, (size + max_frag - 1u) / max_frag);
            if (is_idr && size <= kMaxPreopenIdrBytes && approx_packets <= kWebRtcMaxReceiverFramePackets) {
              preopen_idr_.assign(data, data + size);
              preopen_idr_time_ = enqueue_now;
              preopen_idr_frame_ts_ = frame_ts;
              preopen_pframe_seen_ = false;
            } else if (!preopen_idr_.empty()) {
              preopen_pframe_seen_ = true;
            }
            return;
          }

          // Check pacing queue backlog BEFORE admitting. Exact receiver packet ceiling
          // enforcement runs right after packetization on pacer_thread_ (with sequence rollback).
          {
            std::lock_guard qlock {pacer_mutex_};
            queued_packets = pacer_queued_approx_packets_;
            if (!pacer_queue_.empty()) {
              const auto raw_age = enqueue_now - pacer_queue_.front().enqueued_at;
              if (raw_age > std::chrono::steady_clock::duration::zero()) {
                head_age = std::chrono::duration_cast<std::chrono::milliseconds>(raw_age);
              }
              backlog_exceeded = is_pacer_backlog_exceeded(queued_packets, head_age);
            }
          }

          {
            std::lock_guard glock {gate_mutex_};
            action = idr_gate_.evaluate(is_idr, backlog_exceeded, enqueue_now);
          }

          if (action.log_backlog_drop) {
            std::lock_guard qlock {pacer_mutex_};
            pacer_queue_.clear();
            pacer_queued_approx_packets_ = 0;
            pacer_queued_frames_.store(0, std::memory_order_release);
            rtx_.reset_queue(false);  // Ignore late NACKs until the recovery IDR starts.
          }

          if (action.admit) {
            should_notify_pacer = enqueue_video_frame_locked(
              data,
              size,
              is_idr,
              backlog_exceeded,
              frame_ts,
              enqueue_now
            );
          }
        }

        if (action.log_backlog_drop) {
          backlog_drop_count_.fetch_add(1, std::memory_order_relaxed);
          BOOST_LOG(warning) << "WebRTC ["sv << cfg_.session_id
                             << "]: pacing backlog drop (head_age="sv << head_age.count()
                             << "ms, queued_pkts="sv << queued_packets
                             << ") -> requesting IDR"sv;
        }

        if (action.dispatch_idr) {
          const bool sent = request_idr_throttled();
          std::lock_guard glock {gate_mutex_};
          idr_gate_.on_idr_dispatch_result(sent, std::chrono::steady_clock::now());
          return;
        }
        if (should_notify_pacer) {
          pacer_waiter_.notify_one();
        }
      }

      void send_audio(
        const std::uint8_t *data,
        std::size_t size,
        int packet_duration_ms
      ) override {
        if (closed_.load(std::memory_order_acquire) || !audio_open_.load(std::memory_order_acquire) || !audio_track_ || !data || size == 0) {
          return;
        }

        const std::uint16_t seq = audio_seq_++;
        const auto frame = audio_rtp_clock_.next(packet_duration_ms);
        const std::uint32_t ts = frame.timestamp;

        auto rtp = build_opus_rtp_packet(
          cfg_.audio_pt,
          frame.marker,
          seq,
          ts,
          cfg_.audio_ssrc,
          data,
          size
        );

        try {
          if (audio_track_->isOpen()) {
            audio_track_->send(std::move(rtp));
            ++audio_sr_packet_count_;
            audio_sr_octet_count_ += static_cast<std::uint32_t>(size);
            maybe_send_audio_rtcp_sr(ts, frame.marker);
          }
        } catch (const std::exception &e) {
          BOOST_LOG(debug) << "WebRTC ["sv << cfg_.session_id << "]: audio send error: "sv << e.what();
        }
      }

      static constexpr std::size_t kMaxDataChannelClipboardBytes = 192 * 1024;
      static constexpr std::size_t kMaxInlineClipboardPngBytes = 140 * 1024;
      static constexpr std::size_t kMaxClipboardQueueDepth = 16;

      bool send_clipboard(const clipboard_bridge::payload_t &wire_bytes) override {
        if (closed_.load(std::memory_order_acquire) || !cfg_.enable_clipboard) {
          return false;
        }
        auto dc = get_control_dc();
        if (!dc || !dc->isOpen()) {
          return false;
        }

        // Cheap non-blocking pre-validation so controlBroadcastThread never blocks
        // on clipboard_blob_store I/O or oversized base64 encoding while holding _sessions.lock().
        if (wire_bytes.size() < clipboard_wire::kWireHeaderBytes ||
            wire_bytes[0] != clipboard_wire::kWireVersion) {
          return false;
        }
        const auto kind = static_cast<clipboard_wire::kind_e>(wire_bytes[1]);
        if (kind != clipboard_wire::kind_e::text &&
            kind != clipboard_wire::kind_e::png &&
            kind != clipboard_wire::kind_e::ref &&
            kind != clipboard_wire::kind_e::file_offer) {
          return false;
        }
        const std::size_t payload_size = wire_bytes.size() - clipboard_wire::kWireHeaderBytes;
        if (kind == clipboard_wire::kind_e::text && payload_size > kMaxDataChannelClipboardBytes - 128) {
          return false;
        }
        if (kind == clipboard_wire::kind_e::png && payload_size > kMaxInlineClipboardPngBytes) {
          return false;
        }
        if (kind == clipboard_wire::kind_e::file_offer && payload_size > kMaxDataChannelClipboardBytes - 128) {
          return false;
        }
        if (kind == clipboard_wire::kind_e::ref) {
          try {
            const auto *p = reinterpret_cast<const char *>(wire_bytes.data() + clipboard_wire::kWireHeaderBytes);
            const auto ref = nlohmann::json::parse(p, p + payload_size);
            const auto id = ref.value("id", std::string {});
            const auto mime = ref.value("mime", std::string {});
            const auto declared_size = ref.value("size", std::size_t {0});
            if (id.empty() || id.size() > 128 || declared_size == 0 || declared_size > clipboard_wire::kMaxBlobBytes) {
              return false;
            }
            const auto semi = mime.find(';');
            const auto essence = (semi == std::string::npos) ? mime : mime.substr(0, semi);
            if (!essence.empty() && essence != "image/png" && essence.rfind("text/", 0) != 0 &&
                essence != "application/vnd.sunshine.file-offer+json") {
              return false;
            }
          } catch (...) {
            return false;
          }
        }

        {
          std::lock_guard lg {clipboard_mutex_};
          if (clipboard_stopping_) {
            return false;
          }
          if (clipboard_queue_.size() >= kMaxClipboardQueueDepth) {
            clipboard_queue_.pop_front();
          }
          clipboard_queue_.push_back(wire_bytes);
          if (!clipboard_thread_.joinable()) {
            clipboard_thread_ = std::thread([this]() { clipboard_worker_loop(); });
          }
        }
        clipboard_cv_.notify_one();
        return true;
      }

      void on_bitrate_updated(int video_bitrate_kbps) override {
        if (video_bitrate_kbps > 0) {
          target_video_bitrate_kbps_.store(video_bitrate_kbps, std::memory_order_relaxed);
        }
      }

      [[nodiscard]] bool abr_enabled() const noexcept override {
        return enable_abr_.load(std::memory_order_relaxed);
      }

      void mark_stopping_by_manager() noexcept {
        stopping_by_manager_.store(true, std::memory_order_release);
      }

      [[nodiscard]] bool is_closed() const noexcept {
        return closed_.load(std::memory_order_acquire);
      }

      void configure_native_abr(bool enabled, int cur_kbps, int ceil_kbps) {
        if (!enabled) {
          abr::disable(cfg_.client_key);
          return;
        }
        const int max_kbps = std::max(kMinBitrateKbps, ceil_kbps);
        const int min_kbps = std::min(2000, max_kbps);
        abr::config_t cfg {};
        cfg.enabled = true;
        cfg.mode = abr::mode_e::BALANCED;
        cfg.min_bitrate_kbps = min_kbps;
        cfg.max_bitrate_kbps = max_kbps;
        cfg.client_min_kbps = min_kbps;
        cfg.client_max_kbps = max_kbps;
        abr::enable(cfg_.client_key, cfg, std::clamp(cur_kbps, min_kbps, max_kbps), cfg_.app_name);
      }

      void notify_stream_started() {
        if (closed_.load(std::memory_order_acquire)) {
          return;
        }
        if (enable_abr_.load(std::memory_order_acquire)) {
          if (auto ss = lock_stream_session()) {
            const int cur = stream::session::current_total_bitrate_kbps(*ss);
            const int ceil_kbps = std::max(cur, configured_total_bitrate_kbps_.load(std::memory_order_relaxed));
            const int host_cap = config::host_max_bitrate_kbps();
            const int effective_ceil = (host_cap > 0) ? std::min(ceil_kbps, host_cap) : ceil_kbps;
            configure_native_abr(true, cur, effective_ceil);
          }
        }
        on_startup_stream_started();
      }

      void close() override {
        if (closed_.exchange(true, std::memory_order_acq_rel)) {
          return;
        }

        const bool external_close = !stopping_by_manager_.load(std::memory_order_acquire);

        cancel_connect_timeout();
        on_startup_close();
        abr::cleanup(cfg_.client_key);
        {
          std::lock_guard vlock {video_send_mutex_};
          video_open_.store(false, std::memory_order_release);
          preopen_idr_.clear();
          preopen_idr_.shrink_to_fit();
          preopen_idr_frame_ts_ = {};
          preopen_pframe_seen_ = false;
        }
        audio_open_.store(false, std::memory_order_release);

        {
          std::lock_guard qlock {pacer_mutex_};
          pacer_running_.store(false, std::memory_order_release);
        }
        pacer_waiter_.notify_all();
        if (pacer_thread_.joinable() && pacer_thread_.get_id() != std::this_thread::get_id()) {
          pacer_thread_.join();
        }
        {
          std::lock_guard qlock {pacer_mutex_};
          rtx_.reset_queue(false);
          pacer_queue_.clear();
          pacer_queued_approx_packets_ = 0;
          pacer_queued_frames_.store(0, std::memory_order_release);
        }

        BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: transport summary"
                        << " frames="sv << video_frames_sent_.load(std::memory_order_relaxed)
                        << " idrs="sv << video_idrs_sent_.load(std::memory_order_relaxed)
                        << " pli="sv << pli_received_count_.load(std::memory_order_relaxed)
                        << " nack="sv << nack_packets_received_.load(std::memory_order_relaxed)
                        << "("sv << nack_seqs_received_.load(std::memory_order_relaxed) << " seqs)"sv
                        << " rtx="sv << rtx_sent_count_.load(std::memory_order_relaxed)
                        << " rtx_built="sv << rtx_built_count_.load(std::memory_order_relaxed)
                        << " rtx_queued="sv << rtx_.nacks_queued.load(std::memory_order_relaxed)
                        << " rtx_dedup="sv << rtx_.nacks_duplicate.load(std::memory_order_relaxed)
                        << " rtx_dropped="sv << rtx_.nacks_dropped.load(std::memory_order_relaxed)
                        << " rtx_miss="sv << rtx_miss_count_.load(std::memory_order_relaxed)
                        << " pq_drop="sv << backlog_drop_count_.load(std::memory_order_relaxed)
                        << " preempt="sv << pacer_preempt_count_.load(std::memory_order_relaxed)
                        << " max_span_ms="sv << (static_cast<double>(pacer_session_max_span_us_.load(std::memory_order_relaxed)) / 1000.0)
                        << "(wait="sv << (static_cast<double>(pacer_session_max_wait_us_.load(std::memory_order_relaxed)) / 1000.0)
                        << ",send="sv << (static_cast<double>(pacer_session_max_send_us_.load(std::memory_order_relaxed)) / 1000.0)
                        << ",pkts="sv << pacer_session_max_pkts_.load(std::memory_order_relaxed) << ")"sv
                        << " startup_idr="sv << startup_reinforce_count_.load(std::memory_order_relaxed);

        {
          std::lock_guard lg {resize_mutex_};
          resize_stopping_ = true;
          has_pending_resize_ = false;
        }
        resize_cv_.notify_all();
        if (resize_thread_.joinable() && resize_thread_.get_id() != std::this_thread::get_id()) {
          resize_thread_.join();
        }

        {
          std::lock_guard lg {clipboard_mutex_};
          clipboard_stopping_ = true;
          clipboard_queue_.clear();
        }
        clipboard_cv_.notify_all();
        if (clipboard_thread_.joinable() && clipboard_thread_.get_id() != std::this_thread::get_id()) {
          clipboard_thread_.join();
        }

        if (pc_) {
          try {
            pc_->resetCallbacks();
          } catch (...) {
          }
        }

        std::shared_ptr<rtc::DataChannel> old_control_dc;
        std::shared_ptr<rtc::DataChannel> old_motion_dc;
        {
          std::lock_guard lg {dc_mutex_};
          old_control_dc = std::move(control_dc_);
          old_motion_dc = std::move(motion_dc_);
        }
        if (old_control_dc) {
          try {
            old_control_dc->resetCallbacks();
            old_control_dc->close();
          } catch (...) {
          }
        }
        if (old_motion_dc) {
          try {
            old_motion_dc->resetCallbacks();
            old_motion_dc->close();
          } catch (...) {
          }
        }

        if (video_track_) {
          try {
            video_track_->close();
          } catch (...) {
          }
        }
        if (audio_track_) {
          try {
            audio_track_->close();
          } catch (...) {
          }
        }
        if (pc_) {
          try {
            pc_->close();
          } catch (...) {
          }
        }

        if (external_close) {
          schedule_async_stop(cfg_.session_id);
        }
      }

    private:
      void cancel_connect_timeout() {
        std::optional<task_pool_util::TaskPool::task_id_t> id;
        {
          std::lock_guard lg {connect_timeout_mutex_};
          id = connect_timeout_task_id_;
          connect_timeout_task_id_.reset();
        }
        if (id) {
          task_pool.cancel(*id);
        }
      }

      void apply_startup_idr_action(
        const startup_idr_action_t &action,
        std::uint64_t gen,
        std::vector<task_pool_util::TaskPool::task_id_t> to_cancel
      ) {
        for (const auto &id : to_cancel) {
          task_pool.cancel(id);
        }
        if (!action.schedule_delays.empty() && !closed_.load(std::memory_order_acquire)) {
          auto self_weak = weak_from_this();
          std::vector<task_pool_util::TaskPool::task_id_t> added;
          added.reserve(action.schedule_delays.size());
          for (const auto delay : action.schedule_delays) {
            auto id = task_pool.pushDelayed([self_weak, gen]() {
              if (auto self = self_weak.lock()) {
                self->on_startup_idr_timer(gen);
              }
            }, delay).task_id;
            added.push_back(id);
          }
          std::vector<task_pool_util::TaskPool::task_id_t> stale_added;
          {
            std::lock_guard lg {startup_idr_mutex_};
            if (closed_.load(std::memory_order_acquire) || startup_idr_.generation() != gen) {
              stale_added = std::move(added);
            } else {
              startup_idr_task_ids_.insert(startup_idr_task_ids_.end(), added.begin(), added.end());
            }
          }
          for (const auto &id : stale_added) {
            task_pool.cancel(id);
          }
        }
        if (action.request_idr_now && !closed_.load(std::memory_order_acquire)) {
          request_idr_now();
        }
      }

      void on_startup_video_open() {
        startup_idr_action_t action {};
        std::uint64_t gen = 0;
        std::vector<task_pool_util::TaskPool::task_id_t> to_cancel;
        {
          std::lock_guard lg {startup_idr_mutex_};
          action = startup_idr_.on_video_open();
          gen = startup_idr_.generation();
          if (action.cancel_timers) {
            to_cancel.swap(startup_idr_task_ids_);
          }
        }
        apply_startup_idr_action(action, gen, std::move(to_cancel));
      }

      void on_startup_stream_started() {
        startup_idr_action_t action {};
        std::uint64_t gen = 0;
        std::vector<task_pool_util::TaskPool::task_id_t> to_cancel;
        {
          std::lock_guard lg {startup_idr_mutex_};
          action = startup_idr_.on_stream_started();
          gen = startup_idr_.generation();
          if (action.cancel_timers) {
            to_cancel.swap(startup_idr_task_ids_);
          }
        }
        apply_startup_idr_action(action, gen, std::move(to_cancel));
      }

      void on_startup_first_idr_sent() {
        startup_idr_action_t action {};
        std::uint64_t gen = 0;
        std::vector<task_pool_util::TaskPool::task_id_t> to_cancel;
        {
          std::lock_guard lg {startup_idr_mutex_};
          if (startup_idr_.first_idr_sent()) {
            return;
          }
          action = startup_idr_.on_first_idr_sent();
          gen = startup_idr_.generation();
          if (action.cancel_timers) {
            to_cancel.swap(startup_idr_task_ids_);
          }
        }
        apply_startup_idr_action(action, gen, std::move(to_cancel));
      }

      void on_startup_idr_timer(std::uint64_t gen) {
        if (closed_.load(std::memory_order_acquire)) {
          return;
        }
        startup_idr_action_t action {};
        std::size_t dispatched = 0;
        {
          std::lock_guard lg {startup_idr_mutex_};
          action = startup_idr_.on_timer_fired(gen);
          dispatched = startup_idr_.reinforcements_dispatched();
        }
        if (action.request_idr_now && !closed_.load(std::memory_order_acquire)) {
          startup_reinforce_count_.fetch_add(1, std::memory_order_relaxed);
          const bool sent = request_idr_now();
          BOOST_LOG(debug) << "WebRTC ["sv << cfg_.session_id
                           << "]: startup IDR reinforcement #"sv << dispatched
                           << " (dispatched="sv << (sent ? "yes"sv : "no"sv) << ")"sv;
        }
      }

      void on_startup_client_confirmed() {
        startup_idr_action_t action {};
        std::uint64_t gen = 0;
        std::vector<task_pool_util::TaskPool::task_id_t> to_cancel;
        {
          std::lock_guard lg {startup_idr_mutex_};
          if (startup_idr_.confirmed()) {
            return;
          }
          action = startup_idr_.on_client_confirmed();
          gen = startup_idr_.generation();
          if (action.cancel_timers) {
            to_cancel.swap(startup_idr_task_ids_);
          }
        }
        apply_startup_idr_action(action, gen, std::move(to_cancel));
      }

      void on_startup_close() {
        std::vector<task_pool_util::TaskPool::task_id_t> to_cancel;
        {
          std::lock_guard lg {startup_idr_mutex_};
          (void) startup_idr_.on_close();
          to_cancel.swap(startup_idr_task_ids_);
        }
        for (const auto &id : to_cancel) {
          task_pool.cancel(id);
        }
      }

      std::shared_ptr<stream::session_t> lock_stream_session() {
        std::lock_guard lg {session_ref_mutex_};
        return stream_session_.lock();
      }

      std::shared_ptr<rtc::DataChannel> get_control_dc() {
        std::lock_guard lg {dc_mutex_};
        return control_dc_;
      }

      bool request_idr_now() {
        if (auto ss = lock_stream_session()) {
          stream::session::request_idr(*ss);
          return true;
        }
        return false;
      }

      bool request_idr_throttled() {
        auto ss = lock_stream_session();
        if (!ss) {
          return false;
        }
        const auto now = std::chrono::steady_clock::now();
        {
          std::lock_guard lg {idr_mutex_};
          if (last_idr_request_ != std::chrono::steady_clock::time_point {} &&
              (now - last_idr_request_) < kWebRtcIdrThrottleInterval) {
            return false;
          }
          last_idr_request_ = now;
        }
        stream::session::request_idr(*ss);
        return true;
      }

      void attach_datachannel(std::shared_ptr<rtc::DataChannel> dc) {
        if (!dc) {
          return;
        }
        const auto label = dc->label();
        BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: DataChannel opened label="sv << label;

        auto self_weak = weak_from_this();
        if (label == "control") {
          std::shared_ptr<rtc::DataChannel> prev_dc;
          {
            std::lock_guard lg {dc_mutex_};
            if (closed_.load(std::memory_order_acquire)) {
              try {
                dc->resetCallbacks();
                dc->close();
              } catch (...) {
              }
              return;
            }
            prev_dc = std::exchange(control_dc_, dc);
          }
          if (prev_dc && prev_dc != dc) {
            try {
              prev_dc->resetCallbacks();
              prev_dc->close();
            } catch (...) {
            }
          }
          dc->onMessage(
            [self_weak](rtc::binary data) {
              if (auto self = self_weak.lock()) {
                self->handle_binary_input(data);
              }
            },
            [self_weak](rtc::string text) {
              if (auto self = self_weak.lock()) {
                self->handle_control_json(text);
              }
            }
          );
        } else if (label == "motion") {
          std::shared_ptr<rtc::DataChannel> prev_dc;
          {
            std::lock_guard lg {dc_mutex_};
            if (closed_.load(std::memory_order_acquire)) {
              try {
                dc->resetCallbacks();
                dc->close();
              } catch (...) {
              }
              return;
            }
            prev_dc = std::exchange(motion_dc_, dc);
          }
          if (prev_dc && prev_dc != dc) {
            try {
              prev_dc->resetCallbacks();
              prev_dc->close();
            } catch (...) {
            }
          }
          dc->onMessage(
            [self_weak](rtc::binary data) {
              if (auto self = self_weak.lock()) {
                self->handle_binary_input(data);
              }
            },
            nullptr
          );
        }
      }

      void handle_binary_input(const rtc::binary &data) {
        if (closed_.load(std::memory_order_acquire) || data.empty()) {
          return;
        }
        auto ss = lock_stream_session();
        if (!ss) {
          return;
        }
        auto inp = stream::session::get_input(*ss);
        if (!inp) {
          return;
        }
        std::vector<std::uint8_t> bytes(data.size());
        std::memcpy(bytes.data(), data.data(), data.size());
        input::passthrough(inp, std::move(bytes));
      }

      void handle_control_json(const rtc::string &text) {
        if (closed_.load(std::memory_order_acquire) || text.empty()) {
          return;
        }
        try {
          nlohmann::json msg = nlohmann::json::parse(text);
          if (!msg.is_object()) {
            return;
          }
          const auto type = json_string_or(msg, "type");
          if (type == "idr") {
            request_idr_throttled();
          } else if (type == "first_frame") {
            on_startup_client_confirmed();
          } else if (type == "resize") {
            const int req_w = json_int_or(msg, "width", 0);
            const int req_h = json_int_or(msg, "height", 0);
            std::optional<double> req_scale;
            if (const auto it = msg.find("scale"); it != msg.end() && it->is_number()) {
              const double s = it->get<double>();
              if (std::isfinite(s) && s >= 1.0 && s <= 2.0) {
                req_scale = s;
              }
            }
            const bool has_dims = (req_w >= 640 && req_h >= 360);
            if (has_dims || req_scale.has_value()) {
              schedule_resize(has_dims ? req_w : 0, has_dims ? req_h : 0, req_scale);
            }
          } else if (type == "set_scale") {
            if (const auto it = msg.find("scale"); it != msg.end() && it->is_number()) {
              const double req_scale = it->get<double>();
              if (std::isfinite(req_scale) && req_scale >= 1.0 && req_scale <= 2.0) {
                schedule_resize(0, 0, req_scale);
              }
            }
          } else if (type == "set_bitrate") {
            const int req_kbps = std::clamp(json_int_or(msg, "bitrateKbps", 0), 1000, 500000);
            {
              std::lock_guard glock {gate_mutex_};
              oversized_idr_guard_.cancel();
            }
            if (auto ss = lock_stream_session()) {
              const bool ok = stream::session::set_session_bitrate(*ss, req_kbps, false);
              const int actual = stream::session::current_total_bitrate_kbps(*ss);
              if (ok) {
                configured_total_bitrate_kbps_.store(req_kbps, std::memory_order_relaxed);
                if (enable_abr_.load(std::memory_order_acquire)) {
                  const int host_cap = config::host_max_bitrate_kbps();
                  const int effective_ceil = (host_cap > 0) ? std::min(actual, host_cap) : actual;
                  configure_native_abr(true, actual, effective_ceil);
                }
                BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: live bitrate set to "sv << actual << " Kbps"sv;
              }
              send_control_json({
                {"type", "bitrate"},
                {"ok", ok},
                {"bitrateKbps", actual},
              });
            }
          } else if (type == "set_fps_cap") {
            const int raw_fps = json_int_or(msg, "fps", 0);
            const int req_fps = (raw_fps > 0) ? std::clamp(raw_fps, 1, 240) : 0;
            bool ok = false;
            if (auto ss = lock_stream_session()) {
              ok = stream::session::set_fps_cap(*ss, req_fps);
              if (ok) {
                if (req_fps > 0) {
                  BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: live FPS cap set to "sv << req_fps << " FPS"sv;
                } else {
                  BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: live FPS cap cleared"sv;
                }
              }
            }
            send_control_json({
              {"type", "fps_cap"},
              {"ok", ok},
              {"fps", req_fps},
            });
          } else if (type == "set_jitter_mode") {
            const auto mode = normalize_jitter_mode(json_string_or(msg, "mode", "ultra"));
            const auto [min_10ms, max_10ms] = resolve_playout_delay_bounds_10ms(mode);
            playout_delay_min_10ms_.store(min_10ms, std::memory_order_release);
            playout_delay_max_10ms_.store(max_10ms, std::memory_order_release);
            BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: live jitterMode="sv << mode
                            << " (playout-delay="sv << min_10ms << '/' << max_10ms << ")"sv;
            send_control_json({
              {"type", "jitter_mode"},
              {"ok", true},
              {"jitterMode", mode},
            });
          } else if (type == "set_abr") {
            const bool enabled = json_bool_or(msg, "enabled", false);
            enable_abr_.store(enabled, std::memory_order_release);
            if (!enabled) {
              abr::disable(cfg_.client_key);
            } else if (auto ss = lock_stream_session()) {
              const int cur = stream::session::current_total_bitrate_kbps(*ss);
              const int ceil_kbps = std::max(cur, configured_total_bitrate_kbps_.load(std::memory_order_relaxed));
              const int host_cap = config::host_max_bitrate_kbps();
              const int effective_ceil = (host_cap > 0) ? std::min(ceil_kbps, host_cap) : ceil_kbps;
              configure_native_abr(true, cur, effective_ceil);
            }
            BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: live ABR="sv << (enabled ? "on"sv : "off"sv);
            send_control_json({
              {"type", "abr"},
              {"enabled", enabled},
            });
          } else if (type == "list_displays") {
            auto self_weak = weak_from_this();
            std::thread([self_weak]() {
              auto self = self_weak.lock();
              if (!self) {
                return;
              }
              const auto displays_snapshot = ::webrtc::list_host_displays();
              nlohmann::json displays_json = nlohmann::json::array();
              for (const auto &d : displays_snapshot.displays) {
                nlohmann::json item {
                  { "index", d.index },
                  { "name", d.name },
                  { "primary", d.primary },
                };
                if (!d.label.empty()) {
                  item["label"] = d.label;
                }
                displays_json.push_back(std::move(item));
              }
              self->send_control_json({
                { "type", "displays" },
                { "displays", std::move(displays_json) },
                { "activeIndex", displays_snapshot.active_index },
              });
            }).detach();
          } else if (type == "switch_display") {
            const int idx = json_int_or(msg, "index", -1);
            if (idx >= 0) {
              BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: switching display to index="sv << idx;
              mail::man->event<int>(mail::switch_display)->raise(idx);
              send_control_json({
                {"type", "display_switched"},
                {"index", idx},
              });
            }
          } else if (type == "host_action") {
            const auto action = json_string_or(msg, "action", "");
            bool ok = false;
#ifdef _WIN32
            if (action == "wake_display") {
              SetThreadExecutionState(ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
              INPUT inp {};
              inp.type = INPUT_MOUSE;
              inp.mi.dwFlags = MOUSEEVENTF_MOVE;
              SendInput(1, &inp, sizeof(INPUT));
              ok = true;
            } else if (action == "sleep_display") {
              SendNotifyMessageW(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, static_cast<LPARAM>(2));
              ok = true;
            } else if (action == "lock") {
              ok = LockWorkStation() != 0;
            } else if (action == "sleep") {
              std::thread([]() {
                STARTUPINFOW si {};
                si.cb = sizeof(si);
                PROCESS_INFORMATION pi {};
                wchar_t cmd[] = L"rundll32.exe powrprof.dll,SetSuspendState 0,1,0";
                if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                  CloseHandle(pi.hThread);
                  CloseHandle(pi.hProcess);
                }
              }).detach();
              ok = true;
            }
#endif
            BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: host_action="sv << action << " ok="sv << (ok ? "yes"sv : "no"sv);
            send_control_json({
              {"type", "host_action_result"},
              {"action", action},
              {"ok", ok},
            });
          } else if (type == "set_host_cursor") {
            const bool current_cursor = std::atomic_ref<bool>(display_cursor).load(std::memory_order_relaxed);
            const bool show = msg.contains("enabled") ? json_bool_or(msg, "enabled", current_cursor) : !current_cursor;
            std::atomic_ref<bool>(display_cursor).store(show, std::memory_order_relaxed);
            BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id << "]: host cursor="sv << (show ? "on"sv : "off"sv);
            send_control_json({
              {"type", "host_cursor"},
              {"enabled", show},
            });
          } else if (type == "stats") {
            auto ss = lock_stream_session();
            if (!ss) {
              return;
            }
            const auto stats = parse_control_stats_object(msg);
            if (stats.fps > 0.0 || (stats.video_width > 0 && stats.video_height > 0)) {
              on_startup_client_confirmed();
            }
            last_stats_fps_.store(stats.fps, std::memory_order_relaxed);
            if (stats.rtt_ms > 0.0) {
              last_stats_rtt_ms_.store(stats.rtt_ms, std::memory_order_relaxed);
            }
            const auto now = std::chrono::steady_clock::now();
            {
              std::lock_guard lg {loss_state_mutex_};
              loss_state_.on_client_loss_pct(stats.loss_pct, now);
            }
            if (last_stats_log_ == std::chrono::steady_clock::time_point {} || (now - last_stats_log_) >= 5s) {
              last_stats_log_ = now;
              const auto max_span_us = pacer_window_max_span_us_.exchange(0, std::memory_order_relaxed);
              const auto max_wait_us = pacer_window_max_wait_us_.exchange(0, std::memory_order_relaxed);
              const auto max_send_us = pacer_window_max_send_us_.exchange(0, std::memory_order_relaxed);
              const auto max_pkts = pacer_window_max_pkts_.exchange(0, std::memory_order_relaxed);
              BOOST_LOG(info) << "WebRTC stats ["sv << cfg_.session_id << "]: fps="sv << stats.fps
                              << " rx="sv << stats.rx_mbps << "Mbps target="sv << stream::session::current_total_bitrate_kbps(*ss)
                              << "Kbps rtt="sv << stats.rtt_ms << "ms dec="sv << stats.decode_ms
                              << "ms jb="sv << stats.jitter_buffer_ms << "ms jitter="sv << stats.jitter_ms << "ms loss="sv << stats.loss_pct << '%'
                              << " drop="sv << stats.frames_dropped << " frz="sv << stats.freeze_count
                              << " pli="sv << pli_received_count_.load(std::memory_order_relaxed)
                              << " nack="sv << nack_packets_received_.load(std::memory_order_relaxed)
                              << " rtx="sv << rtx_sent_count_.load(std::memory_order_relaxed)
                              << " rtx_built="sv << rtx_built_count_.load(std::memory_order_relaxed)
                              << " rtx_queued="sv << rtx_.nacks_queued.load(std::memory_order_relaxed)
                              << " rtx_dedup="sv << rtx_.nacks_duplicate.load(std::memory_order_relaxed)
                              << " rtx_dropped="sv << rtx_.nacks_dropped.load(std::memory_order_relaxed)
                              << " rtx_miss="sv << rtx_miss_count_.load(std::memory_order_relaxed)
                              << " pq_drop="sv << backlog_drop_count_.load(std::memory_order_relaxed)
                              << " preempt="sv << pacer_preempt_count_.load(std::memory_order_relaxed)
                              << " span_max="sv << (static_cast<double>(max_span_us) / 1000.0) << "ms"sv
                              << "(wait="sv << (static_cast<double>(max_wait_us) / 1000.0)
                              << ",send="sv << (static_cast<double>(max_send_us) / 1000.0)
                              << ",pkts="sv << max_pkts << ")"sv
                              << " ice="sv << (stats.ice_route.empty() ? "unknown"sv : std::string_view(stats.ice_route))
                              << " vid="sv << stats.video_width << 'x' << stats.video_height
                              << " ren="sv << stats.render_width << 'x' << stats.render_height << '@' << stats.dpr << 'x';
            }
            bool idr_backoff_active = false;
            {
              std::lock_guard glock {gate_mutex_};
              idr_backoff_active = oversized_idr_guard_.backoff_active();
            }
            if (enable_abr_.load(std::memory_order_acquire) && !idr_backoff_active) {
              const int cur_bitrate = stream::session::current_total_bitrate_kbps(*ss);
              const auto decision = abr::process_feedback(
                cfg_.client_key,
                abr::network_feedback_t {
                  .packet_loss = stats.loss_pct,
                  .rtt_ms = stats.rtt_ms,
                  .decode_fps = stats.fps,
                  .dropped_frames = stats.frames_dropped,
                  .current_bitrate_kbps = cur_bitrate,
                }
              );
              if (decision.new_bitrate_kbps > 0) {
                BOOST_LOG(info) << "WebRTC ABR ["sv << cfg_.session_id << "] ("sv << decision.reason
                                << ") -> "sv << decision.new_bitrate_kbps << " Kbps"sv;
                stream::session::set_session_bitrate(*ss, decision.new_bitrate_kbps, false);
                send_control_json({
                  {"type", "bitrate"},
                  {"ok", true},
                  {"bitrateKbps", decision.new_bitrate_kbps},
                  {"reason", decision.reason},
                });
              }
            }
          } else if (type == "clipboard_text") {
            if (!cfg_.enable_clipboard || !config::input.clipboard_sync) {
              clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, false);
              return;
            }
            const auto content = json_string_or(msg, "text");
            if (content.size() > clipboard_wire::kMaxBlobBytes) {
              clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, false);
              return;
            }
            const auto frames = clipboard_wire::encode_text_frames(content, clipboard_token_++);
            bool any_forwarded = false;
            for (auto frame : frames) {
              if (clipboard_bridge::bridge_t::instance().on_inbound(cfg_.launch_session_id, std::move(frame))) {
                any_forwarded = true;
              }
            }
            clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, any_forwarded);
          } else if (type == "clipboard_png") {
            if (!cfg_.enable_clipboard || !config::input.clipboard_sync) {
              clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, false);
              return;
            }
            const auto b64 = json_string_or(msg, "base64");
            constexpr std::size_t kMaxBase64Bytes = ((clipboard_wire::kMaxBlobBytes + 2) / 3) * 4 + 64;
            if (b64.empty() || b64.size() > kMaxBase64Bytes) {
              clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, false);
              return;
            }
            auto decoded = base64_decode(b64);
            if (!decoded || decoded->empty() || decoded->size() > clipboard_wire::kMaxBlobBytes) {
              clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, false);
              return;
            }
            const auto frames = clipboard_wire::encode_image_frames(std::move(*decoded), clipboard_token_++);
            bool any_forwarded = false;
            for (auto frame : frames) {
              if (clipboard_bridge::bridge_t::instance().on_inbound(cfg_.launch_session_id, std::move(frame))) {
                any_forwarded = true;
              }
            }
            clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, any_forwarded);
          } else if (type == "clipboard_ref") {
            if (!cfg_.enable_clipboard || !config::input.clipboard_sync) {
              clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, false);
              return;
            }
            const auto id = json_string_or(msg, "id");
            const auto mime = json_string_or(msg, "mime");
            const auto size = msg.contains("size") && msg["size"].is_number_unsigned()
              ? msg["size"].get<std::uint64_t>()
              : std::uint64_t {0};
            const auto token = msg.contains("token") && msg["token"].is_number_unsigned()
              ? static_cast<std::uint32_t>(msg["token"].get<std::uint64_t>())
              : clipboard_token_++;
            if (id.empty() || id.size() > 128 || mime.empty() || mime.size() > 128 ||
                size == 0 || size > clipboard_wire::kMaxBlobBytes) {
              clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, false);
              return;
            }
            nlohmann::json ref {
              { "id", id },
              { "mime", mime },
              { "size", size },
            };
            const auto ref_str = ref.dump();
            auto frame = clipboard_wire::encode_frame(
              clipboard_wire::kind_e::ref,
              token,
              std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>(ref_str.data()), ref_str.size())
            );
            const bool forwarded = !frame.empty() &&
              clipboard_bridge::bridge_t::instance().on_inbound(cfg_.launch_session_id, std::move(frame));
            clipboard_bridge::bridge_t::instance().note_inbound(cfg_.launch_session_id, forwarded);
          }
        } catch (const std::exception &e) {
          BOOST_LOG(debug) << "WebRTC ["sv << cfg_.session_id << "]: control JSON error: "sv << e.what();
        }
      }

      void clipboard_worker_loop() {
        for (;;) {
          clipboard_bridge::payload_t wire_bytes;
          {
            std::unique_lock ul {clipboard_mutex_};
            clipboard_cv_.wait(ul, [this]() {
              return clipboard_stopping_ || !clipboard_queue_.empty();
            });
            if (clipboard_stopping_) {
              break;
            }
            wire_bytes = std::move(clipboard_queue_.front());
            clipboard_queue_.pop_front();
          }

          if (closed_.load(std::memory_order_acquire) || !cfg_.enable_clipboard) {
            continue;
          }
          auto dc = get_control_dc();
          if (!dc || !dc->isOpen()) {
            continue;
          }

          const auto decoded = clipboard_wire::decode_frame(
            std::span<const std::uint8_t>(wire_bytes.data(), wire_bytes.size())
          );
          if (!decoded) {
            continue;
          }

          nlohmann::json msg;
          if (decoded->kind == clipboard_wire::kind_e::text) {
            if (decoded->payload.size() > kMaxDataChannelClipboardBytes - 128) {
              continue;
            }
            msg["type"] = "clipboard_text";
            msg["text"] = std::string(reinterpret_cast<const char *>(decoded->payload.data()), decoded->payload.size());
            if (decoded->token != 0) {
              msg["token"] = decoded->token;
            }
          } else if (decoded->kind == clipboard_wire::kind_e::png) {
            if (decoded->payload.size() > kMaxInlineClipboardPngBytes) {
              continue;
            }
            msg["type"] = "clipboard_png";
            msg["base64"] = base64_encode(decoded->payload.data(), decoded->payload.size());
            if (decoded->token != 0) {
              msg["token"] = decoded->token;
            }
          } else if (decoded->kind == clipboard_wire::kind_e::file_offer) {
            try {
              auto offer = nlohmann::json::parse(
                reinterpret_cast<const char *>(decoded->payload.data()),
                reinterpret_cast<const char *>(decoded->payload.data()) + decoded->payload.size()
              );
              if (!offer.is_object()) {
                continue;
              }
              msg["type"] = "clipboard_file_offer";
              msg["offer"] = std::move(offer);
            } catch (...) {
              continue;
            }
          } else if (decoded->kind == clipboard_wire::kind_e::ref) {
            try {
              const auto ref = nlohmann::json::parse(
                reinterpret_cast<const char *>(decoded->payload.data()),
                reinterpret_cast<const char *>(decoded->payload.data()) + decoded->payload.size()
              );
              if (!ref.is_object()) {
                continue;
              }
              const auto id = ref.value("id", std::string {});
              const auto mime = ref.value("mime", std::string {});
              const auto size = ref.value("size", std::uint64_t {0});
              if (id.empty() || id.size() > 128 || mime.empty() || size == 0 || size > clipboard_wire::kMaxBlobBytes) {
                continue;
              }
              msg["type"] = "clipboard_ref";
              msg["id"] = id;
              msg["mime"] = mime;
              msg["size"] = size;
              if (decoded->token != 0) {
                msg["token"] = decoded->token;
              }
            } catch (...) {
              continue;
            }
          } else {
            continue;
          }

          try {
            const auto serialized = msg.dump();
            if (serialized.size() > kMaxDataChannelClipboardBytes) {
              BOOST_LOG(debug) << "WebRTC ["sv << cfg_.session_id
                               << "]: skipping oversized serialized clipboard JSON ("sv << serialized.size()
                               << " bytes)"sv;
              continue;
            }
            if (!closed_.load(std::memory_order_acquire) && dc->isOpen()) {
              dc->send(serialized);
            }
          } catch (const std::exception &e) {
            BOOST_LOG(debug) << "WebRTC ["sv << cfg_.session_id << "]: clipboard send error: "sv << e.what();
          }
        }
      }

      void handle_incoming_mic_rtp(const rtc::binary &packet) {
        if (closed_.load(std::memory_order_acquire) || rtc::IsRtcp(packet)) {
          return;
        }
        const auto parsed = parse_rtp_packet(packet.data(), packet.size());
        if (!parsed || cfg_.audio_pt == 0u || parsed->payload_type != cfg_.audio_pt || parsed->payload_size == 0) {
          return;
        }

        std::uint32_t timestamp_ms = 0u;
        {
          std::lock_guard lg {mic_ts_mutex_};
          timestamp_ms = mic_rtp_ts_unwrapper_.to_timestamp_ms(parsed->timestamp);
        }

        std::vector<std::uint8_t> opus(parsed->payload_size);
        std::memcpy(opus.data(), packet.data() + parsed->payload_offset, opus.size());
        stream::session::enqueue_webrtc_mic_packet(
          cfg_.launch_session_id,
          std::move(opus),
          parsed->seq,
          timestamp_ms
        );
      }

      void handle_nack(const std::vector<std::uint16_t> &seqs) {
        if (closed_.load(std::memory_order_acquire)) {
          return;
        }
        nack_packets_received_.fetch_add(1, std::memory_order_relaxed);
        nack_seqs_received_.fetch_add(seqs.size(), std::memory_order_relaxed);

        const auto now = std::chrono::steady_clock::now();
        {
          std::lock_guard lg {loss_state_mutex_};
          loss_state_.on_nack(seqs.size(), now);
        }
        const auto rate = webrtc_rtx_pacing_rate_bps(target_video_bitrate_kbps_.load(std::memory_order_relaxed));
        std::size_t misses = 0;
        bool wake = false;
        {
          std::lock_guard lock {pacer_mutex_};
          if (!pacer_running_.load(std::memory_order_acquire)) {
            return;
          }
          const bool idle = rtx_.nack_queue_empty();
          for (const auto seq : seqs) {
            if (rtx_.enqueue_nack(seq, rate, now, kWebRtcRtxMaxQueuedPackets, kWebRtcRtxQueueBudget) ==
                rtx_cache_t::enqueue_result_e::miss) {
              ++misses;
            }
          }
          wake = idle && !rtx_.nack_queue_empty();
        }
        if (wake) {
          pacer_waiter_.notify_one();
        }
        if (misses) {
          rtx_miss_count_.fetch_add(misses, std::memory_order_relaxed);
          request_idr_throttled();
        }
        evaluate_fast_abr(now, nullptr);
      }

      void handle_rr(const rtcp_rr_report_t &rr) {
        if (closed_.load(std::memory_order_acquire)) {
          return;
        }
        const auto now = std::chrono::steady_clock::now();
        {
          std::lock_guard lg {loss_state_mutex_};
          loss_state_.on_rr(rr.fraction_lost, now);
        }
        evaluate_fast_abr(now, &rr);
      }

      void evaluate_fast_abr(
        std::chrono::steady_clock::time_point now,
        const rtcp_rr_report_t *rr_opt
      ) {
        fast_abr_sample_t res {};
        {
          std::lock_guard lg {fast_abr_mutex_};
          const std::optional<rtcp_rr_report_t> rr = rr_opt ? std::optional<rtcp_rr_report_t> {*rr_opt} : std::nullopt;
          const std::uint64_t ntp_now = rr.has_value() ? current_ntp_timestamp() : 0ULL;
          res = fast_abr_tracker_.evaluate(
            now,
            video_packets_sent_.load(std::memory_order_relaxed),
            rtx_sent_count_.load(std::memory_order_relaxed),
            rtx_miss_count_.load(std::memory_order_relaxed),
            rr,
            ntp_now
          );
        }

        if (!res.ready || res.effective_loss_pct <= 2.0) {
          return;
        }
        if (!enable_abr_.load(std::memory_order_acquire)) {
          return;
        }
        bool idr_backoff_active = false;
        {
          std::lock_guard glock {gate_mutex_};
          idr_backoff_active = oversized_idr_guard_.backoff_active();
        }
        if (idr_backoff_active) {
          return;
        }
        auto ss = lock_stream_session();
        if (!ss) {
          return;
        }
        const int cur_bitrate = stream::session::current_total_bitrate_kbps(*ss);
        const double rtt_ms = (res.rtt_ms > 0.0) ? res.rtt_ms : last_stats_rtt_ms_.load(std::memory_order_relaxed);
        const auto decision = abr::process_feedback(
          cfg_.client_key,
          abr::network_feedback_t {
            .packet_loss = res.effective_loss_pct,
            .rtt_ms = rtt_ms,
            .decode_fps = last_stats_fps_.load(std::memory_order_relaxed),
            .dropped_frames = 0,
            .current_bitrate_kbps = cur_bitrate,
          }
        );
        if (decision.new_bitrate_kbps > 0) {
          BOOST_LOG(info) << "WebRTC ABR [fast RTCP/RTX] ["sv << cfg_.session_id << "] ("sv << decision.reason
                          << ", loss="sv << res.effective_loss_pct
                          << "%, rr="sv << res.rr_loss_pct
                          << "%, rtx="sv << res.rtx_loss_pct
                          << "%, rtt="sv << rtt_ms
                          << "ms) -> "sv << decision.new_bitrate_kbps << " Kbps"sv;
          stream::session::set_session_bitrate(*ss, decision.new_bitrate_kbps, false);
          send_control_json({
            {"type", "bitrate"},
            {"ok", true},
            {"bitrateKbps", decision.new_bitrate_kbps},
            {"reason", decision.reason},
          });
        }
      }

      void maybe_send_video_sr(std::uint32_t last_rtp_ts) {
        const auto now = std::chrono::steady_clock::now();
        if (last_sr_time_ != std::chrono::steady_clock::time_point {} && (now - last_sr_time_) < 500ms) {
          return;
        }
        if (!video_track_ || !video_track_->isOpen()) {
          return;
        }
        last_sr_time_ = now;

        // Per RFC 3550 §6.4.1, RTCP SR's RTP timestamp must correspond to the exact same instant
        // as its NTP timestamp. Compute it from the shared video_epoch_ instead of reusing the
        // older capture-time last_rtp_ts (which lagged by variable encode + pacer delay).
        const auto ntp_now = current_ntp_timestamp();
        std::uint32_t sr_rtp_ts = last_rtp_ts;
        if (video_rtp_config_ && video_epoch_ready_.load(std::memory_order_acquire)) {
          const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
          const auto epoch_ns = video_epoch_steady_ns_.load(std::memory_order_relaxed);
          const auto elapsed_us = std::max<std::int64_t>(0, (now_ns - epoch_ns) / 1000);
          sr_rtp_ts = video_rtp_config_->startTimestamp +
                      static_cast<std::uint32_t>((static_cast<std::uint64_t>(elapsed_us) * 90ULL) / 1000ULL);
        }

        auto sr = build_rtcp_sender_report(
          cfg_.video_ssrc,
          ntp_now,
          sr_rtp_ts,
          sr_packet_count_,
          sr_octet_count_
        );

        try {
          video_track_->send(std::move(sr));
        } catch (...) {
        }
      }

      void maybe_send_audio_rtcp_sr(std::uint32_t last_rtp_ts, bool force = false) {
        const auto now = std::chrono::steady_clock::now();
        if (!force && last_audio_sr_time_ != std::chrono::steady_clock::time_point {} && (now - last_audio_sr_time_) < 500ms) {
          return;
        }
        if (!audio_track_ || !audio_track_->isOpen()) {
          return;
        }
        last_audio_sr_time_ = now;

        auto sr = build_rtcp_sender_report(
          cfg_.audio_ssrc,
          current_ntp_timestamp(),
          last_rtp_ts,
          audio_sr_packet_count_,
          audio_sr_octet_count_
        );

        try {
          audio_track_->send(std::move(sr));
        } catch (...) {
        }
      }

      void send_control_json(const nlohmann::json &obj) {
        auto dc = get_control_dc();
        if (!dc || !dc->isOpen()) {
          return;
        }
        try {
          dc->send(obj.dump());
        } catch (...) {
        }
      }

      [[nodiscard]] bool is_loss_free_path(std::chrono::steady_clock::time_point now) const noexcept {
        std::lock_guard lg {loss_state_mutex_};
        return loss_state_.is_loss_free(now);
      }

      static void update_atomic_max(std::atomic<std::uint64_t> &target, std::uint64_t value) noexcept {
        auto prev = target.load(std::memory_order_relaxed);
        while (value > prev && !target.compare_exchange_weak(prev, value, std::memory_order_relaxed)) {
        }
      }

      void pacer_loop() {
        set_current_thread_name("webrtc::pacer");
        platf::adjust_thread_priority(platf::thread_priority_e::critical);

        constexpr std::size_t kRtxStoreBatchSize = 32;
        std::chrono::steady_clock::time_point last_slow_frame_log {};
        std::chrono::steady_clock::time_point wire_next_send {};

        // Never wait with a packet removed from the queue. Recovery can invalidate
        // the entire generation until the instant a retransmit is submitted.
        // When `allow_preempt` is true, wake immediately if a newer video frame arrives
        // so preemption can flush the tail without sleeping through the full timer.
        auto wait_for_wire = [this, &wire_next_send](bool allow_preempt) {
          if (allow_preempt && pacer_queued_frames_.load(std::memory_order_acquire) > 0) {
            return pacer_running_.load(std::memory_order_acquire);
          }
          if (wire_next_send > std::chrono::steady_clock::now() + kWebRtcPacerMinSleepDuration) {
            std::unique_lock lock {pacer_mutex_};
            pacer_waiter_.wait_until(lock, wire_next_send, [this, allow_preempt]() {
              return !pacer_running_.load(std::memory_order_acquire) ||
                     (allow_preempt && pacer_queued_frames_.load(std::memory_order_acquire) > 0);
            });
          }
          return pacer_running_.load(std::memory_order_acquire);
        };

        auto send_rtx_chunk = [this, &wire_next_send, &wait_for_wire]() {
          if (!wait_for_wire(false)) {
            return;
          }
          const auto rate = webrtc_rtx_pacing_rate_bps(target_video_bitrate_kbps_.load(std::memory_order_relaxed));
          const auto budget = rtx_cache_t::nack_chunk_budget(rate, kWebRtcPacerTargetChunkBytes);
          const auto start = std::chrono::steady_clock::now();
          std::size_t bytes = 0;
          while (bytes < budget && pacer_running_.load(std::memory_order_acquire)) {
            std::unique_lock lock {pacer_mutex_};
            auto packet = rtx_.take_nack(
              std::chrono::steady_clock::now(),
              cfg_.rtx_negotiated,
              cfg_.video_rtx_pt,
              cfg_.video_rtx_ssrc,
              rtx_seq_,
              kWebRtcRtxQueueBudget
            );
            if (!packet) {
              break;
            }
            lock.unlock();
            rtx_built_count_.fetch_add(1, std::memory_order_relaxed);
            bytes += packet->data.size();
            bool sent = false;
            try {
              sent = video_track_ && video_track_->isOpen() && video_track_->send(std::move(packet->data));
            } catch (const std::exception &e) {
              BOOST_LOG(debug) << "WebRTC ["sv << cfg_.session_id << "]: RTX send error: "sv << e.what();
            }
            const auto finished = std::chrono::steady_clock::now();
            if (sent) {
              rtx_sent_count_.fetch_add(1, std::memory_order_relaxed);
            }
            lock.lock();
            rtx_.finish_nack(*packet, sent, finished);
          }
          wire_next_send = std::max(start, wire_next_send) + webrtc_wire_budget_duration(bytes, rate);
        };

        while (pacer_running_.load(std::memory_order_acquire)) {
          queued_video_frame_t frame {};
          bool next_frame_waiting = false;
          bool has_rtx = false;
          {
            std::unique_lock lk {pacer_mutex_};
            pacer_waiter_.wait(lk, [this]() {
              return !pacer_running_.load(std::memory_order_acquire) ||
                     !rtx_.nack_queue_empty() ||
                     !pacer_queue_.empty();
            });
            if (!pacer_running_.load(std::memory_order_acquire)) {
              break;
            }
            if (pacer_queue_.empty()) {
              has_rtx = true;
            } else {
              frame = std::move(pacer_queue_.front());
              pacer_queue_.pop_front();
              pacer_queued_approx_packets_ = (pacer_queued_approx_packets_ > frame.approx_packets) ?
                                               (pacer_queued_approx_packets_ - frame.approx_packets) :
                                               0;
              next_frame_waiting = !pacer_queue_.empty();
              pacer_queued_frames_.store(pacer_queue_.size(), std::memory_order_release);
            }
          }

          if (has_rtx) {
            send_rtx_chunk();
            continue;
          }

          if (!frame.frame_msg || frame.frame_msg->empty() || !packetizer_) {
            continue;
          }

          // Packetize exclusively on the pacer thread immediately prior to transmission so
          // dropped/flushed unpacketized frames can never create RTP sequence number holes.
          if (video_rtp_config_ && cfg_.playout_delay_ext_id > 0) {
            video_rtp_config_->playoutDelayMin = playout_delay_min_10ms_.load(std::memory_order_acquire);
            video_rtp_config_->playoutDelayMax = playout_delay_max_10ms_.load(std::memory_order_acquire);
          }
          const std::uint16_t seq_before = video_rtp_config_ ? video_rtp_config_->sequenceNumber : 0u;
          auto raw_packets = packetize_video_frame(
            *packetizer_,
            cfg_.video_pt,
            frame.rtp_timestamp,
            std::move(frame.frame_msg)
          );

          std::vector<rtc::message_ptr> packets;
          packets.reserve(raw_packets.size());
          for (auto &pkt : raw_packets) {
            if (!pkt || pkt->size() < 12) {
              continue;
            }
            packets.push_back(std::move(pkt));
          }
          if (packets.empty()) {
            continue;
          }

          // Enforce browser libwebrtc's receiver packet-buffer ceiling on the real packetized
          // packet count (rolling back sequenceNumber on drop so RTP seq stays contiguous).
          const auto check_now = std::chrono::steady_clock::now();
          oversized_idr_action_t idr_guard_action {};
          bool oversized_pframe = false;
          int cur_total_kbps = configured_total_bitrate_kbps_.load(std::memory_order_relaxed);
          if (frame.is_idr || packets.size() > kWebRtcMaxReceiverFramePackets) {
            if (auto ss = lock_stream_session()) {
              cur_total_kbps = stream::session::current_total_bitrate_kbps(*ss);
            }
          }
          {
            std::lock_guard glock {gate_mutex_};
            if (frame.is_idr || packets.size() > kWebRtcMaxReceiverFramePackets || oversized_idr_guard_.backoff_active()) {
              idr_guard_action = oversized_idr_guard_.on_frame(
                frame.is_idr,
                packets.size(),
                cur_total_kbps,
                check_now
              );
            }
            if (!frame.is_idr && packets.size() > kWebRtcMaxReceiverFramePackets) {
              oversized_pframe = true;
              idr_gate_.require_idr(false, check_now);
            } else if (idr_guard_action.drop_oversized_idr) {
              idr_gate_.require_idr(false, check_now);
            }
          }
          if (idr_guard_action.apply_bitrate_kbps > 0) {
            if (auto ss = lock_stream_session()) {
              stream::session::set_session_bitrate(*ss, idr_guard_action.apply_bitrate_kbps, false);
              if (idr_guard_action.restoring_bitrate) {
                BOOST_LOG(info) << "WebRTC ["sv << cfg_.session_id
                                << "]: oversized-IDR recovery complete -> restored bitrate to "sv
                                << idr_guard_action.apply_bitrate_kbps << " Kbps"sv;
              } else {
                BOOST_LOG(warning) << "WebRTC ["sv << cfg_.session_id
                                   << "]: oversized IDR ("sv << packets.size()
                                   << " pkts > "sv << kWebRtcMaxReceiverFramePackets
                                   << ") -> temporary bitrate backoff to "sv
                                   << idr_guard_action.apply_bitrate_kbps << " Kbps"sv;
              }
            }
          }
          if (idr_guard_action.drop_oversized_idr || oversized_pframe) {
            if (video_rtp_config_) {
              video_rtp_config_->sequenceNumber = seq_before;
            }
            {
              std::lock_guard qlock {pacer_mutex_};
              pacer_queue_.clear();
              pacer_queued_approx_packets_ = 0;
              pacer_queued_frames_.store(0, std::memory_order_release);
              rtx_.reset_queue(false);
            }
            backlog_drop_count_.fetch_add(1, std::memory_order_relaxed);
            BOOST_LOG(warning) << "WebRTC ["sv << cfg_.session_id
                               << "]: dropped oversized "sv << (frame.is_idr ? "IDR"sv : "P-frame"sv)
                               << " ("sv << packets.size() << " pkts > "sv << kWebRtcMaxReceiverFramePackets
                               << ", rolled back seq to "sv << seq_before << ") -> requesting IDR"sv;
            const bool sent = request_idr_throttled();
            {
              std::lock_guard glock {gate_mutex_};
              idr_gate_.on_idr_dispatch_result(sent, std::chrono::steady_clock::now());
            }
            continue;
          }
          if (frame.is_idr) {
            std::lock_guard qlock {pacer_mutex_};
            rtx_.reset_queue(true);
          }

          if (frame.is_idr && cfg_.color_space_ext_id > 0 &&
              (std::to_integer<std::uint8_t>((*packets.back())[1]) & 0x80u) != 0) {
            stamp_color_space_extension(*packets.back(), cfg_.color_space_ext_id, cfg_.rtp_color_space);
          }
          std::size_t total_wire_bytes = 0;
          for (const auto &pkt : packets) {
            total_wire_bytes += pkt->size();
          }

          const auto frame_send_start = std::chrono::steady_clock::now();
          const bool waiting_now = next_frame_waiting || (pacer_queued_frames_.load(std::memory_order_acquire) > 0);
          const int target_bitrate_kbps = target_video_bitrate_kbps_.load(std::memory_order_relaxed);
          const bool loss_free_path = is_loss_free_path(frame_send_start);
          const auto plan = token_pacer_.prepare_frame(
            packets.size(),
            total_wire_bytes,
            target_bitrate_kbps,
            cfg_.target_fps,
            waiting_now,
            loss_free_path,
            frame_send_start
          );

          std::size_t bytes_sent = 0;
          std::uint32_t last_rtp_ts = frame.rtp_timestamp;
          bool next_frame_preempted = false;
          bool sent_any = false;
          std::uint64_t frame_wait_us = 0;
          std::uint64_t frame_send_us = 0;

          std::size_t chunk_start = 0;
          while (chunk_start < packets.size() && pacer_running_.load(std::memory_order_acquire)) {
            // Charge each chunk exactly once. When both queues have work, at
            // most one bounded RTX turn can precede a video turn. A new NACK
            // cannot restart the wait and steal the video turn.
            const auto wait_start = std::chrono::steady_clock::now();
            if (!rtx_.nack_queue_empty() && !(frame.is_idr && chunk_start == 0)) {
              send_rtx_chunk();
            }
            const auto remaining_bytes = total_wire_bytes - bytes_sent;
            const bool can_preempt = plan.paced && remaining_bytes <= plan.preempt_flush_bytes;
            if (can_preempt && pacer_queued_frames_.load(std::memory_order_acquire) > 0) {
              next_frame_preempted = true;
              pacer_preempt_count_.fetch_add(1, std::memory_order_relaxed);
            } else if (plan.paced) {
              if (!wait_for_wire(can_preempt)) {
                break;
              }
              if (can_preempt && pacer_queued_frames_.load(std::memory_order_acquire) > 0) {
                next_frame_preempted = true;
                pacer_preempt_count_.fetch_add(1, std::memory_order_relaxed);
              }
            } else if (chunk_start == 0 && total_wire_bytes > kWebRtcPacerUnpacedThresholdBytes) {
              // Respect brief token-bucket debt left by a preceding oversized burst or RTX turn
              // so consecutive large frames never stack into a 1GbE/Wi-Fi queue drop (0ms at steady cadence).
              if (!wait_for_wire(false)) {
                break;
              }
            }
            frame_wait_us += static_cast<std::uint64_t>(std::max<std::int64_t>(
              0,
              std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - wait_start).count()
            ));
            const auto chunk_end = plan.paced && !next_frame_preempted ?
                                     std::min(packets.size(), chunk_start + plan.chunk_packets) :
                                     packets.size();
            const auto send_chunk_start = std::chrono::steady_clock::now();
            std::size_t chunk_wire_bytes = 0;
            for (std::size_t sub_start = chunk_start; sub_start < chunk_end; sub_start += kRtxStoreBatchSize) {
              if (!pacer_running_.load(std::memory_order_acquire)) {
                break;
              }
              const std::size_t sub_end = std::min(chunk_end, sub_start + kRtxStoreBatchSize);

              {
                std::lock_guard lg {pacer_mutex_};
                for (std::size_t i = sub_start; i < sub_end; ++i) {
                  const std::uint16_t orig_seq = read_be16(packets[i]->data() + 2);
                  rtx_.store(orig_seq, *packets[i]);
                }
              }

              for (std::size_t i = sub_start; i < sub_end; ++i) {
                auto &pkt = packets[i];
                const std::size_t wire_bytes = pkt->size();
                bytes_sent += wire_bytes;
                chunk_wire_bytes += wire_bytes;
                last_rtp_ts = read_be32(pkt->data() + 4);
                try {
                  if (video_track_ && video_track_->isOpen()) {
                    video_track_->send(static_cast<rtc::binary &&>(*pkt));
                    ++sr_packet_count_;
                    video_packets_sent_.fetch_add(1, std::memory_order_relaxed);
                    sr_octet_count_ += static_cast<std::uint32_t>(wire_bytes > 12 ? wire_bytes - 12 : 0);
                    sent_any = true;
                  }
                } catch (const std::exception &e) {
                  BOOST_LOG(debug) << "WebRTC ["sv << cfg_.session_id << "]: video send error: "sv << e.what();
                }
              }
            }
            const auto send_chunk_end = std::chrono::steady_clock::now();
            frame_send_us += static_cast<std::uint64_t>(std::max<std::int64_t>(
              0,
              std::chrono::duration_cast<std::chrono::microseconds>(send_chunk_end - send_chunk_start).count()
            ));
            const auto max_wait = (chunk_end < packets.size() && !next_frame_preempted) ?
                                    std::chrono::duration_cast<std::chrono::nanoseconds>(kWebRtcPacerMaxFrameSpread) :
                                    plan.max_carryover;
            const auto next_deadline = token_pacer_.consume(
              chunk_wire_bytes,
              plan.rate_bps,
              plan.burst_capacity_bytes,
              send_chunk_end,
              max_wait
            );
            if (next_deadline != std::chrono::steady_clock::time_point {}) {
              wire_next_send = std::max(wire_next_send, next_deadline);
            }

            chunk_start = chunk_end;
          }

          if (sent_any) {
            const auto frame_send_end = std::chrono::steady_clock::now();
            const auto end_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(frame_send_end.time_since_epoch()).count();
            std::int64_t expected_zero = 0;
            first_video_frame_sent_ns_.compare_exchange_strong(expected_zero, end_ns, std::memory_order_relaxed);
            const auto span_us = static_cast<std::uint64_t>(std::max<std::int64_t>(
              0,
              std::chrono::duration_cast<std::chrono::microseconds>(frame_send_end - frame_send_start).count()
            ));
            update_atomic_max(pacer_window_max_span_us_, span_us);
            update_atomic_max(pacer_session_max_span_us_, span_us);
            update_atomic_max(pacer_window_max_wait_us_, frame_wait_us);
            update_atomic_max(pacer_session_max_wait_us_, frame_wait_us);
            update_atomic_max(pacer_window_max_send_us_, frame_send_us);
            update_atomic_max(pacer_session_max_send_us_, frame_send_us);
            update_atomic_max(pacer_window_max_pkts_, static_cast<std::uint64_t>(packets.size()));
            update_atomic_max(pacer_session_max_pkts_, static_cast<std::uint64_t>(packets.size()));
            if (span_us >= static_cast<std::uint64_t>(kWebRtcPacerSlowFrameLogThreshold.count()) &&
                (last_slow_frame_log == std::chrono::steady_clock::time_point {} ||
                 (frame_send_end - last_slow_frame_log) >= kWebRtcPacerSlowFrameLogInterval)) {
              last_slow_frame_log = frame_send_end;
              BOOST_LOG(info) << "WebRTC pacer slow frame ["sv << cfg_.session_id << "]: span="sv
                              << (static_cast<double>(span_us) / 1000.0) << "ms (wait="sv
                              << (static_cast<double>(frame_wait_us) / 1000.0) << "ms, send="sv
                              << (static_cast<double>(frame_send_us) / 1000.0) << "ms, pkts="sv
                              << packets.size() << ", bytes="sv << total_wire_bytes
                              << ", idr="sv << (frame.is_idr ? 1 : 0)
                              << ", paced="sv << (plan.paced ? 1 : 0)
                              << ", preempt="sv << (next_frame_preempted ? 1 : 0) << ")"sv;
            }
            video_frames_sent_.fetch_add(1, std::memory_order_relaxed);
            if (frame.is_idr) {
              video_idrs_sent_.fetch_add(1, std::memory_order_relaxed);
              on_startup_first_idr_sent();
            }
            maybe_send_video_sr(last_rtp_ts);
          }
        }
      }

      init_t cfg_;
      std::atomic<bool> closed_ {false};
      std::atomic<bool> stopping_by_manager_ {false};
      std::atomic<bool> video_open_ {false};
      std::atomic<bool> audio_open_ {false};
      std::atomic<bool> peer_failed_ {false};
      std::atomic<bool> ever_connected_ {false};
      std::atomic<int> target_video_bitrate_kbps_;
      std::atomic<int> configured_total_bitrate_kbps_;

      std::mutex connect_timeout_mutex_;
      std::optional<task_pool_util::TaskPool::task_id_t> connect_timeout_task_id_;

      std::mutex session_ref_mutex_;
      std::weak_ptr<stream::session_t> stream_session_;

      std::shared_ptr<rtc::PeerConnection> pc_;
      std::shared_ptr<rtc::Track> video_track_;
      std::shared_ptr<rtc::Track> audio_track_;

      std::mutex dc_mutex_;
      std::shared_ptr<rtc::DataChannel> control_dc_;
      std::shared_ptr<rtc::DataChannel> motion_dc_;

      std::shared_ptr<rtc::RtpPacketizationConfig> video_rtp_config_;
      std::shared_ptr<rtc::RtpPacketizer> packetizer_;
      video_rtp_timestamp_clock_t video_rtp_clock_;
      std::atomic<bool> video_epoch_ready_ {false};
      std::atomic<std::int64_t> video_epoch_steady_ns_ {0};

      void resize_loop() {
        set_current_thread_name("webrtc::resize");
        while (true) {
          int w = 0;
          int h = 0;
          double target_scale = 1.0;
          {
            std::unique_lock lk {resize_mutex_};
            resize_cv_.wait(lk, [this]() {
              return resize_stopping_ || closed_.load(std::memory_order_acquire) || has_pending_resize_;
            });
            if (resize_stopping_ || closed_.load(std::memory_order_acquire)) {
              return;
            }
            w = pending_resize_w_;
            h = pending_resize_h_;
            target_scale = pending_resize_scale_.value_or(cfg_.scale);
            pending_resize_w_ = 0;
            pending_resize_h_ = 0;
            pending_resize_scale_.reset();
            has_pending_resize_ = false;
          }
          auto ss = lock_stream_session();
          if (closed_.load(std::memory_order_acquire)) {
            return;
          }
          if (!ss) {
            continue;
          }
          const bool ok = stream::session::resize_session(*ss, w, h, target_scale);
          if (ok) {
            std::lock_guard lg {resize_mutex_};
            cfg_.scale = target_scale;
          }
          if (closed_.load(std::memory_order_acquire)) {
            return;
          }
          auto dc = get_control_dc();
          if (dc && dc->isOpen()) {
            nlohmann::json reply {
              {"type", "resized"},
              {"ok", ok},
              {"width", w},
              {"height", h},
              {"scale", target_scale},
            };
            try {
              dc->send(reply.dump());
            } catch (...) {
            }
          }
        }
      }

      void schedule_resize(int width, int height, std::optional<double> scale = std::nullopt) {
        {
          std::lock_guard lg {resize_mutex_};
          if (resize_stopping_ || closed_.load(std::memory_order_acquire)) {
            return;
          }
          if (width > 0 && height > 0) {
            pending_resize_w_ = width;
            pending_resize_h_ = height;
          }
          if (scale.has_value()) {
            pending_resize_scale_ = *scale;
          }
          has_pending_resize_ = true;
          if (!resize_thread_.joinable()) {
            resize_thread_ = std::thread([this]() {
              resize_loop();
            });
          }
        }
        resize_cv_.notify_one();
      }

      std::mutex video_send_mutex_;
      std::vector<std::uint8_t> preopen_idr_;
      std::chrono::steady_clock::time_point preopen_idr_time_ {};
      std::chrono::steady_clock::time_point preopen_idr_frame_ts_ {};
      bool preopen_pframe_seen_ {false};

      std::mutex gate_mutex_;
      idr_recovery_gate_t idr_gate_;
      oversized_idr_guard_t oversized_idr_guard_;

      std::mutex startup_idr_mutex_;
      startup_idr_reinforcer_t startup_idr_;
      std::vector<task_pool_util::TaskPool::task_id_t> startup_idr_task_ids_;

      std::mutex resize_mutex_;
      std::condition_variable resize_cv_;
      int pending_resize_w_ {0};
      int pending_resize_h_ {0};
      std::optional<double> pending_resize_scale_;
      bool has_pending_resize_ {false};
      bool resize_stopping_ {false};
      std::thread resize_thread_;

      std::mutex clipboard_mutex_;
      std::condition_variable clipboard_cv_;
      std::deque<clipboard_bridge::payload_t> clipboard_queue_;
      bool clipboard_stopping_ {false};
      std::thread clipboard_thread_;

      std::mutex mic_ts_mutex_;
      rtp_timestamp_unwrapper_t mic_rtp_ts_unwrapper_ {48000u};

      std::mutex fast_abr_mutex_;
      fast_abr_tracker_t fast_abr_tracker_;

      std::uint16_t rtx_seq_ {static_cast<std::uint16_t>(random_u32() & 0xFFFFu)};

      std::mutex idr_mutex_;
      std::chrono::steady_clock::time_point last_idr_request_ {};

      struct queued_video_frame_t {
        rtc::message_ptr frame_msg;
        bool is_idr = false;
        std::uint32_t rtp_timestamp = 0;
        std::chrono::steady_clock::time_point enqueued_at {};
        std::size_t approx_packets = 0;
      };

      std::mutex pacer_mutex_;
      pacer_waiter_t pacer_waiter_;
      std::deque<queued_video_frame_t> pacer_queue_;
      rtx_cache_t rtx_ {kWebRtcRtxCacheCapacity, kWebRtcRtxCooldown};  // Guarded by pacer_mutex_; only the pacer sends packets.
      token_bucket_pacer_t token_pacer_ {};
      std::size_t pacer_queued_approx_packets_ {0};
      std::atomic<std::size_t> pacer_queued_frames_ {0};
      std::atomic<bool> pacer_running_ {false};
      std::thread pacer_thread_;
      std::atomic<std::uint16_t> playout_delay_min_10ms_ {0};
      std::atomic<std::uint16_t> playout_delay_max_10ms_ {0};

      std::atomic<std::uint64_t> video_frames_sent_ {0};
      std::atomic<std::int64_t> first_video_frame_sent_ns_ {0};
      std::atomic<std::uint64_t> video_packets_sent_ {0};
      std::atomic<std::uint64_t> video_idrs_sent_ {0};
      std::atomic<std::uint64_t> pli_received_count_ {0};
      std::atomic<std::uint64_t> nack_packets_received_ {0};
      std::atomic<std::uint64_t> nack_seqs_received_ {0};
      std::atomic<std::uint64_t> rtx_built_count_ {0};
      std::atomic<std::uint64_t> rtx_sent_count_ {0};
      std::atomic<std::uint64_t> rtx_miss_count_ {0};
      std::atomic<double> last_stats_fps_ {0.0};
      std::atomic<double> last_stats_rtt_ms_ {0.0};
      std::atomic<std::uint64_t> backlog_drop_count_ {0};
      std::atomic<std::uint64_t> pacer_preempt_count_ {0};
      std::atomic<std::uint64_t> pacer_window_max_span_us_ {0};
      std::atomic<std::uint64_t> pacer_session_max_span_us_ {0};
      std::atomic<std::uint64_t> pacer_window_max_wait_us_ {0};
      std::atomic<std::uint64_t> pacer_session_max_wait_us_ {0};
      std::atomic<std::uint64_t> pacer_window_max_send_us_ {0};
      std::atomic<std::uint64_t> pacer_session_max_send_us_ {0};
      std::atomic<std::uint64_t> pacer_window_max_pkts_ {0};
      std::atomic<std::uint64_t> pacer_session_max_pkts_ {0};
      mutable std::mutex loss_state_mutex_;
      pacer_path_state_t loss_state_ {};
      std::atomic<std::uint64_t> startup_reinforce_count_ {0};

      std::uint32_t sr_packet_count_ = 0;
      std::uint32_t sr_octet_count_ = 0;
      std::chrono::steady_clock::time_point last_sr_time_ {};
      std::uint32_t audio_sr_packet_count_ = 0;
      std::uint32_t audio_sr_octet_count_ = 0;
      std::chrono::steady_clock::time_point last_audio_sr_time_ {};
      std::chrono::steady_clock::time_point last_stats_log_ {};

      std::atomic<bool> enable_abr_ {false};
      std::atomic<std::uint64_t> disconnect_gen_ {0};

      std::uint16_t audio_seq_ {static_cast<std::uint16_t>(random_u32() & 0xFFFFu)};
      audio_rtp_clock_t audio_rtp_clock_ {random_u32()};
      std::atomic<std::uint32_t> clipboard_token_ {1};
    };
#endif  // SUNSHINE_ENABLE_WEBRTC
  }  // namespace

  host_codec_capabilities_t probe_host_codec_capabilities() noexcept {
    host_codec_capabilities_t caps {};
    caps.hevc_enabled = (video::active_hevc_mode != 1);
    caps.av1_enabled = (video::active_av1_mode >= 2);

    // H.264 (index 0): baseline codec always enabled.
    caps.h264.supports_10bit = false;
    caps.h264.supports_yuv444 = video::last_encoder_probe_supported_yuv444_for_codec[0];
    caps.h264.supports_10bit_yuv444 = false;
    caps.h264.supports_hdr = false;

    // HEVC (index 1): active_hevc_mode == 3 indicates 10-bit/HDR passed encoder probe.
    if (caps.hevc_enabled) {
      caps.hevc.supports_10bit = (video::active_hevc_mode == 3);
      caps.hevc.supports_yuv444 = video::last_encoder_probe_supported_yuv444_for_codec[1];
      caps.hevc.supports_10bit_yuv444 = caps.hevc.supports_10bit && caps.hevc.supports_yuv444;
      caps.hevc.supports_hdr = caps.hevc.supports_10bit;
    }

    // AV1 (index 2): active_av1_mode == 3 indicates 10-bit/HDR passed encoder probe.
    if (caps.av1_enabled) {
      caps.av1.supports_10bit = (video::active_av1_mode == 3);
      caps.av1.supports_yuv444 = video::last_encoder_probe_supported_yuv444_for_codec[2];
      caps.av1.supports_10bit_yuv444 = caps.av1.supports_10bit && caps.av1.supports_yuv444;
      caps.av1.supports_hdr = caps.av1.supports_10bit;
    }

    return caps;
  }

  std::vector<ice_server_entry_t> configured_ice_servers() {
    return resolve_ice_servers(
      config::stream.webrtc_ice_servers,
      config::stream.webrtc_turn_username,
      config::stream.webrtc_turn_password,
      config::stream.webrtc_turn_secret,
      0
    );
  }

  pacer_waiter_t::pacer_waiter_t() noexcept {
#ifdef _WIN32
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE timer = CreateWaitableTimerExW(
      nullptr,
      nullptr,
      CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
      TIMER_ALL_ACCESS
    );
    bool high_res = (timer != nullptr);
    if (!timer) {
      timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    if (wake && timer) {
      wake_handle_ = wake;
      timer_handle_ = timer;
      high_resolution_ = high_res;
    } else {
      if (timer) {
        CloseHandle(timer);
      }
      if (wake) {
        CloseHandle(wake);
      }
    }
#endif
  }

  pacer_waiter_t::~pacer_waiter_t() {
#ifdef _WIN32
    if (timer_handle_) {
      CloseHandle(static_cast<HANDLE>(timer_handle_));
      timer_handle_ = nullptr;
    }
    if (wake_handle_) {
      CloseHandle(static_cast<HANDLE>(wake_handle_));
      wake_handle_ = nullptr;
    }
#endif
  }

  void pacer_waiter_t::notify_one() noexcept {
#ifdef _WIN32
    if (wake_handle_ && timer_handle_) {
      SetEvent(static_cast<HANDLE>(wake_handle_));
      return;
    }
#endif
    cv_.notify_one();
  }

  void pacer_waiter_t::notify_all() noexcept {
#ifdef _WIN32
    if (wake_handle_ && timer_handle_) {
      SetEvent(static_cast<HANDLE>(wake_handle_));
      return;
    }
#endif
    cv_.notify_all();
  }

  void pacer_waiter_t::wait_once(std::unique_lock<std::mutex> &lk) {
#ifdef _WIN32
    if (wake_handle_ && timer_handle_) {
      lk.unlock();
      WaitForSingleObject(static_cast<HANDLE>(wake_handle_), INFINITE);
      lk.lock();
      return;
    }
#endif
    cv_.wait(lk);
  }

  bool pacer_waiter_t::wait_until_once(
    std::unique_lock<std::mutex> &lk,
    std::chrono::steady_clock::time_point due
  ) {
#ifdef _WIN32
    if (wake_handle_ && timer_handle_) {
      const auto now = std::chrono::steady_clock::now();
      if (now >= due) {
        return true;
      }
      const auto delay_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(due - now).count();
      const auto ticks = std::max<long long>(1LL, (delay_ns + 99LL) / 100LL);
      LARGE_INTEGER li {};
      li.QuadPart = -ticks;
      HANDLE timer = static_cast<HANDLE>(timer_handle_);
      if (SetWaitableTimer(timer, &li, 0, nullptr, nullptr, FALSE)) {
        const std::array<HANDLE, 2> handles {
          static_cast<HANDLE>(wake_handle_),
          timer,
        };
        lk.unlock();
        const DWORD wait_rc = WaitForMultipleObjects(
          static_cast<DWORD>(handles.size()),
          handles.data(),
          FALSE,
          INFINITE
        );
        lk.lock();
        if (wait_rc == WAIT_OBJECT_0 + 1) {
          // Waitable timer expired; avoid re-arming a tiny sub-50us tail that could overshoot.
          return (std::chrono::steady_clock::now() + 50us) >= due;
        }
        return false;
      }
    }
#endif
    return cv_.wait_until(lk, due) == std::cv_status::timeout;
  }

  std::uint32_t video_rtp_timestamp_clock_t::next(std::chrono::steady_clock::time_point frame_ts) noexcept {
    if (!epoch_set_) {
      epoch_ = frame_ts;
      epoch_set_ = true;
      last_rtp_ts_ = start_timestamp_;
      return last_rtp_ts_;
    }
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(frame_ts - epoch_).count();
    std::uint32_t candidate = start_timestamp_ +
                              static_cast<std::uint32_t>((static_cast<std::uint64_t>(std::max<std::int64_t>(0, elapsed_us)) * 90ULL) / 1000ULL);
    if (static_cast<std::int32_t>(candidate - last_rtp_ts_) <= 0) {
      candidate = static_cast<std::uint32_t>(last_rtp_ts_ + 1u);
    }
    last_rtp_ts_ = candidate;
    return candidate;
  }

  idr_gate_action_t idr_recovery_gate_t::evaluate(
    bool is_idr,
    bool backlog_exceeded,
    std::chrono::steady_clock::time_point now
  ) noexcept {
    const auto decision = gate_.evaluate(is_idr, backlog_exceeded);
    if (decision.admit) {
      idr_request_pending_ = false;
      last_dispatched_at_ = {};
      return {true, false, false};
    }

    if (decision.request_idr) {
      idr_request_pending_ = true;
      return {false, true, true};
    }

    const bool retry_due =
      idr_request_pending_ ||
      last_dispatched_at_ == std::chrono::steady_clock::time_point {} ||
      (now >= last_dispatched_at_ && (now - last_dispatched_at_) >= retry_interval_);
    if (retry_due) {
      idr_request_pending_ = true;
      return {false, false, true};
    }
    return {false, false, false};
  }

  void idr_recovery_gate_t::on_idr_dispatch_result(
    bool sent,
    std::chrono::steady_clock::time_point now
  ) noexcept {
    if (!gate_.dropping_until_idr()) {
      idr_request_pending_ = false;
      last_dispatched_at_ = {};
      return;
    }
    if (sent) {
      idr_request_pending_ = false;
      last_dispatched_at_ = now;
    } else {
      idr_request_pending_ = true;
    }
  }

  void idr_recovery_gate_t::require_idr(
    bool idr_already_requested,
    std::chrono::steady_clock::time_point now
  ) noexcept {
    gate_.require_idr();
    if (idr_already_requested) {
      idr_request_pending_ = false;
      last_dispatched_at_ = now;
    } else {
      idr_request_pending_ = true;
      last_dispatched_at_ = {};
    }
  }

  void idr_recovery_gate_t::reset() noexcept {
    gate_.reset();
    idr_request_pending_ = false;
    last_dispatched_at_ = {};
  }

#if defined(SUNSHINE_ENABLE_WEBRTC) && SUNSHINE_ENABLE_WEBRTC
  int session_count() {
    std::lock_guard lg {g_sessions_mutex};
    int active = 0;
    for (const auto &[_, managed] : g_sessions) {
      if (managed && managed->host_prepared.load(std::memory_order_acquire)) {
        ++active;
      }
    }
    return active;
  }

  offer_response_t create_session(const offer_request_t &req) {
    offer_response_t resp {};

    constexpr std::size_t kMaxConcurrentSessions = 8;
    {
      std::lock_guard lg {g_sessions_mutex};
      if (g_sessions.size() >= kMaxConcurrentSessions) {
        resp.status_code = 429;
        resp.error = "Too many concurrent WebRTC sessions";
        return resp;
      }
    }

    if (req.sdp.empty()) {
      resp.status_code = 400;
      resp.error = "Missing SDP offer";
      return resp;
    }

    const std::string cleaned_sdp = strip_mdns_candidates(req.sdp);
    std::optional<rtc::Description> remote_desc;
    try {
      remote_desc.emplace(cleaned_sdp, rtc::Description::Type::Offer);
    } catch (const std::exception &e) {
      resp.status_code = 400;
      resp.error = std::string("Invalid SDP offer: ") + e.what();
      return resp;
    }

    offer_video_info_t video_info {};
    offer_audio_info_t audio_info {};
    inspect_offer(*remote_desc, video_info, audio_info);
    if (!video_info.present) {
      resp.status_code = 400;
      resp.error = "SDP offer contains no video media section";
      return resp;
    }

    const auto codec_caps = probe_host_codec_capabilities();
    const bool av1_allowed = codec_caps.av1_enabled && (video_info.av1_pt >= 0);
    const bool hevc_allowed = codec_caps.hevc_enabled && (video_info.h265_pt >= 0);
    const bool h264_allowed = (video_info.h264_pt >= 0);
    const auto req_codec = to_lower_ascii(req.codec);
    video_codec_e selected_codec = video_codec_e::h264;
    if (req_codec == "av1") {
      if (av1_allowed) {
        selected_codec = video_codec_e::av1;
      } else if (hevc_allowed) {
        selected_codec = video_codec_e::hevc;
      } else if (h264_allowed) {
        selected_codec = video_codec_e::h264;
      } else {
        resp.status_code = 400;
        resp.error = "Requested AV1 codec is unavailable and browser offered no compatible fallback";
        return resp;
      }
    } else if (req_codec == "hevc" || req_codec == "h265") {
      if (hevc_allowed) {
        selected_codec = video_codec_e::hevc;
      } else if (h264_allowed) {
        selected_codec = video_codec_e::h264;
      } else if (av1_allowed) {
        selected_codec = video_codec_e::av1;
      } else {
        resp.status_code = 400;
        resp.error = "Requested HEVC codec is unavailable and browser did not offer H.264/AV1";
        return resp;
      }
    } else if (req_codec == "h264") {
      if (h264_allowed) {
        selected_codec = video_codec_e::h264;
      } else if (hevc_allowed) {
        selected_codec = video_codec_e::hevc;
      } else if (av1_allowed) {
        selected_codec = video_codec_e::av1;
      } else {
        resp.status_code = 400;
        resp.error = "Browser SDP offer did not include H.264";
        return resp;
      }
    } else {
      // "auto": prefer HEVC (broadest hardware low-latency decode), then AV1, then H.264
      if (hevc_allowed) {
        selected_codec = video_codec_e::hevc;
      } else if (av1_allowed) {
        selected_codec = video_codec_e::av1;
      } else if (h264_allowed) {
        selected_codec = video_codec_e::h264;
      } else {
        resp.status_code = 400;
        resp.error = "No compatible video codec (H.265/AV1/H.264) in SDP offer";
        return resp;
      }
    }

    int width = std::clamp(req.width, 320, 7680) & ~1;
    int height = std::clamp(req.height, 240, 4320) & ~1;
    const int fps = std::clamp(req.fps, 15, 240);
    const int bitrate_kbps = std::clamp(req.bitrate_kbps, kMinBitrateKbps, 500000);
    const double scale = (req.scale >= 1.0 && req.scale <= 2.0) ? req.scale : 1.0;
    const int packetsize = (req.packetsize >= 512 && req.packetsize <= 1392) ? req.packetsize : kDefaultPacketsize;

    const std::string session_id = uuid_util::uuid_t::generate().string();
    const auto identity = resolve_launch_identity(req.client_id, session_id);
    const std::uint32_t launch_session_id = g_next_launch_session_id.fetch_add(1, std::memory_order_relaxed);
    const int resolved_appid = resolve_appid(req.appid);
    const std::string resolved_app_name = webrtc::get_app_name(resolved_appid);
    const int custom_screen_mode = normalize_custom_screen_mode(req.custom_screen_mode);

    auto launch_session = std::make_shared<rtsp_stream::launch_session_t>();
    launch_session->id = launch_session_id;
    launch_session->unique_id = identity.unique_id;
    launch_session->client_cert_uuid = identity.client_cert_uuid;
    launch_session->client_name = identity.client_name;
    launch_session->env["SUNSHINE_CLIENT_CERT_UUID"] = identity.client_cert_uuid;
    launch_session->env["SUNSHINE_CLIENT_UNIQUE_ID"] = identity.unique_id;
    launch_session->env["SUNSHINE_CLIENT_NAME"] = identity.client_name;
    launch_session->width = width;
    launch_session->height = height;
    launch_session->fps = fps;
    launch_session->gcmap = 0;
    launch_session->appid = resolved_appid;
    const auto audio_cfg = normalize_audio_settings(
      req.audio_bitrate_kbps,
      req.audio_packet_duration_ms,
      req.audio_vbr,
      req.audio_silence_suppression
    );

    launch_session->host_audio = req.host_audio;
    launch_session->surround_info = (0x3 << 16) | 2;
    launch_session->continuous_audio = !audio_cfg.silence_suppression;
    launch_session->enable_hdr = false;
    launch_session->enable_sops = true;
    launch_session->enable_mic = false;  // Set after SDP audio direction negotiation below.
    launch_session->use_vdd = req.use_vdd;
    launch_session->custom_screen_mode = custom_screen_mode;  // -1 = follow host display_device_prep config (0 would force no_operation).
    launch_session->env["SUNSHINE_CLIENT_USE_VDD"] = launch_session->use_vdd ? "true" : "false";
    launch_session->env["SUNSHINE_CLIENT_CUSTOM_SCREEN_MODE"] = std::to_string(launch_session->custom_screen_mode);
    launch_session->touch_keyboard = -1;      // -1 = undeclared, follow host/client profile.
    launch_session->frame_pipeline_policy = platf::resolve_frame_pipeline_policy(0, false, false);
    launch_session->frame_pipeline_policy_resolved = true;
    const auto raw_key = crypto::rand(16);
    const auto raw_iv = crypto::rand(16);
    launch_session->gcm_key.assign(raw_key.begin(), raw_key.end());
    launch_session->iv.assign(raw_iv.begin(), raw_iv.end());
    launch_session->av_ping_payload = "WEBRTC";
    launch_session->control_connect_data = launch_session_id;

    // Configure libdatachannel PeerConnection and start async ICE gathering BEFORE
    // webrtc::prepare_host_session() so server ICE gathering overlaps with encoder probing
    // and display preparation instead of running serially after them.
    // Sync libjuice DSCP/service-type tagging with runtime stream configuration before creating the PeerConnection.
    juice_set_dscp_tagging_enabled(config::stream.dscp_tagging ? 1 : 0);

    rtc::Configuration rtc_cfg;
    const auto resolved_ice = configured_ice_servers();
    bool has_turn_relay = false;
    for (const auto &entry : resolved_ice) {
      if (entry.url.starts_with("stuns:")) {
        // libdatachannel only supports stun:/turn:/turns:; stuns: is still forwarded to browsers.
        continue;
      }
      try {
        rtc::IceServer server(entry.url);
        if (entry.is_turn) {
          if (entry.url.starts_with("turns:")) {
            // Preserve TLS even when browser-style "?transport=tcp" query param is present.
            server.relayType = rtc::IceServer::RelayType::TurnTls;
          }
          if (!entry.username.empty()) {
            server.username = entry.username;
          }
          if (!entry.credential.empty()) {
            server.password = entry.credential;
          }
          has_turn_relay = true;
        }
        rtc_cfg.iceServers.push_back(std::move(server));
      } catch (const std::exception &e) {
        BOOST_LOG(warning) << "WebRTC ["sv << session_id << "]: ignoring invalid ICE server '"sv
                           << entry.url << "': "sv << e.what();
      }
    }
    const bool effective_force_relay = req.force_relay && has_turn_relay;
    if (effective_force_relay) {
      rtc_cfg.iceTransportPolicy = rtc::TransportPolicy::Relay;
    }
    if (!config::stream.webrtc_port_range.empty()) {
      if (const auto range = parse_port_range(config::stream.webrtc_port_range)) {
        rtc_cfg.portRangeBegin = range->begin;
        rtc_cfg.portRangeEnd = range->end;
      } else {
        BOOST_LOG(warning) << "WebRTC ["sv << session_id << "]: ignoring invalid webrtc_port_range '"sv
                           << config::stream.webrtc_port_range << "'"sv;
      }
    }
    rtc_cfg.disableAutoNegotiation = true;
    if (!config::sunshine.bind_address.empty()) {
      rtc_cfg.bindAddress = config::sunshine.bind_address;
    } else if (!req.local_address.empty()) {
      try {
        auto parsed = boost::asio::ip::make_address(req.local_address);
        auto norm = net::normalize_address(parsed);
        // Do not pin libjuice to loopback when external ICE servers are configured (e.g. local HTTPS reverse proxy).
        if (!norm.is_unspecified() && (rtc_cfg.iceServers.empty() || !norm.is_loopback())) {
          rtc_cfg.bindAddress = norm.to_string();
        }
      } catch (...) {
      }
    }

    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::Track> video_track;
    std::shared_ptr<rtc::Track> audio_track;

    // Use separate CNAME/MSID for video and audio so WebRTC RtpStreamsSynchronizer
    // does not force video jitter buffer to match high-latency OS audio sinks (e.g. Linux/UOS PulseAudio).
    const std::string cname_base = "lumen-" + session_id.substr(0, std::min<std::size_t>(8, session_id.size()));
    const std::string video_cname = cname_base + "-v";
    const std::string audio_cname = cname_base + "-a";
    const std::string video_msid = "lumen-video-stream";
    const std::string audio_msid = "lumen-audio-stream";
    const std::uint32_t video_ssrc = random_u32() | 1u;
    const std::uint32_t video_rtx_ssrc = (video_ssrc + 1u) | 1u;
    const std::uint32_t audio_ssrc = (video_rtx_ssrc + 1u) | 1u;

    const host_video_capabilities_t &host_caps =
      (selected_codec == video_codec_e::av1) ? codec_caps.av1 :
      (selected_codec == video_codec_e::hevc ? codec_caps.hevc : codec_caps.h264);
    const auto negotiated_profile = negotiate_video_profile(
      video_info,
      video_profile_request_t {
        .codec = selected_codec,
        .bit_depth = req.bit_depth,
        .chroma = req.chroma_subsampling,
        .color_space = req.color_space,
        .hdr_mode = req.hdr_mode,
        .full_range = req.full_range,
      },
      host_caps
    );
    launch_session->enable_hdr = (negotiated_profile.hdr_mode != "sdr");

    const std::uint8_t video_pt = static_cast<std::uint8_t>(negotiated_profile.payload_type);
    const int rtx_pt_raw = negotiated_profile.rtx_payload_type;
    const bool rtx_negotiated = (rtx_pt_raw >= 0);
    const std::uint8_t video_rtx_pt = rtx_negotiated ? static_cast<std::uint8_t>(rtx_pt_raw) : 0u;

    const bool has_opus = audio_info.present && audio_info.opus_pt >= 0;
    const bool enable_mic_track = has_opus &&
                                  req.enable_mic &&
                                  config::audio.stream_mic &&
                                  (audio_info.direction == media_direction_e::send_recv ||
                                   audio_info.direction == media_direction_e::send_only);
    launch_session->enable_mic = enable_mic_track;

    try {
      pc = std::make_shared<rtc::PeerConnection>(rtc_cfg);

      rtc::Description::Video video_desc(video_info.mid, rtc::Description::Direction::SendOnly);
      if (selected_codec == video_codec_e::av1) {
        if (negotiated_profile.offer_fmtp.empty()) {
          video_desc.addAV1Codec(video_pt);
        } else {
          video_desc.addAV1Codec(video_pt, negotiated_profile.offer_fmtp);
        }
      } else if (selected_codec == video_codec_e::hevc) {
        video_desc.addH265Codec(
          video_pt,
          select_hevc_answer_fmtp(
            width,
            height,
            fps,
            negotiated_profile.offer_fmtp,
            negotiated_profile.hevc_profile_id
          )
        );
      } else {
        const std::string fmtp = negotiated_profile.offer_fmtp.empty() ?
                                   rtc::DEFAULT_H264_VIDEO_PROFILE :
                                   negotiated_profile.offer_fmtp;
        video_desc.addH264Codec(video_pt, fmtp);
      }
      if (video_desc.hasPayloadType(video_pt)) {
        if (auto *rm = video_desc.rtpMap(video_pt)) {
          rm->addFeedback("nack");
          rm->addFeedback("nack pli");
          rm->addFeedback("ccm fir");
          rm->removeFeedback("goog-remb");
        }
      }
      if (rtx_negotiated) {
        video_desc.addRtxCodec(video_rtx_pt, video_pt, 90000);
      }
      video_desc.addSSRC(video_ssrc, video_cname, video_msid, "lumen-video");
      if (rtx_negotiated) {
        video_desc.addSSRC(video_rtx_ssrc, video_cname, video_msid, "lumen-video");
        video_desc.addAttribute("ssrc-group:FID " + std::to_string(video_ssrc) + " " + std::to_string(video_rtx_ssrc));
      }
      if (video_info.playout_delay_ext_id > 0) {
        video_desc.addExtMap(rtc::Description::Entry::ExtMap(video_info.playout_delay_ext_id, std::string(kPlayoutDelayUri)));
      }
      if (video_info.color_space_ext_id > 0) {
        video_desc.addExtMap(rtc::Description::Entry::ExtMap(video_info.color_space_ext_id, std::string(kColorSpaceUri)));
      }
      if (video_info.mid_ext_id > 0) {
        video_desc.addExtMap(rtc::Description::Entry::ExtMap(video_info.mid_ext_id, std::string(kMidUri)));
      }

      video_track = pc->addTrack(video_desc);

      if (has_opus) {
        const auto audio_dir = enable_mic_track ?
                                 rtc::Description::Direction::SendRecv :
                                 rtc::Description::Direction::SendOnly;
        rtc::Description::Audio audio_desc(audio_info.mid, audio_dir);
        audio_desc.addOpusCodec(audio_info.opus_pt, std::string(kOpusFmtp));
        audio_desc.addSSRC(audio_ssrc, audio_cname, audio_msid, "lumen-audio");
        audio_track = pc->addTrack(audio_desc);
      }
    } catch (const std::exception &e) {
      BOOST_LOG(error) << "WebRTC ["sv << session_id << "]: PeerConnection setup failed: "sv << e.what();
      resp.status_code = 500;
      resp.error = std::string("WebRTC PeerConnection setup failed: ") + e.what();
      return resp;
    }

    // Build standard stream::config_t reusing Foundation Sunshine's Moonlight pipeline
    stream::config_t stream_cfg {};
    stream_cfg.audio.channels = 2;
    stream_cfg.audio.mask = 0x3;
    stream_cfg.audio.packetDuration = audio_cfg.packet_duration_ms;
    stream_cfg.audio.bitrate = audio_cfg.bitrate_kbps * 1000;
    stream_cfg.audio.flags[audio::config_t::HIGH_QUALITY] = false;
    stream_cfg.audio.flags[audio::config_t::CONTINUOUS_AUDIO] = !audio_cfg.silence_suppression;
    stream_cfg.audio.flags[audio::config_t::ENABLE_VBR] = audio_cfg.vbr;
    stream_cfg.audio.flags[audio::config_t::HOST_AUDIO] = req.host_audio;

    stream_cfg.monitor.width = width;
    stream_cfg.monitor.height = height;
    stream_cfg.monitor.framerate = fps;
    const auto frame_rate = streaming::effective_frame_rate(fps * 100, fps);
    stream_cfg.monitor.frameRateNum = frame_rate.num;
    stream_cfg.monitor.frameRateDen = frame_rate.den;
    stream_cfg.monitor.bitrate_budget = std::make_shared<streaming::bitrate_budget_t>(
      bitrate_kbps,
      config::host_max_bitrate_kbps(),
      0,
      500,
      0,
      false
    );
    stream_cfg.monitor.bitrate = stream_cfg.monitor.bitrate_budget->applied().encoder_kbps;
    stream_cfg.monitor.slicesPerFrame = 1;
    stream_cfg.monitor.numRefFrames = 1;
    stream_cfg.monitor.encoderCscMode = negotiated_profile.encoder_csc_mode;
    stream_cfg.monitor.videoFormat =
      (selected_codec == video_codec_e::av1) ? 2 :
      (selected_codec == video_codec_e::hevc ? 1 : 0);
    stream_cfg.monitor.dynamicRange = negotiated_profile.dynamic_range;
    stream_cfg.monitor.chromaSamplingType = negotiated_profile.chroma_sampling_type;
    stream_cfg.monitor.enableIntraRefresh = 0;
    stream_cfg.monitor.display_name = config::video.output_name;
    stream_cfg.monitor.frame_pipeline_policy = launch_session->frame_pipeline_policy;
    stream_cfg.monitor.frame_pipeline_policy_resolved = true;

    stream_cfg.packetsize = packetsize;
    stream_cfg.minRequiredFecPackets = 0;
    stream_cfg.mlFeatureFlags = 0;
    stream_cfg.controlProtocolType = 0;
    stream_cfg.audioQosType = 0;
    stream_cfg.videoQosType = 0;
    stream_cfg.encryptionFlagsEnabled = 0;

    webrtc_session_sink_t::init_t sink_cfg {};
    sink_cfg.session_id = session_id;
    // Key ABR state per peer session so rapid reconnects sharing a persistent clientId never race abr::cleanup.
    sink_cfg.client_key = "webrtc-" + session_id;
    sink_cfg.app_name = resolved_app_name;
    sink_cfg.launch_session_id = launch_session_id;
    sink_cfg.video_codec = selected_codec;
    sink_cfg.enable_mic = enable_mic_track;
    sink_cfg.enable_clipboard = req.enable_clipboard;
    const auto [playout_min_10ms, playout_max_10ms] = resolve_playout_delay_bounds_10ms(req.jitter_mode);
    sink_cfg.enable_abr = req.enable_abr;
    sink_cfg.full_range = negotiated_profile.full_range;
    sink_cfg.rtp_color_space = negotiated_profile.rtp_color_space;
    sink_cfg.playout_delay_min_10ms = playout_min_10ms;
    sink_cfg.playout_delay_max_10ms = playout_max_10ms;
    sink_cfg.target_fps = fps;
    sink_cfg.scale = scale;
    sink_cfg.packetsize = packetsize;
    sink_cfg.initial_video_bitrate_kbps = stream_cfg.monitor.bitrate;
    sink_cfg.configured_total_bitrate_kbps = bitrate_kbps;
    sink_cfg.video_pt = video_pt;
    sink_cfg.video_rtx_pt = video_rtx_pt;
    sink_cfg.rtx_negotiated = rtx_negotiated;
    sink_cfg.video_ssrc = video_ssrc;
    sink_cfg.video_rtx_ssrc = video_rtx_ssrc;
    sink_cfg.playout_delay_ext_id = video_info.playout_delay_ext_id;
    sink_cfg.color_space_ext_id = video_info.color_space_ext_id;
    sink_cfg.mid_ext_id = video_info.mid_ext_id;
    sink_cfg.video_mid = video_info.mid;
    sink_cfg.audio_pt = has_opus ? static_cast<std::uint8_t>(audio_info.opus_pt) : 0u;
    sink_cfg.audio_ssrc = audio_ssrc;
    sink_cfg.cname = video_cname;

    auto sink = std::make_shared<webrtc_session_sink_t>(std::move(sink_cfg));
    auto stream_session = stream::session::alloc(stream_cfg, *launch_session);
    sink->bind_stream_session(stream_session);
    stream::session::attach_webrtc(*stream_session, sink);
    {
      const auto clip_offer = (!req.enable_clipboard || !config::input.clipboard_sync) ?
                                clipboard_bridge::offer_e::off_config :
                                clipboard_bridge::bridge_t::instance().agent_state();
      clipboard_bridge::bridge_t::instance().note_offer(launch_session_id, clip_offer);
    }

    struct gather_state_t {
      std::mutex mutex;
      std::condition_variable cv;
      bool done {false};
      std::optional<std::chrono::steady_clock::time_point> settle_deadline;
    };
    auto gather_state = std::make_shared<gather_state_t>();
    const bool has_external_ice = !rtc_cfg.iceServers.empty();

    pc->onGatheringStateChange([gather_state](rtc::PeerConnection::GatheringState state) {
      if (state == rtc::PeerConnection::GatheringState::Complete) {
        {
          std::lock_guard lg {gather_state->mutex};
          gather_state->done = true;
        }
        gather_state->cv.notify_all();
      }
    });
    pc->onLocalCandidate([gather_state, has_external_ice, has_turn_relay, effective_force_relay](rtc::Candidate cand) {
      const auto type = cand.type();
      std::optional<std::chrono::milliseconds> settle_window;
      if (effective_force_relay) {
        if (type == rtc::Candidate::Type::Relayed) {
          settle_window = 150ms;
        }
      } else if (!has_external_ice) {
        if (type == rtc::Candidate::Type::Host) {
          settle_window = 50ms;
        }
      } else {
        if (type == rtc::Candidate::Type::Relayed) {
          settle_window = 150ms;
        } else if (type == rtc::Candidate::Type::ServerReflexive) {
          settle_window = has_turn_relay ? 350ms : 150ms;
        }
      }
      if (!settle_window) {
        return;
      }
      const auto target = std::chrono::steady_clock::now() + *settle_window;
      bool tightened = false;
      {
        std::lock_guard lg {gather_state->mutex};
        if (!gather_state->settle_deadline || target < *gather_state->settle_deadline) {
          gather_state->settle_deadline = target;
          tightened = true;
        }
      }
      if (tightened) {
        gather_state->cv.notify_all();
      }
    });

    sink->bind_peer_and_tracks(pc, video_track, audio_track);

    auto cleanup_pc_guard = util::fail_guard([&]() {
      if (pc) {
        pc->onGatheringStateChange(nullptr);
        pc->onLocalCandidate(nullptr);
      }
      sink->mark_stopping_by_manager();
      sink->close();
    });

    const auto gather_start = std::chrono::steady_clock::now();
    try {
      pc->setRemoteDescription(*remote_desc);
      pc->setLocalDescription(rtc::Description::Type::Answer);
    } catch (const std::exception &e) {
      resp.status_code = 500;
      resp.error = std::string("WebRTC SDP negotiation failed: ") + e.what();
      return resp;
    }

    const std::string remote_addr = !req.remote_address.empty() ? req.remote_address : "127.0.0.1";
    auto managed = std::make_shared<managed_session_t>();
    managed->session_id = session_id;
    managed->stream_session = stream_session;
    managed->sink = sink;

    // Register the session and kick off host preparation + stream startup asynchronously so
    // the HTTP SDP Answer returns immediately once server ICE gathering settles (~5-50ms on LAN).
    // Browser ICE connectivity checks and DTLS/SRTP handshake now overlap completely with
    // display preparation instead of waiting serially behind it.
    {
      std::lock_guard lg {g_sessions_mutex};
      if (g_sessions.size() >= kMaxConcurrentSessions) {
        resp.status_code = 429;
        resp.error = "Too many concurrent WebRTC sessions";
        return resp;
      }
      g_sessions.emplace(session_id, managed);
    }
    cleanup_pc_guard.disable();

    const bool should_execute_app = (webrtc::running_app_id() == 0 && resolved_appid > 0);
    {
      std::lock_guard slg {managed->startup_mutex};
      if (!managed->startup_cancelled.load(std::memory_order_acquire)) {
        managed->startup_thread = std::thread([managed, launch_session, resolved_appid, should_execute_app, remote_addr]() {
          if (managed->startup_cancelled.load(std::memory_order_acquire) || managed->sink->is_closed()) {
            return;
          }

          auto prep = webrtc::prepare_host_session(launch_session, resolved_appid, should_execute_app);
          if (!prep.ok) {
            BOOST_LOG(error) << "WebRTC ["sv << managed->session_id
                             << "]: async host session preparation failed ("sv << prep.status_code
                             << "): "sv << prep.status_message;
            schedule_async_stop(managed->session_id);
            return;
          }

          if (managed->startup_cancelled.load(std::memory_order_acquire) || managed->sink->is_closed()) {
            webrtc::release_pending_host_session(prep.pending_token, prep.configured_display, prep.launched_app);
            return;
          }

          // Mark host_prepared before releasing prep.pending_token so total session checks
          // never observe a zero-count gap while transitioning from pending to active.
          managed->host_prepared.store(true, std::memory_order_release);

          int start_rc = -1;
          try {
            start_rc = stream::session::start(*managed->stream_session, remote_addr);
          } catch (const std::exception &e) {
            BOOST_LOG(error) << "WebRTC ["sv << managed->session_id << "]: stream::session::start threw: "sv << e.what();
            start_rc = -1;
          }

          if (start_rc != 0) {
            managed->host_prepared.store(false, std::memory_order_release);
            webrtc::release_pending_host_session(prep.pending_token, prep.configured_display, prep.launched_app);
            BOOST_LOG(error) << "WebRTC ["sv << managed->session_id << "]: failed to start streaming session"sv;
            schedule_async_stop(managed->session_id);
            return;
          }

          managed->stream_started.store(true, std::memory_order_release);
          webrtc::release_pending_host_session(prep.pending_token, false, false);
          managed->sink->notify_stream_started();
        });
      }
    }

    const auto hard_deadline = gather_start + (has_external_ice ? 2500ms : 800ms);
    {
      std::unique_lock lk {gather_state->mutex};
      while (!gather_state->done && !sink->has_peer_failed()) {
        const auto now = std::chrono::steady_clock::now();
        const auto target_deadline = gather_state->settle_deadline ?
                                       std::min(*gather_state->settle_deadline, hard_deadline) :
                                       hard_deadline;
        if (now >= target_deadline) {
          break;
        }
        gather_state->cv.wait_until(lk, target_deadline);
      }
    }
    pc->onGatheringStateChange(nullptr);
    pc->onLocalCandidate(nullptr);

    auto is_peer_failed = [&]() {
      const auto st = pc->state();
      return sink->has_peer_failed() ||
             st == rtc::PeerConnection::State::Failed ||
             st == rtc::PeerConnection::State::Closed;
    };

    auto local_desc = pc->localDescription();
    if (!local_desc || is_peer_failed()) {
      stop_session(session_id);
      resp.status_code = 500;
      resp.error = !local_desc ? "Failed to generate WebRTC SDP answer" : "WebRTC PeerConnection failed during setup";
      return resp;
    }

    sink->start_connect_timeout();

    resp.ok = true;
    resp.status_code = 200;
    resp.session_id = session_id;
    resp.sdp = local_desc->generateSdp();
    resp.type = "answer";
    resp.negotiated = negotiated_params_t {
      .codec = (selected_codec == video_codec_e::av1) ? "av1" : (selected_codec == video_codec_e::hevc ? "hevc" : "h264"),
      .width = width,
      .height = height,
      .fps = fps,
      .scale = scale,
      .packetsize = packetsize,
      .remb = false,
      .force_relay = effective_force_relay,
      .audio_bitrate_kbps = audio_cfg.bitrate_kbps,
      .audio_packet_duration_ms = audio_cfg.packet_duration_ms,
      .audio_vbr = audio_cfg.vbr,
      .audio_silence_suppression = audio_cfg.silence_suppression,
      .bit_depth = negotiated_profile.bit_depth,
      .chroma_subsampling = negotiated_profile.chroma,
      .color_space = negotiated_profile.color_space,
      .hdr_mode = negotiated_profile.hdr_mode,
      .full_range = negotiated_profile.full_range,
      .hevc_profile_id = negotiated_profile.hevc_profile_id,
      .use_vdd = req.use_vdd,
      .custom_screen_mode = custom_screen_mode,
    };

    BOOST_LOG(info) << "WebRTC ["sv << session_id << "]: session started codec="sv << resp.negotiated.codec
                    << " (pt="sv << static_cast<int>(video_pt)
                    << ", offered=["sv << video_info.offered_codecs << "], hevc_mode="sv << video::active_hevc_mode
                    << ", av1_mode="sv << video::active_av1_mode << ")"sv
                    << " "sv << width << 'x' << height << '@' << fps
                    << " bitrate="sv << bitrate_kbps << "Kbps (video="sv << stream_cfg.monitor.bitrate << "Kbps)"sv
                    << " audio="sv << audio_cfg.bitrate_kbps << "Kbps/"sv << audio_cfg.packet_duration_ms << "ms/"sv
                    << (audio_cfg.vbr ? "vbr"sv : "cbr"sv) << '/'
                    << (audio_cfg.silence_suppression ? "dtx"sv : "cont"sv)
                    << " range="sv << (req.full_range ? "full"sv : "limited"sv)
                    << " abr="sv << (req.enable_abr ? "on"sv : "off"sv)
                    << " rtx="sv << (rtx_negotiated ? "on"sv : "off"sv)
                    << " ice="sv << rtc_cfg.iceServers.size()
                    << (effective_force_relay ? "(relay)"sv : ""sv)
                    << " mic="sv << (enable_mic_track ? "on"sv : "off"sv)
                    << " client="sv << identity.client_cert_uuid
                    << " vdd="sv << (req.use_vdd ? "on"sv : "off"sv)
                    << " screen_mode="sv << custom_screen_mode;
    return resp;
  }

  bool stop_session(const std::string &session_id) {
    std::shared_ptr<managed_session_t> managed;
    {
      std::lock_guard lg {g_sessions_mutex};
      auto it = g_sessions.find(session_id);
      if (it == g_sessions.end()) {
        return false;
      }
      managed = std::move(it->second);
      g_sessions.erase(it);
    }

    BOOST_LOG(info) << "WebRTC ["sv << session_id << "]: stopping session"sv;

    managed->startup_cancelled.store(true, std::memory_order_release);

    if (managed->sink) {
      managed->sink->mark_stopping_by_manager();
      managed->sink->close();
    }

    std::thread startup_to_join;
    {
      std::lock_guard slg {managed->startup_mutex};
      if (managed->startup_thread.joinable()) {
        startup_to_join = std::move(managed->startup_thread);
      }
    }
    if (startup_to_join.joinable()) {
      if (startup_to_join.get_id() != std::this_thread::get_id()) {
        startup_to_join.join();
      } else {
        startup_to_join.detach();
      }
    }

    if (managed->stream_session && managed->stream_started.load(std::memory_order_acquire)) {
      stream::session::stop(*managed->stream_session);
      stream::session::join(*managed->stream_session);
    }
    if (managed->host_prepared.exchange(false, std::memory_order_acq_rel)) {
      webrtc::release_stopped_host_session();
    }
    return true;
  }

  void terminate_sessions() {
    std::vector<std::string> ids;
    {
      std::lock_guard lg {g_sessions_mutex};
      ids.reserve(g_sessions.size());
      for (const auto &[id, _] : g_sessions) {
        ids.push_back(id);
      }
    }
    for (const auto &id : ids) {
      stop_session(id);
    }
  }
#else
  int session_count() {
    return 0;
  }

  offer_response_t create_session(const offer_request_t &req) {
    (void) req;
    offer_response_t resp {};
    resp.ok = false;
    resp.status_code = 503;
    resp.error = "Native WebRTC transport is disabled in this build";
    return resp;
  }

  bool stop_session(const std::string &session_id) {
    (void) session_id;
    return false;
  }

  void terminate_sessions() {}
#endif  // SUNSHINE_ENABLE_WEBRTC
}  // namespace webrtc
