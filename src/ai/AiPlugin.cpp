// MotionForgeAI.dll: Whisper speech-to-text (whisper.cpp) and background
// removal (ONNX Runtime). Optional: the app works without this DLL.

#define MF_AI_BUILDING
#include "AiPluginApi.h"

#include <onnxruntime_cxx_api.h>
#include <whisper.h>
#ifdef MF_HAVE_LLAMA
#include <llama.h>
#endif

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
    static const std::string s = std::string("whisper.cpp 1.9.5 · ONNX Runtime ") + Ort::GetVersionString()
#ifdef MF_HAVE_LLAMA
                                 + " · llama.cpp"
#endif
        ;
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
    // language "detect": only find the language (first 30 s, one encoder
    // pass); detected receives "code|probability", no segments.
    if (language && std::string(language) == "detect") {
        const int n = std::min(count, 16000 * 30);
        if (whisper_pcm_to_mel(g_whisper, samples, n, std::max(1, threads)) != 0) {
            setError(err, errLen, "Whisper could not read the audio.");
            return 1;
        }
        std::vector<float> probs(std::size_t(whisper_lang_max_id()) + 1, 0.f);
        const int id = whisper_lang_auto_detect(g_whisper, 0, std::max(1, threads), probs.data());
        if (id < 0) {
            setError(err, errLen, "Whisper could not find the language.");
            return 1;
        }
        if (detected && detectedLen > 0)
            setError(detected, detectedLen, std::string(whisper_lang_str(id)) + "|" + std::to_string(probs[std::size_t(id)]));
        return 0;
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

// --------------------------------------------------------------- shared ONNX helpers
Ort::Env& ortEnv()
{
    static std::once_flag once;
    static std::unique_ptr<Ort::Env> env;
    std::call_once(once, [] { env = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "MotionForgeAI.v2"); });
    return *env;
}

std::unique_ptr<Ort::Session> openSession(const std::string& path, int threads)
{
    Ort::SessionOptions so;
    so.SetIntraOpNumThreads(std::max(1, threads));
    so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
#ifdef _WIN32
    return std::make_unique<Ort::Session>(ortEnv(), widen(path.c_str()).c_str(), so);
#else
    return std::make_unique<Ort::Session>(ortEnv(), path.c_str(), so);
#endif
}

// --------------------------------------------------------------- translation
std::mutex g_mtMutex;
std::string g_mtDir;
std::unique_ptr<Ort::Session> g_mtEncoder, g_mtDecoder;

int generate(const char* modelDir, const long long* ids, int count, long long startToken, long long forcedToken,
             long long eosToken, int maxOut, long long* outIds, int* outCount, int threads, const volatile int* cancel,
             char* err, int errLen)
{
    try {
        std::lock_guard lk(g_mtMutex);
        if (outCount)
            *outCount = 0;
        if (count <= 0 || maxOut <= 0)
            return 0;
        std::string dir = modelDir;
        if (!dir.empty() && dir.back() != '/' && dir.back() != '\\')
            dir += '/';
        if (!g_mtEncoder || g_mtDir != dir) {
            g_mtEncoder.reset();
            g_mtDecoder.reset();
            g_mtEncoder = openSession(dir + "encoder.onnx", threads);
            g_mtDecoder = openSession(dir + "decoder.onnx", threads);
            g_mtDir = dir;
        }
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        std::vector<int64_t> input(ids, ids + count), mask(size_t(count), 1);
        const int64_t inDims[2] = {1, count};
        Ort::Value encIn[2] = {Ort::Value::CreateTensor<int64_t>(mem, input.data(), input.size(), inDims, 2),
                               Ort::Value::CreateTensor<int64_t>(mem, mask.data(), mask.size(), inDims, 2)};
        const char* encInNames[] = {"input_ids", "attention_mask"};
        const char* encOutNames[] = {"cross_k", "cross_v"};
        auto cross = g_mtEncoder->Run(Ort::RunOptions{nullptr}, encInNames, encIn, 2, encOutNames, 2);

        // Empty key/value cache shaped like the cross attention ones, time = 0.
        auto shape = cross[0].GetTensorTypeAndShapeInfo().GetShape(); // [layers, b, heads, s, dim]
        shape[3] = 0;
        float dummy = 0;
        Ort::Value pastK = Ort::Value::CreateTensor<float>(mem, &dummy, 0, shape.data(), shape.size());
        Ort::Value pastV = Ort::Value::CreateTensor<float>(mem, &dummy, 0, shape.data(), shape.size());

        const char* decInNames[] = {"tokens", "step", "cross_k", "cross_v", "source_mask", "past_k", "past_v"};
        const char* decOutNames[] = {"logits", "new_k", "new_v"};
        int64_t token = startToken, step = 0;
        const int64_t tokDims[2] = {1, 1}, stepDims[1] = {1};
        int n = 0;
        for (int i = 0; i < maxOut + 1; ++i, ++step) {
            if (cancel && *cancel) {
                setError(err, errLen, "cancelled");
                return 1;
            }
            Ort::Value in[7] = {Ort::Value::CreateTensor<int64_t>(mem, &token, 1, tokDims, 2),
                                Ort::Value::CreateTensor<int64_t>(mem, &step, 1, stepDims, 1),
                                std::move(cross[0]),
                                std::move(cross[1]),
                                Ort::Value::CreateTensor<int64_t>(mem, mask.data(), mask.size(), inDims, 2),
                                std::move(pastK),
                                std::move(pastV)};
            auto out = g_mtDecoder->Run(Ort::RunOptions{nullptr}, decInNames, in, 7, decOutNames, 3);
            cross[0] = std::move(in[2]); // reused every step
            cross[1] = std::move(in[3]);
            pastK = std::move(out[1]);
            pastV = std::move(out[2]);
            int64_t next;
            if (i == 0 && forcedToken >= 0) {
                next = forcedToken;
            } else {
                const auto info = out[0].GetTensorTypeAndShapeInfo();
                const int64_t vocab = info.GetShape().back();
                const float* logits = out[0].GetTensorData<float>();
                next = int64_t(std::max_element(logits, logits + vocab) - logits);
            }
            if (next == eosToken)
                break;
            if (!(i == 0 && forcedToken >= 0)) {
                if (n >= maxOut)
                    break;
                outIds[n++] = next;
            }
            token = next;
        }
        if (outCount)
            *outCount = n;
        return 0;
    } catch (const std::exception& e) {
        setError(err, errLen, std::string("Translation failed: ") + e.what());
        return 1;
    }
}

