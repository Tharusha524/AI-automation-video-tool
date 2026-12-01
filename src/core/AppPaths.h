#pragma once
// Decides where the application writes data. Nothing is written to C:
// unless no other drive is available.
//
// Data root resolution order:
//   1. Environment variable MOTIONFORGE_DATA_ROOT
//   2. "dataRoot=" in <exe folder>/motionforge.ini   (portable installs)
//   3. D:/MotionForge if drive D: exists and is writable
//   4. The per-user local app-data folder (last resort)

#include <QString>

namespace mf {

enum class Folder { Projects, Autosave, Backups, Cache, Proxies, Renders, Models, Logs, Temp, Sessions };

class AppPaths {
public:
    // Resolves and creates the data root. Call once at startup (or in tests
    // with an explicit root).
    static void initialize(const QString& explicitRoot = {});
    static QString dataRoot();
    static QString defaultFolder(Folder f);
    static QString folderKey(Folder f);       // settings key / sub-folder name
    static QString settingsFile();             // <root>/settings.ini

    // Pure resolution logic (exposed for tests).
    static QString resolveDataRoot(const QString& exeDir);
};

} // namespace mf
