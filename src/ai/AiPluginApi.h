#pragma once
/* MotionForge optional AI plugin: C interface.
 *
 * The plugin (MotionForgeAI.dll) is loaded at run time with QLibrary; the app
 * never links whisper.cpp or ONNX Runtime itself. Without the DLL the app runs
 * normally and the AI commands explain that the plugin is missing.
 *
 * Plain C types only (stable across compilers / CRT versions). All strings
 * are UTF-8. Functions are thread-safe; each call is self-contained (models
 * may be cached inside the plugin). Return 0 on success, otherwise an error
 * message is written to err. */

#ifdef __cplusplus
extern "C" {
#endif

#define MF_AI_API_VERSION 1

#if defined(_WIN32) && defined(MF_AI_BUILDING)
#define MF_AI_EXPORT __declspec(dllexport)
#else
#define MF_AI_EXPORT
#endif

typedef struct MfAiSegment {
    double start; /* seconds from the start of the audio */
    double end;
    const char* text;
} MfAiSegment;

typedef void (*MfAiSegmentFn)(const MfAiSegment* segment, void* user);
typedef void (*MfAiProgressFn)(int percent, void* user);

typedef struct MfAiApi {
    int version; /* MF_AI_API_VERSION */
    /* Library versions, e.g. "whisper.cpp 1.9.5 · ONNX Runtime 1.31.1". */
    const char* (*info)(void);

    /* Speech to text (Whisper, ggml model file). samples: 16 kHz mono float.
     * language: "auto" or an ISO code ("en", "si"...). maxChars: maximum
     * characters per segment (0 = whisper's default), for subtitle lines.
     * detected: receives the language code (may be NULL). cancel: set to
     * non-zero to stop early (returns an error "cancelled"). */
    int (*transcribe)(const char* modelPath, const float* samples, int count, const char* language, int threads,
                      int maxChars, MfAiSegmentFn onSegment, MfAiProgressFn onProgress, void* user,
                      const volatile int* cancel, char* detected, int detectedLen, char* err, int errLen);

    /* Foreground matte (background removal, U^2-Net style ONNX model).
     * rgba: 8-bit RGBA rows (stride bytes apart). alphaOut: width*height
     * bytes, 255 = foreground. */
    int (*matte)(const char* modelPath, const unsigned char* rgba, int width, int height, int stride,
                 unsigned char* alphaOut, int threads, char* err, int errLen);
} MfAiApi;

typedef const MfAiApi* (*MfAiApiFn)(void);
MF_AI_EXPORT const MfAiApi* mf_ai_api(void);

#ifdef __cplusplus
}
#endif
