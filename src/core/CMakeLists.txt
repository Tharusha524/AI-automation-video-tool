add_library(mf_core STATIC
    Flicks.h Flicks.cpp
    Animation.h Animation.cpp
    LayerContent.h LayerContent.cpp
    UndoStack.h UndoStack.cpp
    MediaItem.h MediaItem.cpp
    Project.h Project.cpp
    ProjectCommands.h ProjectCommands.cpp
    Timeline.h Timeline.cpp
    TimelineCommands.h TimelineCommands.cpp
    MotionPresets.h MotionPresets.cpp
    AudioGain.h AudioGain.cpp
    SpeedRamp.h SpeedRamp.cpp
    TextTokenizers.h TextTokenizers.cpp
    SpeechText.h SpeechText.cpp
    MotionPath.h MotionPath.cpp
    Particles.h Particles.cpp
    Subtitles.h Subtitles.cpp
    AppPaths.h AppPaths.cpp
    AppSettings.h AppSettings.cpp
    Logger.h Logger.cpp
    CrashHandler.h CrashHandler.cpp
)
target_include_directories(mf_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mf_core PUBLIC Qt6::Core)
if(WIN32)
    target_link_libraries(mf_core PRIVATE dbghelp)
endif()
