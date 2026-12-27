# SPDX-License-Identifier: GPL-3.0-only
set(disc_test "${CMAKE_CURRENT_SOURCE_DIR}/test_disc_inspect.py")
add_test(NAME disc-inspect.synthetic COMMAND Python3::Interpreter "${disc_test}" $<TARGET_FILE:disc-inspect>)
add_test(NAME cue-play.startup COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_startup.py"
    $<TARGET_FILE:cue-play> "${icons}" "${PROJECT_VERSION}")
add_executable(test-case-checkpoint test_case_checkpoint.cpp)
target_link_libraries(test-case-checkpoint PRIVATE cue_runtime)
add_test(NAME cue-play.checkpoint-write COMMAND test-case-checkpoint "${CMAKE_CURRENT_BINARY_DIR}/case-write-check")
add_executable(test-courtroom-rules test_courtroom_rules.cpp)
target_link_libraries(test-courtroom-rules PRIVATE cue_runtime)
add_test(NAME cue-play.courtroom-rules COMMAND test-courtroom-rules)
add_executable(test-video-filter test_video_filter.cpp)
target_link_libraries(test-video-filter PRIVATE cue_runtime)
add_dependencies(test-video-filter cue-play)
add_test(NAME cue-play.video-filter COMMAND test-video-filter)
set_tests_properties(cue-play.video-filter PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy")

add_executable(test-story-player ../src/cue_player.cpp)
target_compile_definitions(test-story-player PRIVATE IN1D_STORY_TEST IN1D_VERSION="${PROJECT_VERSION}")
target_include_directories(test-story-player PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${icons}")
target_link_libraries(test-story-player PRIVATE cue_runtime)
add_dependencies(test-story-player cue-play)
add_test(NAME cue-play.view-settings COMMAND test-story-player --test-view "${CMAKE_BINARY_DIR}/settings-test")
add_test(NAME cue-play.disc-formats COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_disc_formats.py"
    $<TARGET_FILE:test-story-player>)
set_tests_properties(cue-play.view-settings cue-play.disc-formats PROPERTIES
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;SDL_RENDER_DRIVER=software")
set_tests_properties(cue-play.view-settings PROPERTIES TIMEOUT 20)

set(DISC_INSPECT_CUE_DIR "" CACHE PATH "Directory containing both game discs (.cue or .iso)")
if(NOT DISC_INSPECT_CUE_DIR)
    return()
endif()

# Resolve the pair once for the native and Python tests. Prefer the existing CUE fixtures when both exist.
file(GLOB images LIST_DIRECTORIES false "${DISC_INSPECT_CUE_DIR}/*")
foreach(image IN LISTS images)
    get_filename_component(name "${image}" NAME)
    string(TOLOWER "${name}" name)
    if(name MATCHES "^1stdegree([12])[.](cue|iso)$")
        if(CMAKE_MATCH_2 STREQUAL "cue" OR NOT DEFINED disc${CMAKE_MATCH_1})
            set(disc${CMAKE_MATCH_1} "${image}")
        endif()
    endif()
endforeach()
if(NOT disc1 OR NOT disc2)
    message(FATAL_ERROR "DISC_INSPECT_CUE_DIR needs 1STDEGREE1 and 1STDEGREE2 (.cue or .iso)")
endif()
add_test(NAME disc-inspect.original-discs COMMAND Python3::Interpreter "${disc_test}"
    $<TARGET_FILE:disc-inspect> "${disc1}" "${disc2}")
foreach(test disc_case movie_timing mohawk_interviews mohawk_scenes cue_midi)
    add_executable(test-${test} "test_${test}.cpp")
    target_link_libraries(test-${test} PRIVATE cue_runtime)
    add_dependencies(test-${test} cue-play)
endforeach()
add_test(NAME cue-play.disc-case COMMAND test-disc_case "${disc1}" "${disc2}" "${CMAKE_CURRENT_SOURCE_DIR}/reply_routes.txt")
add_test(NAME cue-play.movie-timing COMMAND test-movie_timing "${disc1}" "${disc2}")
add_test(NAME mohawk.interviews COMMAND test-mohawk_interviews "${disc1}")
add_test(NAME mohawk.courtroom COMMAND test-mohawk_interviews "${disc2}")
add_test(NAME mohawk.trial-opening COMMAND test-mohawk_scenes "${disc1}" "${disc2}")
add_test(NAME cue-play.midi COMMAND test-cue_midi "${disc1}" "${disc2}")

add_test(NAME cue-play.story-player COMMAND test-story-player "${disc1}" "${CMAKE_BINARY_DIR}/story-test")
add_test(NAME cue-play.reply-screens COMMAND test-story-player "${disc1}" "${CMAKE_BINARY_DIR}/reply-test"
    --test-replies "${disc2}" "${CMAKE_CURRENT_SOURCE_DIR}/reply_routes.txt")
add_test(NAME cue-play.disc-paths COMMAND test-story-player "${disc1}" "${CMAKE_BINARY_DIR}/disc-paths-test"
    --test-discs "${disc2}")
add_test(NAME cue-play.layouts COMMAND test-story-player "${disc1}" "${CMAKE_BINARY_DIR}/layout-test"
    --test-layouts "${disc2}")
add_test(NAME cue-play.ultrawide-replies COMMAND test-story-player "${disc1}" "${CMAKE_BINARY_DIR}/wide-reply-test"
    --test-replies "${disc2}" "${CMAKE_CURRENT_SOURCE_DIR}/reply_routes.txt" --ultrawide)
set_tests_properties(cue-play.story-player cue-play.reply-screens cue-play.disc-paths cue-play.layouts
    cue-play.ultrawide-replies PROPERTIES
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;SDL_RENDER_DRIVER=software")

set(player_test "${CMAKE_CURRENT_SOURCE_DIR}/test_cue_play.py")
foreach(scenario tape office paired closing-news scene-edges)
    add_test(NAME cue-play.${scenario} COMMAND Python3::Interpreter "${player_test}"
        $<TARGET_FILE:cue-play> "${disc1}" "${disc2}" "${scenario}")
endforeach()
add_test(NAME cue-play.checkpoint COMMAND Python3::Interpreter "${player_test}"
    $<TARGET_FILE:cue-play> "${disc1}" "${disc2}" checkpoint $<TARGET_FILE:disc-inspect>)
