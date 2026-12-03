// The language model ("brain") part of MotionForgeAI.dll, on its own:
// llama.cpp brings its own copy of the ggml headers, which clash with
// whisper.cpp's in one file. Built in only when llama.cpp is found.

#include <llama.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr int kBatch = 64;
std::mutex g_llmMutex;
llama_model* g_llm = nullptr;
std::string g_llmPath;

void setText(char* buf, int len, const std::string& msg)
{
    if (buf && len > 0) {
        const size_t n = std::min(size_t(len - 1), msg.size());
        std::memcpy(buf, msg.data(), n);
        buf[n] = 0;
    }
}

} // namespace

int llmChat(const char* modelPath, const char* system, const char* user, const char* grammar, int maxTokens, char* out,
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
        // Read the file in one straight pass. Memory-mapped, it is read in
        // small random pieces while it runs: minutes on a hard disk.
        mp.load_mode = LLAMA_LOAD_MODE_NONE;
        mp.lazy_mode = LLAMA_LAZY_MODE_OFF;
        g_llm = llama_model_load_from_file(modelPath, mp);
        g_llmPath = g_llm ? modelPath : "";
        if (!g_llm) {
            setText(err, errLen, std::string("Cannot load the language model: ") + modelPath);
            return 1;
        }
    }
    if (maxTokens <= 0)
        return 0; // only load it (done early, while other work goes on)
    const llama_vocab* vocab = llama_model_get_vocab(g_llm);
    // Chat form of the Qwen models; the answer starts after an empty
    // "thinking" part (quick, direct answers).
    const std::string prompt = std::string("<|im_start|>system\n") + (system ? system : "") + "<|im_end|>\n<|im_start|>user\n" +
                               (user ? user : "") + "<|im_end|>\n<|im_start|>assistant\n<think>\n\n</think>\n\n";
    const int nPrompt = -llama_tokenize(vocab, prompt.c_str(), int(prompt.size()), nullptr, 0, false, true);
    std::vector<llama_token> tokens(std::size_t(std::max(nPrompt, 1)));
    if (nPrompt <= 0 || llama_tokenize(vocab, prompt.c_str(), int(prompt.size()), tokens.data(), int(tokens.size()), false, true) < 0) {
        setText(err, errLen, "The request could not be read.");
        return 1;
    }
    llama_context_params cp = llama_context_default_params();
    cp.n_ctx = uint32_t(nPrompt + maxTokens + 8);
    // Small batches: on a laptop CPU, 64 tokens at a time read the request
    // ~18x faster than 512 (measured: 233 tokens in 13.5 s instead of 248 s).
    cp.n_batch = kBatch;
    cp.n_ubatch = kBatch;
    cp.n_threads = std::max(1, threads);
    cp.n_threads_batch = std::max(1, threads);
    cp.no_perf = true;
    llama_context* ctx = llama_init_from_model(g_llm, cp);
    if (!ctx) {
        setText(err, errLen, "The language model could not start (not enough memory?).");
        return 1;
    }
    llama_sampler* smpl = llama_sampler_chain_init(llama_sampler_chain_default_params());
    if (grammar && *grammar) {
        llama_sampler* g = llama_sampler_init_grammar(vocab, grammar, "root");
        if (!g) {
            llama_sampler_free(smpl);
            llama_free(ctx);
            setText(err, errLen, "Invalid answer grammar.");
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
    for (int i = 0; i < nPrompt && rc == 0; i += kBatch) {
        const int n = std::min(kBatch, nPrompt - i);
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
        setText(err, errLen, "cancelled");
        return 2;
    }
    if (rc != 0) {
        setText(err, errLen, "The language model failed.");
        return 1;
    }
    setText(out, outLen, answer);
    return 0;
}

void llmRelease()
{
    std::lock_guard lk(g_llmMutex);
    if (g_llm)
        llama_model_free(g_llm);
    g_llm = nullptr;
    g_llmPath.clear();
}
