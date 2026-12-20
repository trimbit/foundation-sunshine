# Lumen extension sources appended to SUNSHINE_HOST_SOURCES.
# Kept in a separate file included at EOF of cmake/sources/host.cmake
# so upstream edits to host.cmake never conflict with our additions.
set(_LUMEN_EXT_HOST_SOURCES
    src/audio_silence_gate.h
    src/video_stepped_idle.h
    src/lumen_ext/config_ext.h
    src/lumen_ext/confighttp_ext.h
    src/lumen_ext/stream_types.h
    src/lumen_ext/stream_bridge_helpers.inl
    src/lumen_ext/stream_bridge.inl
    src/webrtc/clipboard_wire.cpp src/webrtc/clipboard_wire.h
    src/webrtc/webrtc_host.cpp src/webrtc/webrtc_host.h
    src/webrtc/webrtc_pacer.cpp src/webrtc/webrtc_pacer.h
    src/webrtc/webrtc_protocol.cpp src/webrtc/webrtc_protocol.h
    src/webrtc/webrtc_rtp.cpp src/webrtc/webrtc_rtp.h
    src/webrtc/webrtc_startup_idr.cpp src/webrtc/webrtc_startup_idr.h
    src/webrtc/webrtc_transport.cpp src/webrtc/webrtc_transport.h
    src/confighttp/webrtc.cpp src/confighttp/webrtc.h
    src/confighttp/play.cpp src/confighttp/play.h
    src/confighttp/web_files.cpp src/confighttp/web_files.h
    src/web_files/web_files.cpp src/web_files/web_files.h
)
list(TRANSFORM _LUMEN_EXT_HOST_SOURCES PREPEND "${CMAKE_SOURCE_DIR}/")
list(APPEND SUNSHINE_HOST_SOURCES ${_LUMEN_EXT_HOST_SOURCES})
unset(_LUMEN_EXT_HOST_SOURCES)
