#include "ProjectStore.h"
#include <QJsonObject>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace mf {

namespace {

// RAII wrapper around a uniquely named Qt SQL connection.
class Connection {
public:
    Connection(const QString& path, bool readOnly)
        : m_name(QStringLiteral("mf_%1").arg(QUuid::createUuid().toString(QUuid::Id128)))
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name);
        db.setDatabaseName(path);
        if (readOnly)
            db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
    }
    ~Connection()
    {
        {
            QSqlDatabase db = QSqlDatabase::database(m_name, false);
            if (db.isOpen())
                db.close();
        }
        QSqlDatabase::removeDatabase(m_name);
    }
    QSqlDatabase db() const { return QSqlDatabase::database(m_name, false); }

private:
    QString m_name;
};

bool exec(QSqlQuery& q, const QString& sql, QString* error)
{
    if (q.exec(sql))
        return true;
    if (error)
        *error = q.lastError().text();
    return false;
}

QString isoUtc(const QDateTime& dt)
{
    return dt.isValid() ? dt.toUTC().toString(Qt::ISODateWithMs) : QString();
}

QDateTime fromIso(const QString& s)
{
    return s.isEmpty() ? QDateTime() : QDateTime::fromString(s, Qt::ISODateWithMs);
}

bool replaceFile(const QString& from, const QString& to, QString* error)
{
#ifdef Q_OS_WIN
    const std::wstring wFrom = QDir::toNativeSeparators(from).toStdWString();
    const std::wstring wTo = QDir::toNativeSeparators(to).toStdWString();
    if (MoveFileExW(wFrom.c_str(), wTo.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    if (error)
        *error = QStringLiteral("Could not replace project file (Windows error %1).").arg(GetLastError());
    return false;
#else
    if (std::rename(from.toLocal8Bit().constData(), to.toLocal8Bit().constData()) == 0)
        return true;
    if (error)
        *error = QStringLiteral("Could not replace project file.");
    return false;
#endif
}

QString backupPrefix(const QString& projectPath)
{
    return QFileInfo(projectPath).completeBaseName() + QLatin1Char('_');
}

void makeBackup(const QString& projectPath, const SaveOptions& opt)
{
    if (opt.backupDir.isEmpty() || opt.backupKeep <= 0 || !QFileInfo::exists(projectPath))
        return;
    QDir().mkpath(opt.backupDir);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    const QString target = QDir(opt.backupDir).filePath(backupPrefix(projectPath) + stamp + QStringLiteral(".mfproj"));
    if (!QFile::copy(projectPath, target)) {
        qWarning() << "Project backup failed:" << target;
        return;
    }
    const QStringList backups = ProjectStore::listBackups(opt.backupDir, projectPath);
    for (int i = opt.backupKeep; i < backups.size(); ++i)
        QFile::remove(backups[i]);
}

const char* kSchemaSql[] = {
    "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT NOT NULL)",
    "CREATE TABLE media("
    " id TEXT PRIMARY KEY, sort_index INTEGER NOT NULL, path TEXT NOT NULL, rel_path TEXT,"
    " type INTEGER NOT NULL, file_size INTEGER, file_mtime TEXT, imported_at TEXT,"
    " width INTEGER, height INTEGER, fps_num INTEGER, fps_den INTEGER, duration INTEGER,"
    " container TEXT, video_codec TEXT, audio_codec TEXT, pixel_format TEXT,"
    " sample_rate INTEGER, channels INTEGER, bit_rate INTEGER, has_video INTEGER, has_audio INTEGER)",
    "CREATE TABLE workspace(key TEXT PRIMARY KEY, value BLOB)",
    "CREATE TABLE tracks(id TEXT PRIMARY KEY, sort_index INTEGER NOT NULL, type INTEGER NOT NULL, name TEXT,"
    " muted INTEGER, hidden INTEGER, locked INTEGER, mix TEXT)",
    "CREATE TABLE clips(id TEXT PRIMARY KEY, track_id TEXT NOT NULL, media_id TEXT, start INTEGER NOT NULL,"
    " duration INTEGER NOT NULL, source_in INTEGER NOT NULL, link_id TEXT, enabled INTEGER,"
    " kind INTEGER, content TEXT, props TEXT, parent_id TEXT, speed REAL, reversed INTEGER, look TEXT)",
};

} // namespace

QStringList ProjectStore::listBackups(const QString& backupDir, const QString& projectPath)
{
    QDir dir(backupDir);
    const QStringList names = dir.entryList({backupPrefix(projectPath) + QStringLiteral("*.mfproj")},
                                            QDir::Files, QDir::Name | QDir::Reversed);
    QStringList out;
    for (const QString& n : names)
        out << dir.filePath(n);
    return out; // newest first (timestamp in name)
}

bool ProjectStore::save(const Project& project, const QString& path, const SaveOptions& options, QString* error)
{
    const QString target = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    QDir().mkpath(QFileInfo(target).absolutePath());
    const QString tmp = target + QStringLiteral(".saving");
    QFile::remove(tmp);

    const QString origin = options.originPath.isEmpty() ? target : options.originPath;
    const QDir relBase = QFileInfo(origin).absoluteDir();

    {
        Connection conn(tmp, false);
        QSqlDatabase db = conn.db();
        if (!db.open()) {
            if (error)
                *error = QStringLiteral("Cannot create file: %1").arg(db.lastError().text());
            return false;
        }
        {
            QSqlQuery q(db);
            if (!exec(q, QStringLiteral("PRAGMA journal_mode=DELETE"), error) ||
                !exec(q, QStringLiteral("PRAGMA synchronous=FULL"), error))
                return false;
            for (const char* sql : kSchemaSql)
                if (!exec(q, QString::fromLatin1(sql), error))
                    return false;

            if (!db.transaction()) {
                if (error)
                    *error = db.lastError().text();
                return false;
            }

            const ProjectSettings& s = project.settings();
            const QList<std::pair<QString, QString>> meta = {
                {QStringLiteral("format"), QString::fromLatin1(kFormatTag)},
                {QStringLiteral("schema_version"), QString::number(kSchemaVersion)},
                {QStringLiteral("app_version"), QStringLiteral(MF_VERSION)},
                {QStringLiteral("project_id"), project.id()},
                {QStringLiteral("name"), s.name},
                {QStringLiteral("width"), QString::number(s.width)},
                {QStringLiteral("height"), QString::number(s.height)},
                {QStringLiteral("fps_num"), QString::number(s.frameRate.num)},
                {QStringLiteral("fps_den"), QString::number(s.frameRate.den)},
                {QStringLiteral("sample_rate"), QString::number(s.sampleRate)},
                {QStringLiteral("created"), isoUtc(project.created())},
                {QStringLiteral("saved"), isoUtc(QDateTime::currentDateTimeUtc())},
                {QStringLiteral("origin_path"), origin},
            };
            q.prepare(QStringLiteral("INSERT INTO meta(key, value) VALUES(?, ?)"));
            for (const auto& [k, v] : meta) {
                q.addBindValue(k);
                q.addBindValue(v);
                if (!q.exec()) {
                    if (error)
                        *error = q.lastError().text();
                    return false;
                }
            }

            q.prepare(QStringLiteral(
                "INSERT INTO media(id, sort_index, path, rel_path, type, file_size, file_mtime, imported_at,"
                " width, height, fps_num, fps_den, duration, container, video_codec, audio_codec, pixel_format,"
                " sample_rate, channels, bit_rate, has_video, has_audio)"
                " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
            int index = 0;
            for (const MediaItem& m : project.media()) {
                const MediaInfo& i = m.info;
                q.addBindValue(m.id);
                q.addBindValue(index++);
                q.addBindValue(m.path);
                q.addBindValue(relBase.relativeFilePath(m.path));
                q.addBindValue(int(m.type));
                q.addBindValue(m.fileSize);
                q.addBindValue(isoUtc(m.fileModified));
                q.addBindValue(isoUtc(m.importedAt));
                q.addBindValue(i.width);
                q.addBindValue(i.height);
                q.addBindValue(i.frameRate.num);
                q.addBindValue(i.frameRate.den);
                q.addBindValue(qint64(i.duration));
                q.addBindValue(i.container);
                q.addBindValue(i.videoCodec);
                q.addBindValue(i.audioCodec);
                q.addBindValue(i.pixelFormat);
                q.addBindValue(i.sampleRate);
                q.addBindValue(i.channels);
                q.addBindValue(i.bitRate);
                q.addBindValue(i.hasVideo ? 1 : 0);
                q.addBindValue(i.hasAudio ? 1 : 0);
                if (!q.exec()) {
                    if (error)
                        *error = q.lastError().text();
                    return false;
                }
            }

            int trackIndex = 0;
            for (const Track& t : project.timeline()->tracks()) {
                q.prepare(QStringLiteral("INSERT INTO tracks(id, sort_index, type, name, muted, hidden, locked, mix)"
                                         " VALUES(?,?,?,?,?,?,?,?)"));
                q.addBindValue(t.id);
                q.addBindValue(trackIndex++);
                q.addBindValue(int(t.type));
                q.addBindValue(t.name);
                q.addBindValue(t.muted ? 1 : 0);
                q.addBindValue(t.hidden ? 1 : 0);
                q.addBindValue(t.locked ? 1 : 0);
                q.addBindValue(t.hasMix() ? QString::fromUtf8(QJsonDocument(QJsonObject{
                                                {"volumeDb", t.volumeDb}, {"pan", t.pan}, {"eqLow", t.eqLow},
                                                {"eqMid", t.eqMid}, {"eqHigh", t.eqHigh}}).toJson(QJsonDocument::Compact))
                                          : QString());
                if (!q.exec()) {
                    if (error)
                        *error = q.lastError().text();
                    return false;
                }
                q.prepare(QStringLiteral("INSERT INTO clips(id, track_id, media_id, start, duration, source_in,"
                                         " link_id, enabled, kind, content, props, parent_id, speed, reversed, look)"
                                         " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
                for (const Clip& c : t.clips) {
                    q.addBindValue(c.id);
                    q.addBindValue(t.id);
                    q.addBindValue(c.mediaId);
                    q.addBindValue(qint64(c.start));
                    q.addBindValue(qint64(c.duration));
                    q.addBindValue(qint64(c.sourceIn));
                    q.addBindValue(c.linkId);
                    q.addBindValue(c.enabled ? 1 : 0);
                    q.addBindValue(int(c.kind));
                    q.addBindValue(QString::fromUtf8(QJsonDocument(c.content).toJson(QJsonDocument::Compact)));
                    q.addBindValue(c.props.isEmpty() ? QString()
                                                     : QString::fromUtf8(QJsonDocument(propertiesToJson(c.props))
                                                                             .toJson(QJsonDocument::Compact)));
                    q.addBindValue(c.parentId);
                    q.addBindValue(c.speed);
                    q.addBindValue(c.reversed ? 1 : 0);
                    q.addBindValue(c.look.isEmpty() ? QString()
                                                    : QString::fromUtf8(QJsonDocument(c.look).toJson(QJsonDocument::Compact)));
                    if (!q.exec()) {
                        if (error)
                            *error = q.lastError().text();
                        return false;
                    }
                }
            }

            q.prepare(QStringLiteral("INSERT INTO workspace(key, value) VALUES('layout', ?)"));
            q.addBindValue(project.workspaceState());
            if (!q.exec()) {
                if (error)
                    *error = q.lastError().text();
                return false;
            }

            if (!db.commit()) {
                if (error)
                    *error = db.lastError().text();
                return false;
            }
        }
        db.close();
    }

    makeBackup(target, options);
    if (!replaceFile(tmp, target, error)) {
        QFile::remove(tmp);
        return false;
    }
    return true;
}

ProjectHeader ProjectStore::readHeader(const QString& path)
{
    ProjectHeader h;
    if (!QFileInfo::exists(path)) {
        h.error = QStringLiteral("File not found.");
        return h;
    }
    Connection conn(path, true);
    QSqlDatabase db = conn.db();
    if (!db.open()) {
        h.error = db.lastError().text();
        return h;
    }
    {
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral("SELECT key, value FROM meta"))) {
            h.error = QStringLiteral("Not a MotionForge project (%1).").arg(q.lastError().text());
            return h;
        }
        QString format;
        while (q.next()) {
            const QString k = q.value(0).toString();
            const QString v = q.value(1).toString();
            if (k == QLatin1String("format")) format = v;
            else if (k == QLatin1String("schema_version")) h.schemaVersion = v.toInt();
            else if (k == QLatin1String("name")) h.name = v;
            else if (k == QLatin1String("project_id")) h.projectId = v;
            else if (k == QLatin1String("origin_path")) h.originPath = v;
            else if (k == QLatin1String("saved")) h.saved = fromIso(v);
        }
        if (format != QLatin1String(kFormatTag)) {
            h.error = QStringLiteral("Not a MotionForge project.");
            return h;
        }
        if (q.exec(QStringLiteral("SELECT COUNT(*) FROM media")) && q.next())
            h.mediaCount = q.value(0).toInt();
    }
    h.ok = true;
    return h;
}

LoadResult ProjectStore::load(Project& project, const QString& path)
{
    LoadResult r;
    const QString absPath = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    const ProjectHeader header = readHeader(absPath);
    if (!header.ok) {
        r.error = header.error;
        return r;
    }
    r.schemaVersion = header.schemaVersion;
    if (header.schemaVersion > kSchemaVersion) {
        r.error = QStringLiteral("This project was saved by a newer version of MotionForge (format %1). "
                                 "Please update the application.")
                      .arg(header.schemaVersion);
        return r;
    }
    // Older formats are read field-by-field below (missing tables -> defaults).

    r.originPath = header.originPath;
    // Relative media paths are resolved against the project file's current
    // folder first (project folder was moved), then against the folder it was
    // saved from (autosave snapshots live elsewhere).
    QList<QDir> relBases{QFileInfo(absPath).absoluteDir()};
    if (!header.originPath.isEmpty() && QFileInfo(header.originPath).absoluteDir() != relBases.first())
        relBases << QFileInfo(header.originPath).absoluteDir();

    Connection conn(absPath, true);
    QSqlDatabase db = conn.db();
    if (!db.open()) {
        r.error = db.lastError().text();
        return r;
    }
    {
        QSqlQuery q(db);
        ProjectSettings s;
        QDateTime created;
        if (!q.exec(QStringLiteral("SELECT key, value FROM meta"))) {
            r.error = q.lastError().text();
            return r;
        }
        while (q.next()) {
            const QString k = q.value(0).toString();
            const QString v = q.value(1).toString();
            if (k == QLatin1String("name")) s.name = v;
            else if (k == QLatin1String("width")) s.width = v.toInt();
            else if (k == QLatin1String("height")) s.height = v.toInt();
            else if (k == QLatin1String("fps_num")) s.frameRate.num = v.toInt();
            else if (k == QLatin1String("fps_den")) s.frameRate.den = v.toInt();
            else if (k == QLatin1String("sample_rate")) s.sampleRate = v.toInt();
            else if (k == QLatin1String("created")) created = fromIso(v);
        }
        if (s.width <= 0 || s.height <= 0 || !s.frameRate.isValid()) {
            r.error = QStringLiteral("The project settings are damaged.");
            return r;
        }

        if (!q.exec(QStringLiteral(
                "SELECT id, path, rel_path, type, file_size, file_mtime, imported_at, width, height, fps_num,"
                " fps_den, duration, container, video_codec, audio_codec, pixel_format, sample_rate, channels,"
                " bit_rate, has_video, has_audio FROM media ORDER BY sort_index"))) {
            r.error = q.lastError().text();
            return r;
        }
        QVector<MediaItem> media;
        while (q.next()) {
            MediaItem m;
            m.id = q.value(0).toString();
            m.path = q.value(1).toString();
            const QString rel = q.value(2).toString();
            m.type = MediaType(q.value(3).toInt());
            m.fileSize = q.value(4).toLongLong();
            m.fileModified = fromIso(q.value(5).toString());
            m.importedAt = fromIso(q.value(6).toString());
            m.info.width = q.value(7).toInt();
            m.info.height = q.value(8).toInt();
            m.info.frameRate = {q.value(9).toInt(), q.value(10).toInt()};
            m.info.duration = q.value(11).toLongLong();
            m.info.container = q.value(12).toString();
            m.info.videoCodec = q.value(13).toString();
            m.info.audioCodec = q.value(14).toString();
            m.info.pixelFormat = q.value(15).toString();
            m.info.sampleRate = q.value(16).toInt();
            m.info.channels = q.value(17).toInt();
            m.info.bitRate = q.value(18).toLongLong();
            m.info.hasVideo = q.value(19).toInt() != 0;
            m.info.hasAudio = q.value(20).toInt() != 0;

            // Project folder moved together with its media? Use the relative path.
            if (!QFileInfo::exists(m.path) && !rel.isEmpty()) {
                for (const QDir& base : relBases) {
                    const QString candidate = QDir::cleanPath(base.absoluteFilePath(rel));
                    if (QFileInfo::exists(candidate)) {
                        m.path = candidate;
                        ++r.relinkedFromRelative;
                        break;
                    }
                }
            }
            m.missing = !QFileInfo::exists(m.path);
            r.missingCount += m.missing ? 1 : 0;
            media.push_back(m);
        }

        QByteArray workspace;
        if (q.exec(QStringLiteral("SELECT value FROM workspace WHERE key='layout'")) && q.next())
            workspace = q.value(0).toByteArray();

        // Timeline (format 2+). Format-1 projects get the default empty tracks.
        QVector<Track> tracks;
        if (header.schemaVersion >= 2) {
            const QString cols = header.schemaVersion >= 5 ? QStringLiteral("id, type, name, muted, hidden, locked, mix")
                                                           : QStringLiteral("id, type, name, muted, hidden, locked");
            if (!q.exec(QStringLiteral("SELECT %1 FROM tracks ORDER BY sort_index").arg(cols))) {
                r.error = q.lastError().text();
                return r;
            }
            QHash<QString, int> index;
            while (q.next()) {
                Track t;
                t.id = q.value(0).toString();
                t.type = q.value(1).toInt() == 1 ? TrackType::Audio : TrackType::Video;
                t.name = q.value(2).toString();
                t.muted = q.value(3).toInt() != 0;
                t.hidden = q.value(4).toInt() != 0;
                t.locked = q.value(5).toInt() != 0;
                if (header.schemaVersion >= 5) {
                    const QJsonObject mix = QJsonDocument::fromJson(q.value(6).toString().toUtf8()).object();
                    t.volumeDb = mix.value("volumeDb").toDouble();
                    t.pan = mix.value("pan").toDouble();
                    t.eqLow = mix.value("eqLow").toDouble();
                    t.eqMid = mix.value("eqMid").toDouble();
                    t.eqHigh = mix.value("eqHigh").toDouble();
                }
                index.insert(t.id, int(tracks.size()));
                tracks.push_back(t);
            }
            const QString extra = header.schemaVersion >= 4   ? QStringLiteral(", kind, content, props, parent_id, speed, reversed, look")
                                  : header.schemaVersion >= 3 ? QStringLiteral(", kind, content, props, parent_id, 1.0, 0, ''")
                                                              : QStringLiteral(", 0, '', '', '', 1.0, 0, ''");
            if (!q.exec(QStringLiteral("SELECT id, track_id, media_id, start, duration, source_in, link_id, enabled")
                        + extra + QStringLiteral(" FROM clips ORDER BY start"))) {
                r.error = q.lastError().text();
                return r;
            }
            QSet<QString> mediaIds;
            for (const MediaItem& m : media)
                mediaIds.insert(m.id);
            while (q.next()) {
                Clip c;
                c.id = q.value(0).toString();
                const QString trackId = q.value(1).toString();
                c.mediaId = q.value(2).toString();
                c.start = q.value(3).toLongLong();
                c.duration = q.value(4).toLongLong();
                c.sourceIn = q.value(5).toLongLong();
                c.linkId = q.value(6).toString();
                c.enabled = q.value(7).toInt() != 0;
                c.kind = ClipKind(std::clamp(q.value(8).toInt(), 0, int(ClipKind::Particles)));
                c.content = QJsonDocument::fromJson(q.value(9).toString().toUtf8()).object();
                c.props = propertiesFromJson(QJsonDocument::fromJson(q.value(10).toString().toUtf8()).object());
                c.parentId = q.value(11).toString();
                c.speed = std::clamp(q.value(12).toDouble(), 0.1, 10.0);
                c.reversed = q.value(13).toInt() != 0;
                c.look = QJsonDocument::fromJson(q.value(14).toString().toUtf8()).object();
                const bool mediaOk = c.kind != ClipKind::Media || mediaIds.contains(c.mediaId);
                if (!index.contains(trackId) || !mediaOk || c.duration <= 0) {
                    ++r.droppedClips; // damaged reference: skip rather than fail
                    continue;
                }
                tracks[index.value(trackId)].clips.push_back(c);
            }
        }
        if (tracks.isEmpty())
            tracks = Timeline::defaultTracks();
        r.upgradedFromSchema = header.schemaVersion < kSchemaVersion ? header.schemaVersion : 0;

        project.setId(header.projectId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : header.projectId);
        project.setSettings(s);
        if (created.isValid())
            project.setCreated(created);
        for (const MediaItem& m : media)
            project.insertMedia(project.mediaCount(), m);
        project.setWorkspaceState(workspace);
        project.timeline()->setTracks(tracks);
    }

    project.setFilePath(absPath);
    project.undoStack()->clear();
    if (r.relinkedFromRelative > 0)
        project.markModified(); // paths changed; offer to save
    else
        project.markSaved();
    r.ok = true;
    return r;
}

int ProjectStore::refreshMissingStatus(Project& project)
{
    int missing = 0;
    const QVector<MediaItem> items = project.media();
    for (MediaItem m : items) {
        const bool nowMissing = !QFileInfo::exists(m.path);
        if (nowMissing != m.missing) {
            m.missing = nowMissing;
            const bool wasModified = project.isModified();
            project.updateMedia(m);
            if (!wasModified)
                project.markSaved(); // status change is not a user edit
        }
        missing += nowMissing ? 1 : 0;
    }
    return missing;
}

} // namespace mf
