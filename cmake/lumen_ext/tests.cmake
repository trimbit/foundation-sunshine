# Standalone unit test targets for Lumen extensions.
# Included once at the bottom of tests/CMakeLists.txt to avoid merge conflicts.

add_executable(silence_gate_unit_tests ${CMAKE_SOURCE_DIR}/tests/unit/test_silence_gate.cpp)
target_include_directories(silence_gate_unit_tests PRIVATE "${CMAKE_SOURCE_DIR}")
target_link_libraries(silence_gate_unit_tests PRIVATE gtest_main sunshine_project_options sunshine_coverage)
set_target_properties(silence_gate_unit_tests PROPERTIES CXX_STANDARD 23)
add_test(NAME silence_gate_unit_tests COMMAND silence_gate_unit_tests)

add_executable(video_stepped_idle_unit_tests ${CMAKE_SOURCE_DIR}/tests/unit/test_video_stepped_idle.cpp)
target_include_directories(video_stepped_idle_unit_tests PRIVATE "${CMAKE_SOURCE_DIR}")
target_link_libraries(video_stepped_idle_unit_tests PRIVATE gtest_main sunshine_project_options sunshine_coverage)
set_target_properties(video_stepped_idle_unit_tests PROPERTIES CXX_STANDARD 23)
add_test(NAME video_stepped_idle_unit_tests COMMAND video_stepped_idle_unit_tests)

add_executable(webrtc_protocol_unit_tests
        ${CMAKE_SOURCE_DIR}/src/webrtc/webrtc_protocol.cpp
        ${CMAKE_SOURCE_DIR}/src/webrtc/webrtc_rtp.cpp
        ${CMAKE_SOURCE_DIR}/tests/unit/test_webrtc_protocol.cpp)
target_include_directories(webrtc_protocol_unit_tests PRIVATE
        "${CMAKE_SOURCE_DIR}")
target_link_libraries(webrtc_protocol_unit_tests
        PRIVATE ${SUNSHINE_EXTERNAL_LIBRARIES}
        gtest_main
        ${PLATFORM_LIBRARIES}
        sunshine_project_options sunshine_coverage sunshine_crypto)
target_compile_definitions(webrtc_protocol_unit_tests PRIVATE ${SUNSHINE_DEFINITIONS} ${TEST_DEFINITIONS})
target_compile_options(webrtc_protocol_unit_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SUNSHINE_COMPILE_OPTIONS}>)
set_target_properties(webrtc_protocol_unit_tests PROPERTIES CXX_STANDARD 23)
if (WIN32)
    set_target_properties(webrtc_protocol_unit_tests PROPERTIES LINK_SEARCH_START_STATIC 1)
endif ()
foreach(dep ${SUNSHINE_TARGET_DEPENDENCIES})
    add_dependencies(webrtc_protocol_unit_tests ${dep})
endforeach()
add_test(NAME webrtc_protocol_unit_tests COMMAND webrtc_protocol_unit_tests)

add_executable(webrtc_transport_unit_tests
        ${CMAKE_SOURCE_DIR}/src/webrtc/clipboard_wire.cpp
        ${CMAKE_SOURCE_DIR}/src/webrtc/webrtc_pacer.cpp
        ${CMAKE_SOURCE_DIR}/src/webrtc/webrtc_protocol.cpp
        ${CMAKE_SOURCE_DIR}/src/webrtc/webrtc_rtp.cpp
        ${CMAKE_SOURCE_DIR}/src/webrtc/webrtc_startup_idr.cpp
        ${CMAKE_SOURCE_DIR}/src/webrtc/webrtc_transport.cpp
        ${CMAKE_SOURCE_DIR}/src/clipboard_bridge.cpp
        ${CMAKE_SOURCE_DIR}/src/clipboard_blob_store.cpp
        ${CMAKE_SOURCE_DIR}/src/streaming/abr.cpp
        ${CMAKE_SOURCE_DIR}/src/streaming/bitrate.cpp
        ${CMAKE_SOURCE_DIR}/src/platform/frame_contract.cpp
        ${CMAKE_SOURCE_DIR}/tests/unit/test_webrtc_transport.cpp
        ${CMAKE_SOURCE_DIR}/tests/unit/webrtc_transport_test_stubs.cpp)
target_include_directories(webrtc_transport_unit_tests PRIVATE
        "${CMAKE_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/third-party/moonlight-common-c/enet/include"
        ${FFMPEG_INCLUDE_DIRS})
target_link_libraries(webrtc_transport_unit_tests
        PRIVATE ${SUNSHINE_EXTERNAL_LIBRARIES}
        gtest_main
        ${PLATFORM_LIBRARIES}
        sunshine_project_options sunshine_coverage sunshine_crypto)
target_compile_definitions(webrtc_transport_unit_tests PRIVATE ${SUNSHINE_DEFINITIONS} ${TEST_DEFINITIONS})
target_compile_options(webrtc_transport_unit_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SUNSHINE_COMPILE_OPTIONS}>)
set_target_properties(webrtc_transport_unit_tests PROPERTIES CXX_STANDARD 23)
if (WIN32)
    set_target_properties(webrtc_transport_unit_tests PROPERTIES LINK_SEARCH_START_STATIC 1)
endif ()
foreach(dep ${SUNSHINE_TARGET_DEPENDENCIES})
    add_dependencies(webrtc_transport_unit_tests ${dep})
endforeach()
add_test(NAME webrtc_transport_unit_tests COMMAND webrtc_transport_unit_tests)

add_executable(web_files_unit_tests
        ${CMAKE_SOURCE_DIR}/src/web_files/web_files.cpp
        ${CMAKE_SOURCE_DIR}/tests/unit/test_web_files.cpp
        ${CMAKE_SOURCE_DIR}/tests/unit/web_files_test_stubs.cpp)
target_include_directories(web_files_unit_tests PRIVATE
        "${CMAKE_SOURCE_DIR}"
        ${FFMPEG_INCLUDE_DIRS})
target_link_libraries(web_files_unit_tests
        PRIVATE ${SUNSHINE_EXTERNAL_LIBRARIES}
        gtest_main
        ${PLATFORM_LIBRARIES}
        sunshine_project_options sunshine_coverage sunshine_crypto)
target_compile_definitions(web_files_unit_tests PRIVATE ${SUNSHINE_DEFINITIONS} ${TEST_DEFINITIONS})
target_compile_options(web_files_unit_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SUNSHINE_COMPILE_OPTIONS}>)
set_target_properties(web_files_unit_tests PROPERTIES CXX_STANDARD 23)
if (WIN32)
    set_target_properties(web_files_unit_tests PROPERTIES LINK_SEARCH_START_STATIC 1)
endif ()
add_test(NAME web_files_unit_tests COMMAND web_files_unit_tests)
