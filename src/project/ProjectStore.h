#pragma once
// Reads and writes MotionForge project files (*.mfproj).
//
// Format: a single SQLite database. See docs/03-architecture.md (D5).
// Saving is crash-safe: the project is written to "<file>.saving" first and
// then atomically swapped into place, so a crash or power loss can never leave
// a half-written project behind. The previous version is copied to the
// backup folder before it is replaced.

#include "Project.h"

#include <QString>

namespace mf {

struct SaveOptions {
    QString backupDir;      // empty = no backup
    int backupKeep = 5;     // backups kept per project
    QString originPath;     // project path recorded inside the file (autosaves)
};

struct LoadResult {
    bool ok = false;
    QString error;
    QString originPath;     // where the file says it came from (autosaves)
    int schemaVersion = 0;
    int missingCount = 0;
    int relinkedFromRelative = 0;
    int droppedClips = 0;        // clips with broken references (skipped)
    int upgradedFromSchema = 0;  // non-zero when an older format was upgraded
};

struct ProjectHeader {
    bool ok = false;
    QString error;
    QString name;
    QString projectId;
    QString originPath;
    int schemaVersion = 0;
    int mediaCount = 0;
    QDateTime saved;
};

class ProjectStore {
public:
    static constexpr int kSchemaVersion = 5; // 2: timeline; 3: layers, keyframes, parenting; 4: speed, look; 5: track mix
    static constexpr const char* kFormatTag = "MotionForgeProject";
    static QString extension() { return QStringLiteral("mfproj"); }

    static bool save(const Project& project, const QString& path, const SaveOptions& options, QString* error);
    // Loads into a fresh Project. Sets project.filePath() to `path`.
    static LoadResult load(Project& project, const QString& path);
    static ProjectHeader readHeader(const QString& path);

    // Re-checks every media file; returns the number of missing files.
    static int refreshMissingStatus(Project& project);

    static QStringList listBackups(const QString& backupDir, const QString& projectPath);
};

} // namespace mf
