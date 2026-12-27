# SPDX-License-Identifier: GPL-3.0-only
cmake_minimum_required(VERSION 3.22)
project(InThe1stDegreeEnhanced VERSION 1.6.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<0:>")
if(MSVC)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
endif()

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
find_package(SDL3 3.2 CONFIG REQUIRED)
set(FFMPEG_ROOT "" CACHE PATH "Shared FFmpeg SDK")
set(FLUIDSYNTH_ROOT "" CACHE PATH "Shared FluidSynth SDK")
find_path(FFMPEG_INCLUDE_DIR libavformat/avformat.h HINTS "${FFMPEG_ROOT}/include" REQUIRED)
foreach(component avformat avcodec avutil swresample swscale)
    find_library(FFMPEG_${component}_LIBRARY NAMES ${component} HINTS "${FFMPEG_ROOT}/lib" REQUIRED)
    list(APPEND FFMPEG_LIBRARIES "${FFMPEG_${component}_LIBRARY}")
endforeach()
find_path(FLUIDSYNTH_INCLUDE_DIR fluidsynth.h HINTS "${FLUIDSYNTH_ROOT}/include" REQUIRED)
find_library(FLUIDSYNTH_LIBRARY NAMES fluidsynth libfluidsynth-3 HINTS "${FLUIDSYNTH_ROOT}/lib" REQUIRED)
include(cmake/GeneralUserGS.cmake)
set(redraw_model "${PROJECT_SOURCE_DIR}/models/character-redraw.dat")
configure_file("${redraw_model}" "${CMAKE_BINARY_DIR}/character-redraw.dat" COPYONLY)

add_library(disc_image STATIC src/disc_image.cpp)
target_include_directories(disc_image PUBLIC "${PROJECT_SOURCE_DIR}/src")
add_executable(disc-inspect src/main.cpp src/sha256.cpp)
target_link_libraries(disc-inspect PRIVATE disc_image)

add_library(disc_case STATIC src/disc_case.cpp src/disc_font.cpp src/mohawk.cpp src/sha256.cpp)
target_link_libraries(disc_case PUBLIC disc_image)
add_library(cue_midi STATIC src/cue_midi.cpp)
target_include_directories(cue_midi SYSTEM PUBLIC "${FLUIDSYNTH_INCLUDE_DIR}")
target_link_libraries(cue_midi PRIVATE "${FLUIDSYNTH_LIBRARY}" SDL3::SDL3)
set(fsrcnnx "${PROJECT_SOURCE_DIR}/third_party/fsrcnnx/FSRCNNX_x2_8-0-4-1.glsl")
set(embed_shader "${PROJECT_SOURCE_DIR}/tools/embed_fsrcnnx.py")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/fsrcnnx.inc"
    COMMAND Python3::Interpreter "${embed_shader}" "${fsrcnnx}" "${CMAKE_CURRENT_BINARY_DIR}/fsrcnnx.inc"
    DEPENDS "${embed_shader}" "${fsrcnnx}" VERBATIM)
add_library(cue_runtime STATIC src/cue_movie.cpp src/quicktime_edits.cpp src/story_screen.cpp src/wide_screen.cpp
    src/case_checkpoint.cpp src/courtroom_rules.cpp src/disc_paths.cpp
    src/achievements.cpp src/achievement_panel.cpp
    src/video_filter.cpp src/neural_upscale.cpp src/view_settings.cpp src/display.cpp src/graphics_device.cpp src/artwork.cpp
    src/scene_composite.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/fsrcnnx.inc")
target_include_directories(cue_runtime PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(cue_runtime SYSTEM PUBLIC "${FFMPEG_INCLUDE_DIR}")
target_link_libraries(cue_runtime PUBLIC SDL3::SDL3 disc_case cue_midi ${FFMPEG_LIBRARIES})

set(icons "${CMAKE_BINARY_DIR}/artwork")
set(artwork "${PROJECT_SOURCE_DIR}/packaging/inthe1stdegree.svg")
set(render_icon "${PROJECT_SOURCE_DIR}/tools/render_icon.py")
set(ui_artwork "${icons}/window_icon.inc" "${icons}/case_bridge.inc" "${icons}/case_tools.inc"
    "${icons}/inthe1stdegree.ico" "${icons}/inthe1stdegree.png" "${icons}/settings_font.inc")
add_custom_command(OUTPUT ${ui_artwork}
    COMMAND Python3::Interpreter "${render_icon}" "${artwork}" "${icons}"
    DEPENDS "${render_icon}" "${artwork}" "${PROJECT_SOURCE_DIR}/packaging/case-bridge.png"
            "${PROJECT_SOURCE_DIR}/packaging/case-tools.svg" VERBATIM)
add_custom_target(app-icons DEPENDS ${ui_artwork})
target_sources(cue_runtime PRIVATE src/settings_window.cpp "${icons}/settings_font.inc")
target_include_directories(cue_runtime PRIVATE "${icons}")
add_dependencies(cue_runtime app-icons)

add_executable(cue-play WIN32 src/cue_player.cpp)
target_link_libraries(cue-play PRIVATE cue_runtime)
add_dependencies(cue-play app-icons)
target_include_directories(cue-play PRIVATE "${icons}")
target_compile_definitions(cue-play PRIVATE IN1D_VERSION="${PROJECT_VERSION}")
if(WIN32)
    enable_language(RC)
    target_link_libraries(cue_runtime PRIVATE dxgi)
    set_target_properties(cue-play PROPERTIES OUTPUT_NAME "${PROJECT_NAME}")
    configure_file(packaging/windows.rc.in "${icons}/app.rc" @ONLY)
    target_sources(cue-play PRIVATE "${icons}/app.rc")
    # The driver reads the hybrid GPU exports before main. Both executables
    # run the same player, sharing settings, saves and runtime libraries.
    add_executable(cue-performance WIN32 src/cue_player.cpp src/prefer_discrete.cpp "${icons}/app.rc")
    target_link_libraries(cue-performance PRIVATE cue_runtime)
    target_include_directories(cue-performance PRIVATE "${icons}")
    target_compile_definitions(cue-performance PRIVATE IN1D_VERSION="${PROJECT_VERSION}")
    set_target_properties(cue-performance PROPERTIES OUTPUT_NAME "${PROJECT_NAME}-Performance")
    add_dependencies(cue-play cue-performance)
    set_property(SOURCE "${icons}/app.rc" PROPERTY OBJECT_DEPENDS "${icons}/inthe1stdegree.ico")
    file(GLOB fluid_dll CONFIGURE_DEPENDS "${FLUIDSYNTH_ROOT}/bin/*fluidsynth*.dll")
    set(runtime_dlls "$<TARGET_FILE:SDL3::SDL3-shared>" ${fluid_dll})
    foreach(component avformat avcodec avutil swresample swscale)
        file(GLOB dll CONFIGURE_DEPENDS "${FFMPEG_ROOT}/bin/${component}-*.dll")
        if(NOT dll OR NOT fluid_dll)
            message(FATAL_ERROR "Missing runtime DLLs. Check FFMPEG_ROOT and FLUIDSYNTH_ROOT.")
        endif()
        list(APPEND runtime_dlls ${dll})
    endforeach()
    add_custom_command(TARGET cue-play POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        ${runtime_dlls} "$<TARGET_FILE_DIR:cue-play>" VERBATIM)
else()
    set_target_properties(cue-play PROPERTIES OUTPUT_NAME inthe1stdegreeenhanced)
endif()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
include(cmake/PackNative.cmake)
