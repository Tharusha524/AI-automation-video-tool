// The language model ("brain") part of MotionForgeAI.dll, on its own:
// llama.cpp brings its own copy of the ggml headers, which clash with
// whisper.cpp's in one file. Built in only when llama.cpp is found.

#include <chrono>
#include <filesystem>
#include <functional>
#include <cstdio>
#include <cstdlib>
#include <llama.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {

// Small batches: on a laptop CPU, 64 tokens at a time read the request
// ~18x faster than 512 (measured: 233 tokens in 13.5 s instead of 248 s).
constexpr int kBatch = 64;

std::mutex g_llmMutex;
llama_model* g_llm = nullptr;
std::string g_llmPath;
// One context, kept between requests, so the instructions (the "system"
// part, the same every time) are read once: the model's state after them
// is saved and put back for the next request with the same instructions.
llama_context* g_ctx = nullptr;
uint32_t g_ctxSize = 0;
struct Saved {
    int tokens = 0;
    std::vector<uint8_t> state;
    uint64_t used = 0;
};
std::map<std::string, Saved> g_saved; // by the instructions' text
uint64_t g_use = 0;
// Also kept on disk (when a folder is given): the next time the program
// starts, the instructions are loaded in about a second instead of read again.
std::string g_stateDir;

std::filesystem::path utf8Path(const std::string& s)
{
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

// The file for these instructions with this model and this build of the engine.
std::filesystem::path stateFile(const std::string& head)
{
    if (g_stateDir.empty())
        return {};
    std::error_code ec;
    const auto size = std::filesystem::file_size(utf8Path(g_llmPath), ec);
    const size_t key = std::hash<std::string>{}(g_llmPath + "|" + std::to_string(ec ? 0 : size) + "|" __DATE__ " " __TIME__ "|" + head);
    char name[64];
    std::snprintf(name, sizeof(name), "llm-%016llx.state", static_cast<unsigned long long>(key));
    return utf8Path(g_stateDir) / name;
}

bool readState(const std::filesystem::path& f, int tokens, std::vector<uint8_t>& state)
{
    std::FILE* in = f.empty() ? nullptr : _wfopen(f.c_str(), L"rb");
    if (!in)
        return false;
    char magic[4] = {};
    int32_t n = 0;
    bool ok = std::fread(magic, 1, 4, in) == 4 && std::memcmp(magic, "MFLS", 4) == 0 && std::fread(&n, 4, 1, in) == 1 &&
              n == tokens;
    if (ok) {
        std::error_code ec;
        const auto size = std::filesystem::file_size(f, ec);
        ok = !ec && size > 8;
        if (ok) {
            state.resize(size_t(size - 8));
            ok = std::fread(state.data(), 1, state.size(), in) == state.size();
        }
    }
    std::fclose(in);
    return ok;
}

void writeState(const std::filesystem::path& f, int tokens, const std::vector<uint8_t>& state)
{
    if (f.empty())
        return;
    std::error_code ec;
    std::filesystem::create_directories(f.parent_path(), ec);
    std::filesystem::path tmp = f;
    tmp += L".tmp";
    std::FILE* out = _wfopen(tmp.c_str(), L"wb");
    if (!out)
        return;
    const int32_t n = tokens;
    const bool ok = std::fwrite("MFLS", 1, 4, out) == 4 && std::fwrite(&n, 4, 1, out) == 1 &&
                    std::fwrite(state.data(), 1, state.size(), out) == state.size();
    std::fclose(out);
    if (!ok) {
        std::filesystem::remove(tmp, ec);
        return;
    }
    std::filesystem::rename(tmp, f, ec);
    // Keep the 4 most recent (about 70 MB each).
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> all;
    for (const auto& e : std::filesystem::directory_iterator(f.parent_path(), ec))
        if (e.path().extension() == L".state")
            all.push_back({e.last_write_time(ec), e.path()});
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = 4; i < all.size(); ++i)
        std::filesystem::remove(all[i].second, ec);
}

void setText(char* buf, int len, const std::string& msg)
{
    if (buf && len > 0) {
        const size_t n = std::min(size_t(len - 1), msg.size());
        std::memcpy(buf, msg.data(), n);
        buf[n] = 0;
    }
}

void freeContext()
{
    if (g_ctx)
        llama_free(g_ctx);
    g_ctx = nullptr;
    g_ctxSize = 0;
    g_saved.clear();
}

