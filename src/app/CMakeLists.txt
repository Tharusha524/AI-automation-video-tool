add_library(mf_ui STATIC
    Theme.h Theme.cpp
    MediaListModel.h MediaListModel.cpp
    MediaLibraryPanel.h MediaLibraryPanel.cpp
    InspectorPanel.h InspectorPanel.cpp
    ViewerPanel.h ViewerPanel.cpp
    HomePage.h HomePage.cpp
    NewProjectDialog.h NewProjectDialog.cpp
    SystemMonitor.h SystemMonitor.cpp
    SettingsDialog.h SettingsDialog.cpp
    MainWindow.h MainWindow.cpp
    TimelineWidget.h TimelineWidget.cpp
    TimelinePanel.h TimelinePanel.cpp
    MonitorPanel.h MonitorPanel.cpp
    ClipInspector.h ClipInspector.cpp ClipInspectorFx.cpp
    TemplateWizard.h TemplateWizard.cpp
    ExportDialog.h ExportDialog.cpp
    RenderQueuePanel.h RenderQueuePanel.cpp
    LogoRevealStudio.h LogoRevealStudio.cpp
    AiService.h AiService.cpp
    AiDialogs.h AiDialogs.cpp
    ${CMAKE_SOURCE_DIR}/resources/about.qrc
    ${CMAKE_SOURCE_DIR}/resources/tts.qrc
    LayerOps.h LayerOps.cpp
    PathEditing.h PathEditing.cpp
    SaveTemplateDialog.h SaveTemplateDialog.cpp
    VideoMatte.h VideoMatte.cpp
    PortraitAnimator.h PortraitAnimator.cpp
    LensFocus.h LensFocus.cpp
    FaceMarkDialog.h FaceMarkDialog.cpp
    SelfTest.h SelfTest.cpp
    AutoEditDialog.h AutoEditDialog.cpp
    ChangeItPanel.h ChangeItPanel.cpp
    AutoEditShow.h AutoEditShow.cpp
    EffectsPanel.h EffectsPanel.cpp
    KeyframeEditor.h KeyframeEditor.cpp
)
target_include_directories(mf_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_SOURCE_DIR}/src/ai)
target_link_libraries(mf_ui PUBLIC mf_core mf_project mf_media mf_playback mf_effects mf_automation mf_export Qt6::Widgets Qt6::Gui Qt6::Concurrent)
if(WIN32)
    target_link_libraries(mf_ui PUBLIC psapi dwmapi)
endif()

add_executable(MotionForge WIN32 main.cpp ${CMAKE_SOURCE_DIR}/resources/motionforge.rc)
target_link_libraries(MotionForge PRIVATE mf_ui)

# Copy the Qt runtime (DLLs + plugins) next to the executable so it runs from
# the build folder. Tests live in the same folder and reuse it.
get_target_property(_qmake Qt6::qmake IMPORTED_LOCATION)
get_filename_component(_qtbin "${_qmake}" DIRECTORY)
find_program(MF_WINDEPLOYQT windeployqt HINTS "${_qtbin}" REQUIRED)
add_custom_command(TARGET MotionForge POST_BUILD
    COMMAND "${MF_WINDEPLOYQT}" --no-translations --no-compiler-runtime --no-system-d3d-compiler
            --no-quick-import --release --verbose 0 "$<TARGET_FILE:MotionForge>"
    COMMENT "Deploying Qt runtime next to MotionForge.exe"
    VERBATIM)
if(TARGET MotionForgeAI)
    add_dependencies(MotionForge MotionForgeAI) # optional plugin, loaded at run time
endif()
