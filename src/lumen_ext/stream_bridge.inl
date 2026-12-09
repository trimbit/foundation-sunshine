/**
 * @file src/lumen_ext/stream_bridge.inl
 * @brief WebRTC session bridge functions included at the end of namespace stream::session.
 */

struct resolved_display_target_t {
  bool resolved = true;
  std::string device_id;
  std::string display_name;
  bool use_vdd = false;
};

inline resolved_display_target_t
resolve_session_display_target(const session_t &session) {
  resolved_display_target_t out;
  out.use_vdd = session.use_vdd;

  const auto active_display_event = mail::man->event<std::string>(mail::active_display);
  const auto active_display = active_display_event->view(std::chrono::milliseconds { 0 });
  const bool has_active_display = active_display && !active_display->empty();
  const std::string target_display = has_active_display ?
                                       *active_display :
                                       session.config.monitor.display_name;
  out.display_name = target_display;
  if (target_display.empty()) {
    return out;
  }

  const auto devices = display_device::enum_available_devices();
  const auto device_it = std::find_if(devices.begin(), devices.end(), [&](const auto &entry) {
    return entry.first == target_display ||
           entry.second.display_name == target_display ||
           entry.second.friendly_name == target_display;
  });
  if (device_it != devices.end()) {
    out.device_id = device_it->first;
    out.display_name = device_it->second.display_name.empty() ? device_it->first : device_it->second.display_name;
    out.use_vdd = device_it->second.friendly_name == ZAKO_NAME;
  }
  else if (has_active_display) {
    out.resolved = false;
    BOOST_LOG(warning) << "Current capture display [" << target_display
                       << "] is no longer available; skipping display device reconfiguration";
  }
  else {
    out.device_id = target_display;
  }
  return out;
}

void
attach_webrtc(session_t &session, std::shared_ptr<webrtc::session_sink_t> sink) {
  session.webrtc = std::move(sink);
}

void
request_idr(session_t &session) {
  if (session.video.idr_events) {
    session.video.idr_events->raise(true);
  }
}

std::shared_ptr<input::input_t>
get_input(const session_t &session) {
  return session.input;
}

std::string
client_key(const session_t &session) {
  return session.client_name;
}

int
current_total_bitrate_kbps(const session_t &session) {
  return session.config.monitor.bitrate_budget ? session.config.monitor.bitrate_budget->total() : 0;
}

bool
set_session_bitrate(session_t &session, int bitrate_kbps, bool notify_client) {
  if (session.lifecycle.state() != state_e::RUNNING || !session.config.monitor.bitrate_budget || bitrate_kbps <= 0) {
    return false;
  }
  const auto total = request_total_bitrate(session, bitrate_kbps);
  perf::update_session_bitrate(session.launch_session_id, total);
  if (notify_client && !session.webrtc) {
    send_host_bitrate_update(&session, total);
  }
  return true;
}

bool
set_fps_cap(session_t &session, int max_fps) {
  if (session.lifecycle.state() != state_e::RUNNING || !session.mail) {
    return false;
  }
  const int sanitized = (max_fps > 0) ? std::clamp(max_fps, 1, 240) : 0;
  session.mail->event<int>(std::string_view { "fps_cap" })->raise(sanitized);
  return true;
}

