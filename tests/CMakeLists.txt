include(FetchContent)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(googletest)

add_executable(mf_tests
    test_main.cpp
    TestMedia.h TestMedia.cpp
    test_time.cpp
    test_undo.cpp
    test_project_store.cpp
    test_session_autosave.cpp
    test_settings.cpp
    test_media.cpp
    test_relink.cpp
    test_mainwindow.cpp
    test_timeline.cpp
    test_decoders.cpp
    test_playback.cpp
    test_animation.cpp
    test_speed.cpp
    test_effects.cpp
    test_compositing.cpp
    test_beats.cpp
    test_templates.cpp
    test_export.cpp
    test_audio.cpp
    test_graphics.cpp
    test_ai.cpp
    test_soak.cpp
    test_crash.cpp
    test_perf.cpp
    test_ramp_fx.cpp
    test_paths.cpp
    test_template_builder.cpp
    test_ai_text.cpp
    test_moments.cpp
    test_smart_clips.cpp
    test_speech_text.cpp
    test_beats_dynamic.cpp
    test_faces.cpp
    test_portrait.cpp
    test_reframe.cpp
    test_lens_blur.cpp
    test_people_matte.cpp
    test_translation.cpp
    test_auto_edit.cpp
)
target_include_directories(mf_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/ai)
target_link_libraries(mf_tests PRIVATE mf_ui mf_effects mf_automation mf_export mf_ffmpeg Qt6::Test GTest::gtest)
target_compile_definitions(mf_tests PRIVATE
    MF_TEST_FFMPEG_EXE="${MF_FFMPEG_EXE}"
    MF_TEST_MEDIA_DIR="${CMAKE_BINARY_DIR}/test-media"
    MF_TEST_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
# Tests reuse the Qt runtime deployed next to MotionForge.exe.
add_dependencies(mf_tests MotionForge)

# Headless Qt platform plugin for tests.
get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qtroot "${_qmake}" DIRECTORY)
add_custom_command(TARGET mf_tests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/platforms"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_qtroot}/../plugins/platforms/qoffscreen.dll"
            "${CMAKE_BINARY_DIR}/bin/platforms/"
    VERBATIM)

add_test(NAME mf_tests COMMAND mf_tests WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set_tests_properties(mf_tests PROPERTIES TIMEOUT 600)
if(TARGET MotionForgeAI)
    add_dependencies(mf_tests MotionForgeAI)
endif()
