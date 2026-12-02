#include "CrashHandler.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <QDir>
#include <QFileInfo>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// dbghelp.h must come after windows.h
#include <dbghelp.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cwchar>
#endif

namespace mf::crash {

#ifdef Q_OS_WIN
namespace {
wchar_t g_dir[MAX_PATH] = {};
bool g_stderr = false;

// Runs in a broken process: only fixed buffers and Win32 calls.
LONG WINAPI onCrash(EXCEPTION_POINTERS* ep)
{
    static volatile LONG entered = 0;
    if (InterlockedExchange(&entered, 1))
        return EXCEPTION_CONTINUE_SEARCH; // a second crash while reporting
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t base[MAX_PATH];
    swprintf(base, MAX_PATH, L"%ls\\crash_%04d%02d%02d_%02d%02d%02d", g_dir, st.wYear, st.wMonth, st.wDay, st.wHour,
             st.wMinute, st.wSecond);
    const HANDLE process = GetCurrentProcess();

    // 1. Minidump (threads, stacks, modules) for a debugger.
    wchar_t dmp[MAX_PATH];
    swprintf(dmp, MAX_PATH, L"%ls.dmp", base);
    HANDLE f = CreateFileW(dmp, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{GetCurrentThreadId(), ep, FALSE};
        MiniDumpWriteDump(process, GetCurrentProcessId(), f, MINIDUMP_TYPE(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory),
                          &mei, nullptr, nullptr);
        CloseHandle(f);
    }

    // 2. Readable stack trace of the crashing thread.
    wchar_t txt[MAX_PATH];
    swprintf(txt, MAX_PATH, L"%ls.txt", base);
    FILE* out = nullptr;
    _wfopen_s(&out, txt, L"w");
    char line[1024];
    auto put = [&](const char* s) {
        if (out)
            fputs(s, out);
        if (g_stderr)
            fputs(s, stderr);
    };
    snprintf(line, sizeof line, "MotionForge crashed: exception 0x%08lX at %p\n", ep->ExceptionRecord->ExceptionCode,
             ep->ExceptionRecord->ExceptionAddress);
    put(line);
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);
    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = ctx.Rip;
    frame.AddrFrame.Offset = ctx.Rbp;
    frame.AddrStack.Offset = ctx.Rsp;
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
    alignas(SYMBOL_INFO) char symBuf[sizeof(SYMBOL_INFO) + 512];
    for (int i = 0; i < 48; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &ctx, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr) ||
            frame.AddrPC.Offset == 0)
            break;
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(symBuf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 511;
        DWORD64 disp = 0;
        const char* name = SymFromAddr(process, frame.AddrPC.Offset, &disp, sym) ? sym->Name : "?";
        IMAGEHLP_LINE64 src{};
        src.SizeOfStruct = sizeof(src);
        DWORD lineDisp = 0;
        char module[MAX_PATH] = "?";
        if (const DWORD64 mod = SymGetModuleBase64(process, frame.AddrPC.Offset))
            GetModuleFileNameA(HMODULE(mod), module, MAX_PATH);
        const char* modName = strrchr(module, '\\') ? strrchr(module, '\\') + 1 : module;
        if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisp, &src))
            snprintf(line, sizeof line, "  #%02d %s!%s  (%s:%lu)\n", i, modName, name, src.FileName, src.LineNumber);
        else
            snprintf(line, sizeof line, "  #%02d %s!%s\n", i, modName, name);
        put(line);
    }
    if (out)
        fclose(out);
    if (g_stderr)
        fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER; // end the process (the report is written)
}
} // namespace
#endif

void install(const QString& dir, bool alsoToStderr)
{
#ifdef Q_OS_WIN
    QDir().mkpath(dir);
    const std::wstring w = QDir::toNativeSeparators(dir).toStdWString();
    wcsncpy_s(g_dir, w.c_str(), _TRUNCATE);
    g_stderr = alsoToStderr;
    SetUnhandledExceptionFilter(onCrash);
#else
    Q_UNUSED(dir);
    Q_UNUSED(alsoToStderr);
#endif
}

