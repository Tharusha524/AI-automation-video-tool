add_library(mf_export STATIC
    Encoders.h Encoders.cpp
    CodecSession.h CodecSession.cpp
    FrameWriter.h FrameWriter.cpp
    Exporter.h Exporter.cpp
    RenderQueue.h RenderQueue.cpp
)
target_include_directories(mf_export PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mf_export PUBLIC mf_core mf_media mf_playback Qt6::Gui PRIVATE mf_ffmpeg)
