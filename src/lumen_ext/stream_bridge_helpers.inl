/**
 * @file src/lumen_ext/stream_bridge_helpers.inl
 * @brief Internal helpers included inside namespace stream right after session_t.
 */

template <class RegSet, class MixSet, class Mixer, class Stats>
void
lumen_webrtc_drain_mic_packets(
  broadcast_ctx_t &ctx,
  const RegSet &registered_sources,
  MixSet &mixer_sources,
  Mixer &mixer,
  Stats &stats
) {
  auto pending_webrtc = ctx.webrtc_mic.take_all();
  for (const auto &pkt : pending_webrtc) {
    if (!registered_sources.contains(pkt.session_id)) {
      ++stats.unregistered;
      continue;
    }
    if (!mic_mixer::is_valid_opus_packet(pkt.opus_data.data(), pkt.opus_data.size())) {
      ++stats.invalid_data;
      continue;
    }
    ++stats.total_packets;
    if (!mixer_sources.contains(pkt.session_id)) {
      if (!mixer.add_source(pkt.session_id)) {
        ++stats.decode_failed;
        continue;
      }
      mixer_sources.insert(pkt.session_id);
    }
    if (mixer.push_packet(
          pkt.session_id,
          pkt.opus_data.data(),
          pkt.opus_data.size(),
          pkt.sequence_number,
          pkt.timestamp_ms)) {
      ++stats.accepted_packets;
    }
  }
}

template <class Payload, class Packet, class OnSentFn>
bool
lumen_webrtc_send_video(session_t &session, const Payload &payload, const Packet &packet, OnSentFn &&on_sent) {
  if (!session.webrtc) {
    return false;
  }
  session.webrtc->send_video(
    reinterpret_cast<const std::uint8_t *>(payload.data()),
    payload.size(),
    packet->is_idr(),
    packet->frame_timestamp);
  on_sent(static_cast<std::uint64_t>(payload.size()));
  telemetry::hooks::count(session.launch_session_id, telemetry::hooks::counter_e::frames_sent);
  return true;
}

template <class PacketData>
bool
lumen_webrtc_send_audio(session_t &session, const PacketData &packet_data) {
  if (!session.webrtc) {
    return false;
  }
  session.webrtc->send_audio(
    reinterpret_cast<const std::uint8_t *>(std::begin(packet_data)),
    packet_data.size(),
    session.config.audio.packetDuration);
  return true;
}

template <class Bytes>
bool
lumen_webrtc_send_clipboard(session_t *s, const Bytes &bytes) {
  if (!s->webrtc) {
    return false;
  }
  if (s->webrtc->send_clipboard(bytes)) {
    clipboard_bridge::bridge_t::instance().note_outbound(s->launch_session_id);
  }
  return true;
}

inline void
lumen_webrtc_video_capture(session_t *session) {
  BOOST_LOG(debug) << "Start capturing Video"sv;
  BOOST_LOG(debug) << "stream.cpp: session->config.monitor.display_name = ["
                   << (session->config.monitor.display_name.empty() ? "<empty>" : session->config.monitor.display_name)
                   << "]";
  auto video_config = session->config.monitor;
#ifdef _WIN32
  // ms-wts-query-session-20261121, Remarks: retain the console/RDP distinction.
  if ((is_running_as_system_user || !display_device::w_utils::is_current_session_rdp()) &&
      (session->use_vdd || video_config.display_name == VDD_NAME || display_device::get_display_friendly_name(video_config.display_name) == ZAKO_NAME)) {
    video_config.display_name = VDD_NAME;
  }
#endif
  video_config.perf_session_id = session->launch_session_id;
  video::capture(session->mail, video_config, session->broadcast_session_id, session->video.dynamic_param_change_events,
    session->config.packetsize);
}

inline void
lumen_webrtc_audio_capture(session_t *session) {
  BOOST_LOG(debug) << "Start capturing Audio"sv;
  audio::capture(session->mail, session->config.audio, session->broadcast_session_id);
}

inline void
lumen_webrtc_terminate_sessions_nothrow() {
  try {
    webrtc::terminate_sessions();
  }
  catch (const std::exception &e) {
    BOOST_LOG(error) << "Failed to terminate WebRTC sessions during app cancel: "sv << e.what();
  }
  catch (...) {
    BOOST_LOG(error) << "Failed to terminate WebRTC sessions during app cancel"sv;
  }
}