#ifdef Q_OS_WIN
namespace {
std::atomic<qint64> g_beat{0};
wchar_t g_hangDir[MAX_PATH] = {};
bool g_hangStderr = false;

qint64 nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Return addresses of a suspended thread, without allocating (safe even if
// that thread holds the heap lock).
int captureStack(HANDLE thread, DWORD64* out, int max)
{
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_FULL;
    if (!GetThreadContext(thread, &ctx))
        return 0;
    int n = 0;
    while (n < max && ctx.Rip) {
        out[n++] = ctx.Rip;
        DWORD64 imageBase = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
        if (!fn) { // leaf function: the return address is on top of the stack
            ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
            ctx.Rsp += 8;
        } else {
            PVOID handlerData = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, nullptr);
        }
    }
    return n;
}

void writeHangReport(qint64 stalledMs)
{
    constexpr int kMaxThreads = 128, kMaxFrames = 48;
    static DWORD ids[kMaxThreads];
    static DWORD64 frames[kMaxThreads][kMaxFrames];
    static int counts[kMaxThreads];
    int threads = 0;
    const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return;
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    for (BOOL ok = Thread32First(snap, &te); ok && threads < kMaxThreads; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self)
            continue;
        HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
        if (!th)
            continue;
        if (SuspendThread(th) != DWORD(-1)) {
            ids[threads] = te.th32ThreadID;
            counts[threads] = captureStack(th, frames[threads], kMaxFrames);
            ResumeThread(th);
            ++threads;
        }
        CloseHandle(th);
    }
    CloseHandle(snap);

    // Symbolise after every thread runs again.
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%ls\\hang_%04d%02d%02d_%02d%02d%02d.txt", g_hangDir, st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond);
    FILE* out = nullptr;
    _wfopen_s(&out, path, L"w");
    char line[1024];
    auto put = [&](const char* s) {
        if (out)
            fputs(s, out);
        if (g_hangStderr)
            fputs(s, stderr);
    };
    snprintf(line, sizeof line, "MotionForge stopped responding: the main thread made no progress for %lld ms.\n",
             stalledMs);
    put(line);
    const HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);
    alignas(SYMBOL_INFO) char symBuf[sizeof(SYMBOL_INFO) + 512];
    for (int t = 0; t < threads; ++t) {
        wchar_t* desc = nullptr;
        char name[256] = "";
        if (HANDLE th = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, ids[t])) {
            if (SUCCEEDED(GetThreadDescription(th, &desc)) && desc) {
                WideCharToMultiByte(CP_UTF8, 0, desc, -1, name, sizeof name, nullptr, nullptr);
                LocalFree(desc);
            }
            CloseHandle(th);
        }
        snprintf(line, sizeof line, "\nThread %lu %s\n", ids[t], name);
        put(line);
        for (int i = 0; i < counts[t]; ++i) {
            auto* sym = reinterpret_cast<SYMBOL_INFO*>(symBuf);
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 511;
            DWORD64 disp = 0;
            const char* fn = SymFromAddr(process, frames[t][i], &disp, sym) ? sym->Name : "?";
            IMAGEHLP_LINE64 src{};
            src.SizeOfStruct = sizeof(src);
            DWORD lineDisp = 0;
            if (SymGetLineFromAddr64(process, frames[t][i], &lineDisp, &src))
                snprintf(line, sizeof line, "  #%02d %s  (%s:%lu)\n", i, fn, src.FileName, src.LineNumber);
            else
                snprintf(line, sizeof line, "  #%02d %s\n", i, fn);
            put(line);
        }
    }
    if (out)
        fclose(out);
    if (g_hangStderr)
        fflush(stderr);
}
} // namespace
#endif

void startHangWatchdog(const QString& dir, int milliseconds, bool alsoToStderr)
{
#ifdef Q_OS_WIN
    QDir().mkpath(dir);
    wcsncpy_s(g_hangDir, QDir::toNativeSeparators(dir).toStdWString().c_str(), _TRUNCATE);
    g_hangStderr = alsoToStderr;
    g_beat = nowMs();
    // Heartbeat from the main thread's event loop (also runs inside nested
    // event loops, so only a real freeze stops it).
    auto* timer = new QTimer(QCoreApplication::instance());
    QObject::connect(timer, &QTimer::timeout, [] { g_beat = nowMs(); });
    timer->start(std::clamp(milliseconds / 6, 10, 250));
    const qint64 limit = milliseconds;
    std::thread([limit] {
        bool reported = false;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(std::clamp<qint64>(limit / 4, 20, 500)));
            const qint64 stalled = nowMs() - g_beat.load();
            if (stalled > limit && !reported) {
                writeHangReport(stalled);
                reported = true; // once per hang
            } else if (stalled < std::min<qint64>(1000, limit / 2)) {
                reported = false;
            }
        }
    }).detach();
#else
    Q_UNUSED(dir);
    Q_UNUSED(milliseconds);
    Q_UNUSED(alsoToStderr);
#endif
}

QString lastCrashReport(const QString& dir, qint64 after)
{
    const QFileInfoList reports =
        QDir(dir).entryInfoList({QStringLiteral("crash_*.txt"), QStringLiteral("hang_*.txt")}, QDir::Files, QDir::Time);
    for (const QFileInfo& f : reports)
        if (f.lastModified().toMSecsSinceEpoch() > after)
            return f.absoluteFilePath();
    return {};
}

} // namespace mf::crash
