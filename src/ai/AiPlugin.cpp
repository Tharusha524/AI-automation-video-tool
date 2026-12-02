// MotionForgeAI.dll: Whisper speech-to-text (whisper.cpp) and background
// removal (ONNX Runtime). Optional: the app works without this DLL.

#define MF_AI_BUILDING
#include "AiPluginApi.h"

#include <onnxruntime_cxx_api.h>
#include <whisper.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

void setError(char* err, int len, const std::string& msg)
{
    if (err && len > 0) {
        const size_t n = std::min(size_t(len - 1), msg.size());
        std::memcpy(err, msg.data(), n);
        err[n] = 0;
    }
}

const char* info()
{
    static const std::string s = std::string("whisper.cpp 1.9.5 · ONNX Runtime ") + Ort::GetVersionString();
    return s.c_str();
}

// --------------------------------------------------------------- whisper
// One cached context (loading a model takes ~0.3-2 s).
std::mutex g_whisperMutex;
std::string g_whisperPath;
whisper_context* g_whisper = nullptr;

struct TranscribeState {
    MfAiProgressFn progress;
    void* user;
    const volatile int* cancel;
};

int transcribe(const char* modelPath, const float* samples, int count, const char* language, int threads, int maxChars,
               MfAiSegmentFn onSegment, MfAiProgressFn onProgress, void* user, const volatile int* cancel,
               char* detected, int detectedLen, char* err, int errLen)
{
    std::lock_guard lk(g_whisperMutex); // one transcription at a time (memory)
    if (!g_whisper || g_whisperPath != modelPath) {
        if (g_whisper)
            whisper_free(g_whisper);
        g_whisper = nullptr;
        whisper_context_params cp = whisper_context_default_params();
        cp.use_gpu = false;
        g_whisper = whisper_init_from_file_with_params(modelPath, cp);
        if (!g_whisper) {
            setError(err, errLen, std::string("Cannot load the Whisper model: ") + modelPath);
            return 1;
        }
        g_whisperPath = modelPath;
    }
    whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    p.n_threads = std::max(1, threads);
    p.language = language && *language ? language : "auto";
    p.detect_language = false;
    p.translate = false;
    p.no_context = true;
    p.print_progress = false;
    p.print_realtime = false;
    p.print_special = false;
    p.print_timestamps = false;
    p.suppress_nst = true;
    if (maxChars > 0) {
        p.token_timestamps = true;
        p.max_len = maxChars;
        p.split_on_word = true;
    }
    TranscribeState st{onProgress, user, cancel};
    p.progress_callback = [](whisper_context*, whisper_state*, int progress, void* u) {
        auto* s = static_cast<TranscribeState*>(u);
        if (s->progress)
            s->progress(progress, s->user);
    };
    p.progress_callback_user_data = &st;
    p.abort_callback = [](void* u) { return static_cast<TranscribeState*>(u)->cancel && *static_cast<TranscribeState*>(u)->cancel != 0; };
    p.abort_callback_user_data = &st;
    const int rc = whisper_full(g_whisper, p, samples, count);
    if (cancel && *cancel) {
        setError(err, errLen, "cancelled");
        return 2;
    }
    if (rc != 0) {
        setError(err, errLen, "Whisper failed (code " + std::to_string(rc) + ").");
        return 1;
    }
    if (detected && detectedLen > 0) {
        const char* code = whisper_lang_str(whisper_full_lang_id(g_whisper));
        setError(detected, detectedLen, code ? code : "");
    }
    const int n = whisper_full_n_segments(g_whisper);
    for (int i = 0; i < n; ++i) {
        MfAiSegment s;
        s.start = double(whisper_full_get_segment_t0(g_whisper, i)) / 100.0; // centiseconds
        s.end = double(whisper_full_get_segment_t1(g_whisper, i)) / 100.0;
        s.text = whisper_full_get_segment_text(g_whisper, i);
        if (onSegment)
            onSegment(&s, user);
    }
    return 0;
}

// --------------------------------------------------------------- matte
std::mutex g_ortMutex;
std::unique_ptr<Ort::Env> g_env;
std::unique_ptr<Ort::Session> g_session;
std::string g_sessionPath;

