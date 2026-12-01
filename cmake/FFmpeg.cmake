# FFmpeg (LGPL, shared build). We link dynamically against the import
# libraries and ship the DLLs next to the executable (LGPL requirement).

set(MF_FFMPEG_ROOT "D:/devtools/ffmpeg/ffmpeg-n8.1-latest-win64-lgpl-shared-8.1"
    CACHE PATH "Root of an LGPL *shared* FFmpeg build (bin/, include/, lib/)")

if(NOT EXISTS "${MF_FFMPEG_ROOT}/include/libavformat/avformat.h")
    message(FATAL_ERROR "FFmpeg not found at MF_FFMPEG_ROOT='${MF_FFMPEG_ROOT}'")
endif()

add_library(mf_ffmpeg INTERFACE)
target_include_directories(mf_ffmpeg SYSTEM INTERFACE "${MF_FFMPEG_ROOT}/include")

set(MF_FFMPEG_LIBS avformat avcodec avutil swscale swresample)
foreach(lib IN LISTS MF_FFMPEG_LIBS)
    target_link_libraries(mf_ffmpeg INTERFACE "${MF_FFMPEG_ROOT}/lib/${lib}.lib")
endforeach()

# Copy only the runtime DLLs we actually use into the output folder.
foreach(lib IN LISTS MF_FFMPEG_LIBS)
    file(GLOB _dll "${MF_FFMPEG_ROOT}/bin/${lib}-*.dll")
    file(COPY ${_dll} DESTINATION "${CMAKE_BINARY_DIR}/bin")
endforeach()

# ffmpeg.exe is used only by the test suite to generate media fixtures.
set(MF_FFMPEG_EXE "${MF_FFMPEG_ROOT}/bin/ffmpeg.exe")
