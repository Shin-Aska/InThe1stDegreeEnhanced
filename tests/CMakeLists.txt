# SPDX-License-Identifier: GPL-3.0-only
set(disc_test "${CMAKE_CURRENT_SOURCE_DIR}/test_disc_inspect.py")
add_test(NAME disc-inspect.synthetic COMMAND Python3::Interpreter "${disc_test}" $<TARGET_FILE:disc-inspect>)
add_test(NAME cue-play.startup COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/test_startup.py"
    $<TARGET_FILE:cue-play> "${icons}")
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
set_tests_properties(cue-play.view-settings PROPERTIES
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;SDL_RENDER_DRIVER=software")

set(DISC_INSPECT_CUE_DIR "" CACHE PATH "Directory containing the two original CUE sheets")
if(NOT DISC_INSPECT_CUE_DIR)
    return()
endif()

set(disc1 "${DISC_INSPECT_CUE_DIR}/1STDEGREE1.cue")
set(disc2 "${DISC_INSPECT_CUE_DIR}/1STDEGREE2.cue")
add_test(NAME disc-inspect.original-discs COMMAND Python3::Interpreter "${disc_test}"
    $<TARGET_FILE:disc-inspect> "${DISC_INSPECT_CUE_DIR}")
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
add_test(NAME cue-play.disc-paths COMMAND test-story-player "${disc1}" "${CMAKE_BINARY_DIR}/disc-paths-test"
    --test-discs "${disc2}")
set_tests_properties(cue-play.story-player cue-play.disc-paths PROPERTIES
    ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy;SDL_RENDER_DRIVER=software")

set(player_test "${CMAKE_CURRENT_SOURCE_DIR}/test_cue_play.py")
add_test(NAME cue-play.tape COMMAND Python3::Interpreter "${player_test}" $<TARGET_FILE:cue-play> "${DISC_INSPECT_CUE_DIR}")
foreach(scenario office paired closing-news scene-edges)
    add_test(NAME cue-play.${scenario} COMMAND Python3::Interpreter "${player_test}"
        $<TARGET_FILE:cue-play> "${DISC_INSPECT_CUE_DIR}" "${scenario}")
endforeach()
add_test(NAME cue-play.checkpoint COMMAND Python3::Interpreter "${player_test}"
    $<TARGET_FILE:cue-play> "${DISC_INSPECT_CUE_DIR}" checkpoint $<TARGET_FILE:disc-inspect>)
