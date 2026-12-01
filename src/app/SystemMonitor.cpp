#include "SystemMonitor.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#endif

namespace mf {

namespace {
struct GlInfo {
    QString renderer;
    QString version;
};

const GlInfo& glInfo()
{
    static const GlInfo info = [] {
        GlInfo i;
        QOpenGLContext ctx;
        QSurfaceFormat fmt;
        fmt.setVersion(3, 3);
        fmt.setProfile(QSurfaceFormat::CoreProfile);
        ctx.setFormat(fmt);
        if (!ctx.create()) {
            i.renderer = QStringLiteral("Unavailable");
            i.version = QStringLiteral("OpenGL context could not be created");
            return i;
        }
        QOffscreenSurface surface;
        surface.setFormat(ctx.format());
        surface.create();
        if (!ctx.makeCurrent(&surface)) {
            i.renderer = QStringLiteral("Unavailable");
            return i;
        }
        auto* f = ctx.functions();
        i.renderer = QString::fromLatin1(reinterpret_cast<const char*>(f->glGetString(GL_RENDERER)));
        i.version = QString::fromLatin1(reinterpret_cast<const char*>(f->glGetString(GL_VERSION)));
        ctx.doneCurrent();
        return i;
    }();
    return info;
}

#ifdef Q_OS_WIN
quint64 toU64(const FILETIME& ft)
{
    return (quint64(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

int threadCount()
{
    const DWORD pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    int threads = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == pid) {
                threads = int(pe.cntThreads);
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return threads;
}
#endif
} // namespace

SystemMonitor::SystemMonitor()
{
    sample(); // prime the CPU counters
}

SystemSnapshot SystemMonitor::sample()
{
    SystemSnapshot s;
#ifdef Q_OS_WIN
    FILETIME idle, kernel, user;
    if (GetSystemTimes(&idle, &kernel, &user)) {
        const quint64 i = toU64(idle);
        const quint64 total = toU64(kernel) + toU64(user); // kernel time includes idle
        const quint64 dIdle = i - m_prevIdle;
        const quint64 dTotal = total - m_prevTotal;
        if (m_prevTotal != 0 && dTotal > 0)
            s.cpuPercent = 100.0 * double(dTotal - dIdle) / double(dTotal);
        m_prevIdle = i;
        m_prevTotal = total;
    }
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        s.ramTotal = qint64(mem.ullTotalPhys);
        s.ramUsed = qint64(mem.ullTotalPhys - mem.ullAvailPhys);
    }
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        s.appWorkingSet = qint64(pmc.WorkingSetSize);
        s.appPrivate = qint64(pmc.PrivateUsage);
    }
    s.appThreads = threadCount();
#endif
    return s;
}

QString SystemMonitor::gpuRenderer() { return glInfo().renderer; }
QString SystemMonitor::openGlVersion() { return glInfo().version; }

} // namespace mf