bool
resize_session(session_t &session, int &width_io, int &height_io, double &scale_io) {
  if (session.lifecycle.state() != state_e::RUNNING) {
    width_io = session.config.monitor.width;
    height_io = session.config.monitor.height;
    scale_io = session.virtual_display_scale;
    return false;
  }

  const int requested_w = (width_io > 0) ? width_io : session.config.monitor.width;
  const int requested_h = (height_io > 0) ? height_io : session.config.monitor.height;
  const int width = std::clamp(requested_w, 640, 7680) & ~1;
  const int height = std::clamp(requested_h, 360, 4320) & ~1;
  const double effective_scale = (std::isfinite(scale_io) && scale_io >= 1.0 && scale_io <= 2.0) ?
                                   scale_io :
                                   session.virtual_display_scale;

  constexpr double kScaleEpsilon = 1e-4;
  const bool same_dims = (width == session.config.monitor.width && height == session.config.monitor.height);
  const bool same_scale = (std::abs(effective_scale - session.virtual_display_scale) < kScaleEpsilon);
  if (same_dims && same_scale) {
    width_io = session.config.monitor.width;
    height_io = session.config.monitor.height;
    scale_io = session.virtual_display_scale;
    return true;
  }

  const auto resolved_display = resolve_session_display_target(session);
  bool applied = resolved_display.resolved;
  if (applied && !same_dims) {
    rtsp_stream::launch_session_t temp_launch_session {};
    temp_launch_session.id = session.launch_session_id;
    temp_launch_session.width = width;
    temp_launch_session.height = height;
    temp_launch_session.fps = session.config.monitor.framerate;
    temp_launch_session.enable_hdr = session.enable_hdr;
    temp_launch_session.synthetic_hdr = session.synthetic_hdr;
    temp_launch_session.enable_sops = session.enable_sops;
    temp_launch_session.client_name = session.client_name;
    temp_launch_session.client_cert_uuid = session.client_cert_uuid;
    temp_launch_session.use_vdd = resolved_display.use_vdd;
    temp_launch_session.custom_screen_mode = session.custom_screen_mode;
    temp_launch_session.frame_pipeline_policy = session.frame_pipeline_policy;
    temp_launch_session.frame_pipeline_policy_resolved = session.frame_pipeline_policy_resolved;
    temp_launch_session.hdr_capabilities = session.hdr_capabilities;
    temp_launch_session.reported_hdr_capabilities = session.reported_hdr_capabilities;
    temp_launch_session.hdr_target_source = session.hdr_target_source;
    if (!resolved_display.device_id.empty()) {
      temp_launch_session.env["SUNSHINE_CLIENT_DISPLAY_NAME"] = resolved_display.device_id;
    }

    bool display_applied = false;
    const bool allowed = run_display_reconfiguration_if_single_video_session([&]() {
      const auto result = display_device::session_t::get().configure_display(config::video, temp_launch_session, true);
      display_applied = result.result == display_device::session_t::configure_result_t::result_e::success;
      if (!display_applied) {
        BOOST_LOG(warning) << "WebRTC dynamic display reconfiguration not applied: " << result.message;
      }
    });
    applied = streaming::commit_display_resolution(allowed, display_applied, [&]() {
      session.config.monitor.width = width;
      session.config.monitor.height = height;
      perf::update_session_display(session.launch_session_id, width, height, session.config.monitor.framerate);
    });
  }

#ifdef _WIN32
  if (applied && !same_scale) {
    bool scale_applied = false;
    if (!resolved_display.display_name.empty() || !resolved_display.device_id.empty()) {
      if (const auto scale_info = display_device::w_utils::get_display_scale_info(
            resolved_display.display_name, resolved_display.device_id);
          scale_info && scale_info->scale_set_supported) {
        const int scale_percent = static_cast<int>(std::lround(effective_scale * 100.0));
        const auto scale_res = display_device::w_utils::set_display_scale({}, scale_info->device_id, scale_percent);
        if (scale_res.success) {
          session.virtual_display_scale = effective_scale;
          scale_applied = true;
        }
        else {
          BOOST_LOG(warning) << "WebRTC display scale update failed: " << scale_res.message;
        }
      }
      else {
        BOOST_LOG(warning) << "WebRTC display scale update unsupported or display not found";
      }
    }
    else {
      BOOST_LOG(warning) << "WebRTC display scale skipped: no resolved active display";
    }
    if (!scale_applied) {
      applied = false;
    }
  }
#else
  if (applied) {
    session.virtual_display_scale = effective_scale;
  }
#endif

  width_io = session.config.monitor.width;
  height_io = session.config.monitor.height;
  scale_io = session.virtual_display_scale;
  if (applied && session.video.idr_events) {
    session.video.idr_events->raise(true);
  }
  return applied;
}

bool
enqueue_webrtc_mic_packet(
  std::uint32_t session_id,
  std::vector<std::uint8_t> opus_data,
  std::uint16_t sequence_number,
  std::optional<std::uint32_t> timestamp_ms
) {
  auto ref = broadcast_shared.try_ref();
  if (!ref) {
    return false;
  }
  auto &ctx = *ref.get();
  if (ctx.mic_session_count.load(boost::memory_order_acquire) == 0) {
    return false;
  }
  ctx.webrtc_mic.push(lumen_ext::webrtc_mic_packet_t {
    session_id,
    std::move(opus_data),
    sequence_number,
    timestamp_ms,
  });
  return true;
}