// --------------------------------------------------------------- text to speech
std::mutex g_ttsMutex;
std::string g_ttsPath;
std::unique_ptr<Ort::Session> g_tts;

int synthesize(const char* modelPath, const long long* ids, int count, float noise, float length, float noiseW,
               MfAiAudioFn onAudio, void* user, int threads, char* err, int errLen)
{
    try {
        std::lock_guard lk(g_ttsMutex);
        if (count <= 0)
            return 0;
        if (!g_tts || g_ttsPath != modelPath) {
            g_tts.reset();
            g_tts = openSession(modelPath, threads);
            g_ttsPath = modelPath;
        }
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        std::vector<int64_t> input(ids, ids + count);
        int64_t len = count;
        float scales[3] = {noise, length, noiseW};
        const int64_t inDims[2] = {1, count}, lenDims[1] = {1}, scaleDims[1] = {3};
        Ort::Value in[3] = {Ort::Value::CreateTensor<int64_t>(mem, input.data(), input.size(), inDims, 2),
                            Ort::Value::CreateTensor<int64_t>(mem, &len, 1, lenDims, 1),
                            Ort::Value::CreateTensor<float>(mem, scales, 3, scaleDims, 1)};
        const char* inNames[] = {"input", "input_lengths", "scales"};
        const char* outNames[] = {"output"};
        auto out = g_tts->Run(Ort::RunOptions{nullptr}, inNames, in, 3, outNames, 1);
        const size_t n = out[0].GetTensorTypeAndShapeInfo().GetElementCount();
        if (onAudio)
            onAudio(out[0].GetTensorData<float>(), int(n), user);
        return 0;
    } catch (const std::exception& e) {
        setError(err, errLen, std::string("Speech synthesis failed: ") + e.what());
        return 1;
    }
}

// --------------------------------------------------------------- generic one-input models
std::mutex g_runMutex;
std::vector<std::pair<std::string, std::unique_ptr<Ort::Session>>> g_runSessions; // a few, most recent last

