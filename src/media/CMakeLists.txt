add_library(mf_media STATIC
    FFmpegUtil.h
    MediaProbe.h MediaProbe.cpp
    Thumbnailer.h Thumbnailer.cpp
    ThumbnailCache.h ThumbnailCache.cpp
    MediaImporter.h MediaImporter.cpp
    VideoDecoder.h VideoDecoder.cpp
    AudioDecoder.h AudioDecoder.cpp
    Waveform.h Waveform.cpp
    Proxy.h Proxy.cpp
    BeatDetector.h BeatDetector.cpp
    AudioAnalysis.h AudioAnalysis.cpp
    SceneDetect.h SceneDetect.cpp
    ClipAnalysis.h ClipAnalysis.cpp
)
target_include_directories(mf_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mf_media PUBLIC mf_core Qt6::Gui Qt6::Svg Qt6::Concurrent PRIVATE mf_ffmpeg)
