# Exclude Lumen extension standalone unit test sources from the main test_sunshine
# target so upstream edits to tests/CMakeLists.txt do not conflict.
list(REMOVE_ITEM TEST_SOURCES
    ${CMAKE_SOURCE_DIR}/tests/unit/test_webrtc_protocol.cpp
    ${CMAKE_SOURCE_DIR}/tests/unit/test_webrtc_transport.cpp
    ${CMAKE_SOURCE_DIR}/tests/unit/webrtc_transport_test_stubs.cpp
    ${CMAKE_SOURCE_DIR}/tests/unit/test_web_files.cpp
    ${CMAKE_SOURCE_DIR}/tests/unit/web_files_test_stubs.cpp
    ${CMAKE_SOURCE_DIR}/tests/unit/test_silence_gate.cpp
    ${CMAKE_SOURCE_DIR}/tests/unit/test_video_stepped_idle.cpp
)