int runModel(const char* modelPath, int dtype, const void* data, const long long* dims, int ndims, float* out, int outLen,
             int* outCount, int threads, char* err, int errLen)
{
    try {
        std::lock_guard lk(g_runMutex);
        if (outCount)
            *outCount = 0;
        Ort::Session* s = nullptr;
        for (auto& [p, sess] : g_runSessions)
            if (p == modelPath)
                s = sess.get();
        if (!s) {
            if (g_runSessions.size() >= 3)
                g_runSessions.erase(g_runSessions.begin());
            g_runSessions.emplace_back(modelPath, openSession(modelPath, threads));
            s = g_runSessions.back().second.get();
        }
        std::vector<int64_t> shape(dims, dims + ndims);
        size_t count = 1;
        for (int64_t d : shape)
            count *= size_t(std::max<int64_t>(0, d));
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value input = dtype == 1
                               ? Ort::Value::CreateTensor<int64_t>(mem, static_cast<int64_t*>(const_cast<void*>(data)), count,
                                                                   shape.data(), shape.size())
                               : Ort::Value::CreateTensor<float>(mem, static_cast<float*>(const_cast<void*>(data)), count,
                                                                 shape.data(), shape.size());
        Ort::AllocatorWithDefaultOptions alloc;
        const auto inName = s->GetInputNameAllocated(0, alloc);
        const auto outName = s->GetOutputNameAllocated(0, alloc);
        const char* inNames[] = {inName.get()};
        const char* outNames[] = {outName.get()};
        auto res = s->Run(Ort::RunOptions{nullptr}, inNames, &input, 1, outNames, 1);
        const size_t n = res[0].GetTensorTypeAndShapeInfo().GetElementCount();
        const float* v = res[0].GetTensorData<float>();
        std::copy(v, v + std::min(n, size_t(std::max(0, outLen))), out);
        if (outCount)
            *outCount = int(n);
        return 0;
    } catch (const std::exception& e) {
        setError(err, errLen, std::string("The model could not run: ") + e.what());
        return 1;
    }
}

Ort::Session* runSession(const char* modelPath, int threads)
{
    for (auto& [p, sess] : g_runSessions)
        if (p == modelPath)
            return sess.get();
    if (g_runSessions.size() >= 3)
        g_runSessions.erase(g_runSessions.begin());
    g_runSessions.emplace_back(modelPath, openSession(modelPath, threads));
    return g_runSessions.back().second.get();
}

int runModelOutputs(const char* modelPath, const float* data, const long long* dims, int ndims, MfAiTensorFn onOutput,
                    void* user, int threads, char* err, int errLen)
{
    try {
        std::lock_guard lk(g_runMutex);
        Ort::Session* s = runSession(modelPath, threads);
        std::vector<int64_t> shape(dims, dims + ndims);
        size_t count = 1;
        for (int64_t d : shape)
            count *= size_t(std::max<int64_t>(0, d));
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value input = Ort::Value::CreateTensor<float>(mem, const_cast<float*>(data), count, shape.data(), shape.size());
        Ort::AllocatorWithDefaultOptions alloc;
        const auto inName = s->GetInputNameAllocated(0, alloc);
        std::vector<Ort::AllocatedStringPtr> outNamesOwned;
        std::vector<const char*> outNames;
        for (size_t i = 0; i < s->GetOutputCount(); ++i) {
            outNamesOwned.push_back(s->GetOutputNameAllocated(i, alloc));
            outNames.push_back(outNamesOwned.back().get());
        }
        const char* inNames[] = {inName.get()};
        auto res = s->Run(Ort::RunOptions{nullptr}, inNames, &input, 1, outNames.data(), outNames.size());
        for (size_t i = 0; i < res.size(); ++i)
            if (onOutput)
                onOutput(outNames[i], res[i].GetTensorData<float>(), int(res[i].GetTensorTypeAndShapeInfo().GetElementCount()), user);
        return 0;
    } catch (const std::exception& e) {
        setError(err, errLen, std::string("The model could not run: ") + e.what());
        return 1;
    }
}

// --------------------------------------------------------------- language model
#ifdef MF_HAVE_LLAMA
std::mutex g_llmMutex;
llama_model* g_llm = nullptr;
std::string g_llmPath;

