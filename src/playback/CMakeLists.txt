add_library(mf_playback STATIC
    RenderContext.h RenderContext.cpp
    Layers.h Layers.cpp
    Compositor.h Compositor.cpp
    AudioMixer.h AudioMixer.cpp
    AudioOutput.h AudioOutput.cpp
    PlaybackEngine.h PlaybackEngine.cpp
)
target_include_directories(mf_playback PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mf_playback PUBLIC mf_core mf_media mf_effects Qt6::Gui PRIVATE mf_miniaudio)