std::vector<llama_token> tokenize(const llama_vocab* vocab, const std::string& text)
{
    const int n = -llama_tokenize(vocab, text.c_str(), int(text.size()), nullptr, 0, false, true);
    if (n <= 0)
        return {};
    std::vector<llama_token> t(static_cast<std::size_t>(n));
    if (llama_tokenize(vocab, text.c_str(), int(text.size()), t.data(), n, false, true) < 0)
        return {};
    return t;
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
        freeContext();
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
    // maxTokens <= 0: only get ready (done early, while other work goes on):
    // load the model and, when given, read the instructions.
    const bool prepareOnly = maxTokens <= 0;
    if (prepareOnly && (!system || !*system))
        return 0;
    maxTokens = std::max(0, maxTokens);
    const llama_vocab* vocab = llama_model_get_vocab(g_llm);
    // Chat form of the Qwen models; the answer starts after an empty
    // "thinking" part (quick, direct answers).
    const std::string head = std::string("<|im_start|>system\n") + (system ? system : "") + "<|im_end|>\n";
    const std::string rest = std::string("<|im_start|>user\n") + (user ? user : "") +
                             "<|im_end|>\n<|im_start|>assistant\n<think>\n\n</think>\n\n";
    const std::vector<llama_token> headTokens = tokenize(vocab, head), restTokens = tokenize(vocab, rest);
    if (headTokens.empty() || (restTokens.empty() && !prepareOnly)) {
        setText(err, errLen, "The request could not be read.");
        return 1;
    }
    const int nPrompt = int(headTokens.size() + restTokens.size());
    const uint32_t need = uint32_t(nPrompt + maxTokens + 8);
    if (!g_ctx || g_ctxSize < need) {
        freeContext();
        llama_context_params cp = llama_context_default_params();
        cp.n_ctx = std::max<uint32_t>(4096, (need + 1023) / 1024 * 1024);
        cp.n_batch = kBatch;
        cp.n_ubatch = kBatch;
        cp.n_threads = std::max(1, threads);
        cp.n_threads_batch = std::max(1, threads);
        cp.no_perf = true;
        g_ctx = llama_init_from_model(g_llm, cp);
        if (!g_ctx) {
            setText(err, errLen, "The language model could not start (not enough memory?).");
            return 1;
        }
        g_ctxSize = cp.n_ctx;
    }
    llama_context* ctx = g_ctx;
    llama_set_n_threads(ctx, std::max(1, threads), std::max(1, threads));
    llama_memory_clear(llama_get_memory(ctx), true);

    llama_sampler* smpl = llama_sampler_chain_init(llama_sampler_chain_default_params());
    if (grammar && *grammar) {
        llama_sampler* g = llama_sampler_init_grammar(vocab, grammar, "root");
        if (!g) {
            llama_sampler_free(smpl);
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
    auto feedAll = [&](const std::vector<llama_token>& t, llama_pos& pos) {
        for (int i = 0; i < int(t.size()) && rc == 0; i += kBatch) {
            const int n = std::min(kBatch, int(t.size()) - i);
            if (cancel && *cancel)
                rc = 2;
            else if (!feed(t.data() + i, n, pos))
                rc = 1;
            pos += n;
        }
    };
    llama_pos pos = 0;
    // The instructions: put back when read before, else read and saved.
    bool restored = false;
    if (g_saved.find(head) == g_saved.end()) { // read before, on an earlier run?
        Saved s;
        s.tokens = int(headTokens.size());
        if (readState(stateFile(head), s.tokens, s.state))
            g_saved[head] = std::move(s);
    }
    if (auto it = g_saved.find(head); it != g_saved.end() && it->second.tokens == int(headTokens.size())) {
        restored = llama_state_seq_set_data(ctx, it->second.state.data(), it->second.state.size(), 0) > 0;
        if (restored) {
            pos = it->second.tokens;
            it->second.used = ++g_use;
        } else {
            llama_memory_clear(llama_get_memory(ctx), true);
            g_saved.erase(it);
        }
    }
    if (!restored) {
        feedAll(headTokens, pos);
        if (rc == 0) {
            Saved s;
            s.tokens = int(headTokens.size());
            s.state.resize(llama_state_seq_get_size(ctx, 0));
            if (!s.state.empty() && llama_state_seq_get_data(ctx, s.state.data(), s.state.size(), 0) == s.state.size()) {
                s.used = ++g_use;
                if (g_saved.size() >= 4) // keep the few most recent
                    g_saved.erase(std::min_element(g_saved.begin(), g_saved.end(), [](const auto& a, const auto& b) {
                        return a.second.used < b.second.used;
                    }));
                writeState(stateFile(head), s.tokens, s.state);
                g_saved[head] = std::move(s);
            }
        }
    }
    if (prepareOnly) {
        llama_batch_ext_free(batch);
        llama_sampler_free(smpl);
        return rc == 0 ? 0 : 1;
    }
    const auto t0 = std::chrono::steady_clock::now();
    feedAll(restTokens, pos);
    const auto t1 = std::chrono::steady_clock::now();
    int generated = 0;
    for (int i = 0; i < maxTokens && rc == 0; ++i, ++generated) {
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
    if (std::getenv("MF_LLM_TIMING")) { // measuring only
        const auto t2 = std::chrono::steady_clock::now();
        auto ms = [](auto d) { return long(std::chrono::duration_cast<std::chrono::milliseconds>(d).count()); };
        std::fprintf(stderr, "[ llm  ] instructions %s (%d tokens), question %d tokens in %ld ms, answer %d tokens in %ld ms\n",
                     restored ? "kept" : "read", int(headTokens.size()), int(restTokens.size()), ms(t1 - t0), generated,
                     ms(t2 - t1));
    }
    llama_batch_ext_free(batch);
    llama_sampler_free(smpl);
    if (rc == 2) {
        setText(err, errLen, "cancelled");
        return 2;
    }
    if (rc != 0) {
        freeContext(); // start clean next time
        setText(err, errLen, "The language model failed.");
        return 1;
    }
    setText(out, outLen, answer);
    return 0;
}

void llmSetStateDir(const char* dir)
{
    std::lock_guard lk(g_llmMutex);
    g_stateDir = dir ? dir : "";
}

void llmRelease()
{
    std::lock_guard lk(g_llmMutex);
    freeContext();
    if (g_llm)
        llama_model_free(g_llm);
    g_llm = nullptr;
    g_llmPath.clear();
}