std::wstring widen(const char* utf8)
{
#ifdef _WIN32
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    std::wstring w(size_t(std::max(0, n - 1)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w.data(), n);
    return w;
#else
    return std::wstring(utf8, utf8 + std::strlen(utf8));
#endif
}

float bilinear(const float* img, int w, int h, double x, double y)
{
    x = std::clamp(x, 0.0, double(w - 1));
    y = std::clamp(y, 0.0, double(h - 1));
    const int x0 = int(x), y0 = int(y), x1 = std::min(w - 1, x0 + 1), y1 = std::min(h - 1, y0 + 1);
    const float fx = float(x - x0), fy = float(y - y0);
    const float a = img[y0 * w + x0] + (img[y0 * w + x1] - img[y0 * w + x0]) * fx;
    const float b = img[y1 * w + x0] + (img[y1 * w + x1] - img[y1 * w + x0]) * fx;
    return a + (b - a) * fy;
}

int matte(const char* modelPath, const unsigned char* rgba, int width, int height, int stride, unsigned char* alphaOut,
          int threads, char* err, int errLen)
{
    try {
        std::lock_guard lk(g_ortMutex);
        if (!g_env)
            g_env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "MotionForgeAI");
        if (!g_session || g_sessionPath != modelPath) {
            Ort::SessionOptions so;
            so.SetIntraOpNumThreads(std::max(1, threads));
            so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef _WIN32
            g_session = std::make_unique<Ort::Session>(*g_env, widen(modelPath).c_str(), so);
#else
            g_session = std::make_unique<Ort::Session>(*g_env, modelPath, so);
#endif
            g_sessionPath = modelPath;
        }
        Ort::Session& s = *g_session;
        // Input size from the model (U^2-Net: 320x320), NCHW.
        const auto shape = s.GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
        const int H = shape.size() == 4 && shape[2] > 0 ? int(shape[2]) : 320;
        const int W = shape.size() == 4 && shape[3] > 0 ? int(shape[3]) : 320;
        // Resize (bilinear), scale by the image maximum, ImageNet normalisation.
        std::vector<float> chan[3];
        for (auto& c : chan)
            c.resize(size_t(width) * height);
        float maxv = 1e-6f;
        for (int y = 0; y < height; ++y) {
            const unsigned char* row = rgba + size_t(y) * stride;
            for (int x = 0; x < width; ++x)
                for (int k = 0; k < 3; ++k) {
                    const float v = row[4 * x + k] / 255.0f;
                    chan[k][size_t(y) * width + x] = v;
                    maxv = std::max(maxv, v);
                }
        }
        const float mean[3] = {0.485f, 0.456f, 0.406f}, stdv[3] = {0.229f, 0.224f, 0.225f};
        std::vector<float> input(size_t(3) * W * H);
        for (int k = 0; k < 3; ++k)
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const float v = bilinear(chan[k].data(), width, height, (x + 0.5) * width / W - 0.5,
                                             (y + 0.5) * height / H - 0.5);
                    input[size_t(k) * W * H + size_t(y) * W + x] = (v / maxv - mean[k]) / stdv[k];
                }
        const int64_t dims[4] = {1, 3, H, W};
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value tensor = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), dims, 4);
        Ort::AllocatorWithDefaultOptions alloc;
        const auto inName = s.GetInputNameAllocated(0, alloc);
        const auto outName = s.GetOutputNameAllocated(0, alloc);
        const char* inNames[] = {inName.get()};
        const char* outNames[] = {outName.get()};
        auto out = s.Run(Ort::RunOptions{nullptr}, inNames, &tensor, 1, outNames, 1);
        const float* pred = out[0].GetTensorData<float>();
        const size_t n = size_t(W) * H;
        const auto [mi, ma] = std::minmax_element(pred, pred + n);
        const float lo = *mi, range = std::max(1e-6f, *ma - *mi);
        std::vector<float> mask(n);
        for (size_t i = 0; i < n; ++i)
            mask[i] = (pred[i] - lo) / range;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const float v = bilinear(mask.data(), W, H, (x + 0.5) * W / width - 0.5, (y + 0.5) * H / height - 0.5);
                alphaOut[size_t(y) * width + x] = (unsigned char)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f);
            }
        return 0;
    } catch (const std::exception& e) {
        setError(err, errLen, std::string("Background removal failed: ") + e.what());
        return 1;
    }
}

const MfAiApi g_api = {MF_AI_API_VERSION, info, transcribe, matte};

} // namespace

extern "C" MF_AI_EXPORT const MfAiApi* mf_ai_api(void) { return &g_api; }
