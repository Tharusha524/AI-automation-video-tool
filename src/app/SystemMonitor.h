#pragma once
// Live system measurements for the Performance panel (Windows APIs).

#include <QString>

namespace mf {

struct SystemSnapshot {
    double cpuPercent = 0.0;      // whole system, since the previous sample
    qint64 ramTotal = 0;
    qint64 ramUsed = 0;
    qint64 appWorkingSet = 0;     // physical memory used by MotionForge
    qint64 appPrivate = 0;        // committed memory used by MotionForge
    int appThreads = 0;
};

class SystemMonitor {
public:
    SystemMonitor();
    SystemSnapshot sample();

    // Queried once per process using an offscreen OpenGL context.
    static QString gpuRenderer();
    static QString openGlVersion();

private:
    quint64 m_prevIdle = 0;
    quint64 m_prevTotal = 0;
};

} // namespace mf
