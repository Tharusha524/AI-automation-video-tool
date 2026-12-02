#pragma once
// Crash reports: if MotionForge crashes, a minidump (.dmp) and a readable
// stack trace (.txt, with function names and source lines from the PDB) are
// written to the crash folder, so the cause can be found and fixed. The next
// start can tell the user (see lastCrashReport()).

#include <QString>

namespace mf::crash {

// Installs the handler; reports go to `dir`. alsoToStderr: print the stack
// (used by the test runner).
void install(const QString& dir, bool alsoToStderr = false);
// Hang reports: if the main (UI) thread stops responding for `seconds`, the
// stacks of all threads are written to `dir` (hang_*.txt). The app keeps
// running. Must be called from the main thread after QApplication exists.
void startHangWatchdog(const QString& dir, int milliseconds, bool alsoToStderr = false);
// Newest report written since `afterMsecsSinceEpoch` (empty if none).
QString lastCrashReport(const QString& dir, qint64 afterMsecsSinceEpoch);

} // namespace mf::crash