int chat(const char* modelPath, const char* system, const char* user, const char* grammar, int maxTokens, char* out,
         int outLen, int threads, const volatile int* cancel, char* err, int errLen)
{
    std::lock_guard lk(g_llmMutex);
    static const bool once = [] {
        llama_log_set([](ggml_log_level, const char*, void*) {}, nullptr); // quiet
        llama_backend_init();
        return true;
    }();
    (void)once;
    if (!g_llm || g_llmPath != modelPath) {
        if (g_llm)
            llama_model_free(g_llm);
        llama_model_params mp = llama_model_default_params();
        mp.n_gpu_layers = 0;
        g_llm = llama_model_load_from_file(modelPath, mp);
        g_llmPath = g_llm ? modelPath : "";
        if (!g_llm) {
            setError(err, errLen, std::string("Cannot load the language model: ") + modelPath);
            return 1;
        }
    }
    const llama_vocab* vocab = llama_model_get_vocab(g_llm);
    // Chat form of the Qwen models; the answer starts after an empty
    // "thinking" part (no long reasoning: quick, direct answers).
    const std::string prompt = std::string("<|im_start|>system\n") + (system ? system : "") + "<|im_end|>\n<|im_start|>user\n" +
                               (user ? user : "") + "<|im_end|>\n<|im_start|>assistant\n<think>\n\n</think>\n\n";
    const int nPrompt = -llama_tokenize(vocab, prompt.c_str(), int(prompt.size()), nullptr, 0, false, true);
    std::vector<llama_token> tokens(std::size_t(std::max(nPrompt, 1)));
    if (llama_tokenize(vocab, prompt.c_str(), int(prompt.size()), tokens.data(), int(tokens.size()), false, true) < 0) {
        setError(err, errLen, "The request could not be read.");
        return 1;
    }
    maxTokens = std::max(1, maxTokens);
    llama_context_params cp = llama_context_default_params();
    cp.n_ctx = uint32_t(nPrompt + maxTokens + 8);
    cp.n_batch = 512;
    cp.n_ubatch = 512;
    cp.n_threads = std::max(1, threads);
    cp.n_threads_batch = std::max(1, threads);
    cp.no_perf = true;
    llama_context* ctx = llama_init_from_model(g_llm, cp);
    if (!ctx) {
        setError(err, errLen, "The language model could not start (not enough memory?).");
        return 1;
    }
    llama_sampler* smpl = llama_sampler_chain_init(llama_sampler_chain_default_params());
    if (grammar && *grammar) {
        llama_sampler* g = llama_sampler_init_grammar(vocab, grammar, "root");
        if (!g) {
            llama_sampler_free(smpl);
            llama_free(ctx);
            setError(err, errLen, "Invalid answer grammar.");
            return 1;
        }
        llama_sampler_chain_add(smpl, g);
    }
    llama_sampler_chain_add(smpl, llama_sampler_init_greedy()); // the same answer every time
    llama_batch_ext* batch = llama_batch_ext_init(ctx);
    int rc = 0;
    std::string answer;
    auto feed = [&](const llama_token* t, int n, llama_pos at) {
        llama_batch_ext_clear(batch);
        for (int i = 0; i < n; ++i) {
            const int32_t idx = llama_batch_ext_add_token(batch, 0, t[i]);
            const llama_pos pos = at + i;
            llama_batch_ext_set_pos(batch, idx, &pos);
        }
        llama_batch_ext_set_output_logits(batch, n - 1, true);
        return llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch) == 0;
    };
    llama_pos pos = 0;
    for (int i = 0; i < nPrompt && rc == 0; i += 512) {
        const int n = std::min(512, nPrompt - i);
        if (cancel && *cancel)
            rc = 2;
        else if (!feed(tokens.data() + i, n, pos))
            rc = 1;
        pos += n;
    }
    for (int i = 0; i < maxTokens && rc == 0; ++i) {
        if (cancel && *cancel) {
            rc = 2;
            break;
        }
        llama_token t = llama_sampler_sample(smpl, ctx, -1);
        if (llama_vocab_is_eog(vocab, t))
            break;
        char buf[256];
        const int n = llama_token_to_piece(vocab, t, buf, sizeof(buf), 0, false);
        if (n > 0)
            answer.append(buf, std::size_t(n));
        if (!feed(&t, 1, pos++))
            rc = 1;
    }
    llama_batch_ext_free(batch);
    llama_sampler_free(smpl);
    llama_free(ctx);
    if (rc == 2) {
        setError(err, errLen, "cancelled");
        return 2;
    }
    if (rc != 0) {
        setError(err, errLen, "The language model failed.");
        return 1;
    }
    setError(out, outLen, answer);
    return 0;
}
#endif

void release()
{
    {
        std::lock_guard lk(g_whisperMutex);
        if (g_whisper)
            whisper_free(g_whisper);
        g_whisper = nullptr;
        g_whisperPath.clear();
    }
    {
        std::lock_guard lk(g_ortMutex);
        g_session.reset();
        g_sessionPath.clear();
    }
    {
        std::lock_guard lk(g_mtMutex);
        g_mtEncoder.reset();
        g_mtDecoder.reset();
        g_mtDir.clear();
    }
    {
        std::lock_guard lk(g_ttsMutex);
        g_tts.reset();
        g_ttsPath.clear();
    }
    {
        std::lock_guard lk(g_runMutex);
        g_runSessions.clear();
    }
#ifdef MF_HAVE_LLAMA
    {
        std::lock_guard lk(g_llmMutex);
        if (g_llm)
            llama_model_free(g_llm);
        g_llm = nullptr;
        g_llmPath.clear();
    }
#endif
}

const MfAiApi g_api = {MF_AI_API_VERSION, info, transcribe, matte, generate, synthesize, release, runModel, runModelOutputs,
#ifdef MF_HAVE_LLAMA
                       chat
#else
                       nullptr
#endif
};

} // namespace

extern "C" MF_AI_EXPORT const MfAiApi* mf_ai_api(void) { return &g_api; }
