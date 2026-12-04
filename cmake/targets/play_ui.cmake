option(BUILD_PLAY_UI "Build the standalone /play WebRTC UI via npm" ON)
if(NOT BUILD_PLAY_UI)
    return()
endif()
find_program(NPM npm REQUIRED)
set(_play_npm_command "${NPM}")
if(WIN32)
    list(PREPEND _play_npm_command cmd /D /C call)
endif()
set(_play_npm_flags)
if(NPM_OFFLINE)
    list(APPEND _play_npm_flags --offline)
endif()

set(_play_source_dir "${SUNSHINE_SOURCE_ASSETS_DIR}/common/play")
set(_play_npm_stamp "${_play_source_dir}/node_modules/.sunshine-play-dependencies")
set(_play_npm_manifest "${_play_source_dir}/package.json")
set(_play_npm_lock "${_play_source_dir}/package-lock.json")
set(_play_install_deps "${_play_npm_manifest}")
set(_play_install_subcommand install)
if(EXISTS "${_play_npm_lock}")
    list(APPEND _play_install_deps "${_play_npm_lock}")
    set(_play_install_subcommand ci)
endif()

add_custom_command(OUTPUT "${_play_npm_stamp}"
        COMMAND ${_play_npm_command} ${_play_install_subcommand} ${_play_npm_flags}
        COMMAND "${CMAKE_COMMAND}" -E touch "${_play_npm_stamp}"
        DEPENDS ${_play_install_deps}
        WORKING_DIRECTORY "${_play_source_dir}"
        COMMENT "Installing /play WebRTC UI dependencies"
        VERBATIM)

file(GLOB_RECURSE _play_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES FALSE
        "${_play_source_dir}/index.html"
        "${_play_source_dir}/vite.config.js"
        "${_play_source_dir}/src/*")
set(_play_output_html "${PROJECT_BINARY_DIR}/assets/play/index.html")
set(_play_stamp "${PROJECT_BINARY_DIR}/play-ui.stamp")
add_custom_command(OUTPUT "${_play_stamp}" "${_play_output_html}"
        COMMAND "${CMAKE_COMMAND}" -E env
            "PLAY_OUT_DIR=${PROJECT_BINARY_DIR}/assets/play"
            ${_play_npm_command} run build
        COMMAND "${CMAKE_COMMAND}" -E touch "${_play_stamp}"
        DEPENDS "${_play_npm_stamp}" ${_play_inputs}
        WORKING_DIRECTORY "${_play_source_dir}"
        COMMENT "Building standalone /play WebRTC UI assets"
        VERBATIM)
add_custom_target(play-ui ALL DEPENDS "${_play_stamp}" "${_play_output_html}")
