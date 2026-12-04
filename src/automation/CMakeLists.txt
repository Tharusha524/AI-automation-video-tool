add_library(mf_automation STATIC
    TemplateEngine.h TemplateEngine.cpp
    TemplateBuilder.h TemplateBuilder.cpp
    SmartClips.h SmartClips.cpp
    SpeechCuts.h SpeechCuts.cpp
    TalkEdit.h TalkEdit.cpp
    EditWishes.h EditWishes.cpp
    Brain.h Brain.cpp
    Reframe.h Reframe.cpp
    PortraitMotion.h PortraitMotion.cpp
    TranslationPipeline.h TranslationPipeline.cpp
    ${CMAKE_SOURCE_DIR}/resources/templates.qrc
)
target_include_directories(mf_automation PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mf_automation PUBLIC mf_core mf_media mf_playback mf_effects)
