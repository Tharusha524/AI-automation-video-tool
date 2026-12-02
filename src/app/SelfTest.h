#pragma once
// "MotionForge.exe --self-test [report.txt]": a quick check that an installed
// copy works (used for the clean-PC test). Without any window it creates a
// project, builds a video from a built-in template, exports 2 seconds of
// H.264, reads the file back and checks the picture. The report lists each
// step, the versions and whether the optional AI plugin loads.
// Returns 0 when everything worked.

#include <QString>

namespace mf {

class AppSettings;

int runSelfTest(AppSettings& settings, const QString& reportPath);

} // namespace mf
