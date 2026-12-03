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

/* Version 2 adds generate() (translation) and synthesize() (text to speech).
 * Version 3 adds chat() (a small language model: the editing "brain").
 * The struct only grows at the end: check version before using newer fields. */
#define MF_AI_API_VERSION 5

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
typedef void (*MfAiAudioFn)(const float* samples, int count, void* user);
typedef void (*MfAiTensorFn)(const char* name, const float* data, int count, void* user);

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

    /* ---- version 2 ---- */
    /* Sequence to sequence (translation): encoder.onnx + decoder.onnx in
     * modelDir (M2M-100 export: decoder with step and key/value cache).
     * Greedy decoding from startToken; forcedToken (>= 0) is the first output
     * (the target language); stops at eosToken. outIds receives at most maxOut
     * ids (forced token and eos not included), count in *outCount. */
    int (*generate)(const char* modelDir, const long long* ids, int count, long long startToken, long long forcedToken,
                    long long eosToken, int maxOut, long long* outIds, int* outCount, int threads,
                    const volatile int* cancel, char* err, int errLen);

    /* Text to speech (VITS ONNX: inputs "input", "input_lengths", "scales").
     * ids: the voice's letter ids. noise / length / noiseW: model scales
     * (length > 1 speaks slower). onAudio receives the samples (mono float,
     * the voice's sample rate). */
    int (*synthesize)(const char* modelPath, const long long* ids, int count, float noise, float length, float noiseW,
                      MfAiAudioFn onAudio, void* user, int threads, char* err, int errLen);

    /* Frees every cached model (they take 0.2-2 GB). The next call loads
     * its model again. Waits for calls in progress. */
    void (*release)(void);

    /* Runs an ONNX model with one input and one output (e.g. the CLIP image or
     * text encoder). dtype: 0 = float input, 1 = int64 input. dims: input
     * shape. out receives up to outLen floats of the first output; the total
     * count is written to *outCount. */
    int (*runModel)(const char* modelPath, int dtype, const void* data, const long long* dims, int ndims, float* out,
                    int outLen, int* outCount, int threads, char* err, int errLen);

    /* Like runModel (float input), but every output is handed to onOutput
     * (name, data, element count), e.g. the face detector's 12 outputs. */
    int (*runModelOutputs)(const char* modelPath, const float* data, const long long* dims, int ndims,
                           MfAiTensorFn onOutput, void* user, int threads, char* err, int errLen);

    /* ---- version 3 ---- */
    /* A small language model (llama.cpp, GGUF file) answers one request.
     * system: how to answer; user: the request. grammar: GBNF the answer
     * must follow (e.g. a JSON shape), or NULL. The answer (UTF-8) goes to
     * out, at most outLen - 1 bytes. maxTokens <= 0 only gets ready: loads
     * the model and reads `system` (kept for the next requests with the same
     * instructions, which then start at once). NULL when the plugin was built without a
     * language model engine. */
    int (*chat)(const char* modelPath, const char* system, const char* user, const char* grammar, int maxTokens,
                char* out, int outLen, int threads, const volatile int* cancel, char* err, int errLen);

    /* ---- version 4 ---- */
    /* A model (ONNX) with several float inputs: names (NULL, or a NULL
     * entry = the model's own input of that position), data, shapes. Every
     * output goes to onOutput in the model's order. */
    int (*runModelInputs)(const char* modelPath, int nInputs, const char* const* names, const float* const* data,
                          const long long* const* dims, const int* ndims, MfAiTensorFn onOutput, void* user, int threads,
                          char* err, int errLen);

    /* ---- version 5 ---- */
    /* A folder (UTF-8) where chat() keeps the instructions it has read, so
     * they load in about a second the next time; NULL or "" = not kept. */
    void (*setChatStateDir)(const char* dir);
} MfAiApi;

typedef const MfAiApi* (*MfAiApiFn)(void);
MF_AI_EXPORT const MfAiApi* mf_ai_api(void);

#ifdef __cplusplus
}
#endif
