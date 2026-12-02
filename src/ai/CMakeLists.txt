# Optional AI plugin (MotionForgeAI.dll). Built only when whisper.cpp and
# ONNX Runtime are found; the app itself never links them and runs without
# the plugin.
set(MF_WHISPER_ROOT "D:/devtools/whisper-1.9.5" CACHE PATH "whisper.cpp build (include, lib, bin)")
set(MF_ONNXRUNTIME_ROOT "D:/devtools/onnxruntime-1.31.1" CACHE PATH "ONNX Runtime package (include, lib, bin)")

if(NOT EXISTS "${MF_WHISPER_ROOT}/include/whisper.h" OR NOT EXISTS "${MF_ONNXRUNTIME_ROOT}/include/onnxruntime_cxx_api.h")
    message(STATUS "AI plugin: whisper.cpp or ONNX Runtime not found, MotionForgeAI.dll is not built (the app works without it)")
    return()
endif()

add_library(MotionForgeAI SHARED AiPluginApi.h AiPlugin.cpp)
target_include_directories(MotionForgeAI SYSTEM PRIVATE "${MF_WHISPER_ROOT}/include" "${MF_ONNXRUNTIME_ROOT}/include")
target_link_libraries(MotionForgeAI PRIVATE
    "${MF_WHISPER_ROOT}/lib/whisper.lib"
    "${MF_ONNXRUNTIME_ROOT}/lib/onnxruntime.lib")

# The plugin's own dependencies go next to it (and the exe).
file(GLOB _ai_dlls "${MF_WHISPER_ROOT}/bin/*.dll" "${MF_ONNXRUNTIME_ROOT}/bin/*.dll")
list(FILTER _ai_dlls EXCLUDE REGEX "parakeet") # whisper.cpp extra, not used
foreach(_dll IN LISTS _ai_dlls)
    add_custom_command(TARGET MotionForgeAI POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_dll}" "$<TARGET_FILE_DIR:MotionForgeAI>"
        VERBATIM)
endforeach()
set(MF_HAVE_AI_PLUGIN ON PARENT_SCOPE)
