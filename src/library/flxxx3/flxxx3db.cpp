// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include "library/flxxx3/flxxx3db.h"

#include <QAtomicInt>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

#include "util/logger.h"

namespace mixxx {
namespace flxxx3db {

namespace {

const Logger kLogger("FLXXX3Db");

QString nowUtc() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

QString newUuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QVariant nullIfEmpty(const QString& text) {
    return text.isEmpty() ? QVariant() : QVariant(text);
}

// The fields of `tracks` that setTrackField() may change.
const QSet<QString>& trackFields() {
    static const QSet<QString> kFields = {
            QStringLiteral("title"),
            QStringLiteral("artist"),
            QStringLiteral("album"),
            QStringLiteral("genre"),
            QStringLiteral("label"),
            QStringLiteral("remixer"),
            QStringLiteral("composer"),
            QStringLiteral("year"),
            QStringLiteral("bpm"),
            QStringLiteral("key_text"),
            QStringLiteral("duration_ms"),
            QStringLiteral("rating"),
            QStringLiteral("comment"),
            QStringLiteral("color"),
            QStringLiteral("bitrate"),
            QStringLiteral("sample_rate"),
            QStringLiteral("file_size"),
            QStringLiteral("audio_hash"),
            QStringLiteral("date_added"),
            QStringLiteral("play_count"),
            QStringLiteral("last_played"),
    };
    return kFields;
}

// Layout version 1. Times are UTC in ISO 8601 text. Origins: see flxxx3db.h.
const char* const kSchemaV1[] = {
        // Small settings of the database itself (e.g. when rekordbox was read last).
        "CREATE TABLE meta ("
        " key TEXT PRIMARY KEY,"
        " value TEXT)",

        "CREATE TABLE tracks ("
        " id INTEGER PRIMARY KEY,"
        " uuid TEXT NOT NULL UNIQUE,"
        " title TEXT, artist TEXT, album TEXT, genre TEXT, label TEXT,"
        " remixer TEXT, composer TEXT, year INTEGER,"
        " bpm REAL, key_text TEXT, duration_ms INTEGER,"
        " rating INTEGER NOT NULL DEFAULT 0,"
        " comment TEXT, color INTEGER,"
        " bitrate INTEGER, sample_rate INTEGER, file_size INTEGER, audio_hash TEXT,"
        " date_added TEXT,"
        " play_count INTEGER NOT NULL DEFAULT 0, last_played TEXT,"
        " created TEXT NOT NULL, modified TEXT NOT NULL)",
        "CREATE INDEX tracks_audio_hash ON tracks(audio_hash)",

        // Who set a field of a track last, and when.
        "CREATE TABLE track_field_origins ("
        " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
        " field TEXT NOT NULL,"
        " origin TEXT NOT NULL,"
        " changed TEXT NOT NULL,"
        " PRIMARY KEY (track_id, field))",

        // Where a track lies on which device.
        "CREATE TABLE track_files ("
        " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
        " device TEXT NOT NULL,"
        " path TEXT NOT NULL,"
        " format TEXT,"
        " PRIMARY KEY (device, path))",
        "CREATE INDEX track_files_track ON track_files(track_id)",

        // The id of a track in another library (rekordbox ContentID, Mixxx library id).
        "CREATE TABLE track_sources ("
        " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
        " source TEXT NOT NULL,"
        " source_id TEXT NOT NULL,"
        " stamp TEXT,"
        " PRIMARY KEY (source, source_id))",
        "CREATE INDEX track_sources_track ON track_sources(track_id)",

        // kind: 0 memory cue, 1 hot cue, 2 loop. slot: hot cue A = 0, ...
        "CREATE TABLE cues ("
        " id INTEGER PRIMARY KEY,"
        " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
        " kind INTEGER NOT NULL,"
        " slot INTEGER NOT NULL DEFAULT -1,"
        " position_ms REAL NOT NULL,"
        " length_ms REAL NOT NULL DEFAULT 0,"
        " name TEXT, color INTEGER,"
        " origin TEXT NOT NULL, modified TEXT NOT NULL)",
        "CREATE INDEX cues_track ON cues(track_id)",

        "CREATE TABLE beatgrids ("
        " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
        " version TEXT, data BLOB NOT NULL,"
        " origin TEXT NOT NULL, modified TEXT NOT NULL)",

        "CREATE TABLE phrases ("
        " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
        " data TEXT NOT NULL,"
        " origin TEXT NOT NULL, modified TEXT NOT NULL)",

        // data: qCompress()ed.
        "CREATE TABLE waveforms ("
        " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
        " kind TEXT NOT NULL, data BLOB NOT NULL,"
        " origin TEXT NOT NULL, modified TEXT NOT NULL,"
        " PRIMARY KEY (track_id, kind))",

        "CREATE TABLE tags ("
        " id INTEGER PRIMARY KEY,"
        " grp TEXT NOT NULL DEFAULT '', name TEXT NOT NULL,"
        " UNIQUE (grp, name))",
        "CREATE TABLE track_tags ("
        " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
        " tag_id INTEGER NOT NULL REFERENCES tags(id) ON DELETE CASCADE,"
        " PRIMARY KEY (track_id, tag_id))",

        "CREATE TABLE playlists ("
        " id INTEGER PRIMARY KEY,"
        " uuid TEXT NOT NULL UNIQUE,"
        " parent_id INTEGER REFERENCES playlists(id) ON DELETE CASCADE,"
        " name TEXT NOT NULL,"
        " folder INTEGER NOT NULL DEFAULT 0,"
        " seq INTEGER NOT NULL DEFAULT 0,"
        " smart_rules TEXT,"
        " created TEXT NOT NULL, modified TEXT NOT NULL)",
        "CREATE INDEX playlists_parent ON playlists(parent_id)",
        "CREATE TABLE playlist_tracks ("
        " playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,"
        " seq INTEGER NOT NULL,"
        " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
        " PRIMARY KEY (playlist_id, seq))",
        "CREATE INDEX playlist_tracks_track ON playlist_tracks(track_id)",

        "CREATE TABLE history_sessions ("
        " id INTEGER PRIMARY KEY,"
        " device TEXT, started TEXT NOT NULL)",
        "CREATE TABLE history_tracks ("
        " session_id INTEGER NOT NULL REFERENCES history_sessions(id) ON DELETE CASCADE,"
        " seq INTEGER NOT NULL,"
        " track_id INTEGER REFERENCES tracks(id) ON DELETE SET NULL,"
        " played TEXT NOT NULL,"
        " PRIMARY KEY (session_id, seq))",

        // The change list, and which target already got which change.
        "CREATE TABLE changes ("
        " id INTEGER PRIMARY KEY,"
        " entity TEXT NOT NULL, entity_uuid TEXT,"
        " op TEXT NOT NULL, payload TEXT,"
        " origin TEXT NOT NULL, created TEXT NOT NULL)",
        "CREATE TABLE change_deliveries ("
        " change_id INTEGER NOT NULL REFERENCES changes(id) ON DELETE CASCADE,"
        " target TEXT NOT NULL,"
        " delivered TEXT NOT NULL,"
        " PRIMARY KEY (change_id, target))",
};

// Layout version 2: ids of playlists in other libraries, names of history sessions.
const char* const kSchemaV2[] = {
        "CREATE TABLE playlist_sources ("
        " playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,"
        " source TEXT NOT NULL,"
        " source_id TEXT NOT NULL,"
        " PRIMARY KEY (source, source_id))",
        "ALTER TABLE history_sessions ADD COLUMN name TEXT",
};

// Layout 3: where the analysis file of a source lies, and its name for the file (rekordbox: .../USBANLZ/.../ANLZ0000.DAT).
const char* const kSchemaV3[] = {
        "ALTER TABLE track_sources ADD COLUMN analysis_path TEXT",
        // The name the source gives the file (rekordbox: FileNameL, may differ from the path).
        "ALTER TABLE track_sources ADD COLUMN file_name TEXT",
};

} // namespace

QString Database::defaultPath(const UserSettingsPointer& pConfig) {
    return QDir(pConfig ? pConfig->getSettingsPath() : QString()).filePath(QStringLiteral("flxxx3.db"));
}

Database::Database() {
    static QAtomicInt s_counter;
    m_connectionName = QStringLiteral("FLXXX3Db-%1").arg(s_counter.fetchAndAddRelaxed(1));
}

Database::~Database() {
    close();
}

void Database::fail(const QString& error) const {
    m_lastError = error;
    kLogger.warning() << error;
}

bool Database::open(const QString& path, QString* pError) {
    close();
    QDir().mkpath(QFileInfo(path).absolutePath());
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_db.setDatabaseName(path);
    // Several connections (start, sync in the background): wait for each other.
    m_db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=10000"));
    bool ok = m_db.open();
    if (!ok) {
        fail(QStringLiteral("cannot open %1: %2").arg(path, m_db.lastError().text()));
    } else {
        // WAL: reading while writing, robust if the app is killed. Foreign keys: removing a
        // track removes its cues, files, ...
        ok = exec(QStringLiteral("PRAGMA journal_mode=WAL")) &&
                exec(QStringLiteral("PRAGMA foreign_keys=ON")) &&
                exec(QStringLiteral("PRAGMA synchronous=NORMAL")) && migrate();
    }
    if (!ok) {
        if (pError) {
            *pError = m_lastError;
        }
        close();
        return false;
    }
    return true;
}

void Database::close() {
    if (m_db.isValid()) {
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_connectionName);
    }
}

bool Database::isOpen() const {
    return m_db.isValid() && m_db.isOpen();
}

bool Database::exec(const QString& sql) {
    QSqlQuery query(m_db);
    if (!query.exec(sql)) {
        fail(QStringLiteral("%1: %2").arg(sql.left(60), query.lastError().text()));
        return false;
    }
    return true;
}

int Database::schemaVersion() const {
    QSqlQuery query(m_db);
    if (query.exec(QStringLiteral("PRAGMA user_version")) && query.next()) {
        return query.value(0).toInt();
    }
    return -1;
}

bool Database::migrate() {
    const int version = schemaVersion();
    if (version < 0) {
        fail(QStringLiteral("cannot read the layout version"));
        return false;
    }
    if (version > kSchemaVersion) {
        // Made by a newer FLXXX3: do not touch it.
        fail(QStringLiteral("flxxx3.db has layout %1, this FLXXX3 knows up to %2")
                        .arg(version)
                        .arg(kSchemaVersion));
        return false;
    }
    if (version == kSchemaVersion) {
        return true;
    }
    if (!begin()) {
        return false;
    }
    if (version < 1) {
        for (const char* sql : kSchemaV1) {
            if (!exec(QString::fromUtf8(sql))) {
                rollback();
                return false;
            }
        }
    }
    if (version < 2) {
        for (const char* sql : kSchemaV2) {
            if (!exec(QString::fromUtf8(sql))) {
                rollback();
                return false;
            }
        }
    }
    if (version < 3) {
        for (const char* sql : kSchemaV3) {
            if (!exec(QString::fromUtf8(sql))) {
                rollback();
                return false;
            }
        }
    }
    // Later layouts: if (version < 4) { ... }
    if (!exec(QStringLiteral("PRAGMA user_version=%1").arg(kSchemaVersion)) || !commit()) {
        rollback();
        return false;
    }
    kLogger.info() << "flxxx3.db layout" << version << "->" << kSchemaVersion;
    return true;
}

bool Database::begin() {
    if (!m_db.transaction()) {
        fail(QStringLiteral("begin: ") + m_db.lastError().text());
        return false;
    }
    return true;
}

bool Database::commit() {
    if (!m_db.commit()) {
        fail(QStringLiteral("commit: ") + m_db.lastError().text());
        return false;
    }
    return true;
}

void Database::rollback() {
    m_db.rollback();
}

// ---- Tracks ----

bool Database::saveTrack(Track* pTrack) {
    if (!pTrack) {
        return false;
    }
    const QString now = nowUtc();
    QSqlQuery query(m_db);
    const bool insert = pTrack->id <= 0;
    if (insert) {
        if (pTrack->uuid.isEmpty()) {
            pTrack->uuid = newUuid();
        }
        query.prepare(QStringLiteral(
                "INSERT INTO tracks (uuid, title, artist, album, genre, label, remixer, "
                "composer, year, bpm, key_text, duration_ms, rating, comment, color, bitrate, "
                "sample_rate, file_size, audio_hash, date_added, play_count, last_played, "
                "created, modified) VALUES (:uuid, :title, :artist, :album, :genre, :label, "
                ":remixer, :composer, :year, :bpm, :key_text, :duration_ms, :rating, :comment, "
                ":color, :bitrate, :sample_rate, :file_size, :audio_hash, :date_added, "
                ":play_count, :last_played, :now, :now)"));
        query.bindValue(QStringLiteral(":uuid"), pTrack->uuid);
    } else {
        query.prepare(QStringLiteral(
                "UPDATE tracks SET title=:title, artist=:artist, album=:album, genre=:genre, "
                "label=:label, remixer=:remixer, composer=:composer, year=:year, bpm=:bpm, "
                "key_text=:key_text, duration_ms=:duration_ms, rating=:rating, "
                "comment=:comment, color=:color, bitrate=:bitrate, sample_rate=:sample_rate, "
                "file_size=:file_size, audio_hash=:audio_hash, date_added=:date_added, "
                "play_count=:play_count, last_played=:last_played, modified=:now "
                "WHERE id=:id"));
        query.bindValue(QStringLiteral(":id"), pTrack->id);
    }
    query.bindValue(QStringLiteral(":title"), nullIfEmpty(pTrack->title));
    query.bindValue(QStringLiteral(":artist"), nullIfEmpty(pTrack->artist));
    query.bindValue(QStringLiteral(":album"), nullIfEmpty(pTrack->album));
    query.bindValue(QStringLiteral(":genre"), nullIfEmpty(pTrack->genre));
    query.bindValue(QStringLiteral(":label"), nullIfEmpty(pTrack->label));
    query.bindValue(QStringLiteral(":remixer"), nullIfEmpty(pTrack->remixer));
    query.bindValue(QStringLiteral(":composer"), nullIfEmpty(pTrack->composer));
    query.bindValue(QStringLiteral(":year"), pTrack->year > 0 ? QVariant(pTrack->year) : QVariant());
    query.bindValue(QStringLiteral(":bpm"), pTrack->bpm > 0 ? QVariant(pTrack->bpm) : QVariant());
    query.bindValue(QStringLiteral(":key_text"), nullIfEmpty(pTrack->keyText));
    query.bindValue(QStringLiteral(":duration_ms"),
            pTrack->durationMs > 0 ? QVariant(pTrack->durationMs) : QVariant());
    query.bindValue(QStringLiteral(":rating"), pTrack->rating);
    query.bindValue(QStringLiteral(":comment"), nullIfEmpty(pTrack->comment));
    query.bindValue(QStringLiteral(":color"), pTrack->color.isValid() ? pTrack->color : QVariant());
    query.bindValue(QStringLiteral(":bitrate"),
            pTrack->bitrate > 0 ? QVariant(pTrack->bitrate) : QVariant());
    query.bindValue(QStringLiteral(":sample_rate"),
            pTrack->sampleRate > 0 ? QVariant(pTrack->sampleRate) : QVariant());
    query.bindValue(QStringLiteral(":file_size"),
            pTrack->fileSize > 0 ? QVariant(pTrack->fileSize) : QVariant());
    query.bindValue(QStringLiteral(":audio_hash"), nullIfEmpty(pTrack->audioHash));
    query.bindValue(QStringLiteral(":date_added"), nullIfEmpty(pTrack->dateAdded));
    query.bindValue(QStringLiteral(":play_count"), pTrack->playCount);
    query.bindValue(QStringLiteral(":last_played"), nullIfEmpty(pTrack->lastPlayed));
    query.bindValue(QStringLiteral(":now"), now);
    if (!query.exec()) {
        fail(QStringLiteral("saveTrack: ") + query.lastError().text());
        return false;
    }
    if (insert) {
        pTrack->id = query.lastInsertId().toLongLong();
    }
    return true;
}

std::optional<Database::Track> Database::track(qint64 trackId) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT id, uuid, title, artist, album, genre, label, remixer, composer, year, bpm, "
            "key_text, duration_ms, rating, comment, color, bitrate, sample_rate, file_size, "
            "audio_hash, date_added, play_count, last_played FROM tracks WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), trackId);
    if (!query.exec() || !query.next()) {
        return std::nullopt;
    }
    Track t;
    t.id = query.value(0).toLongLong();
    t.uuid = query.value(1).toString();
    t.title = query.value(2).toString();
    t.artist = query.value(3).toString();
    t.album = query.value(4).toString();
    t.genre = query.value(5).toString();
    t.label = query.value(6).toString();
    t.remixer = query.value(7).toString();
    t.composer = query.value(8).toString();
    t.year = query.value(9).toInt();
    t.bpm = query.value(10).toDouble();
    t.keyText = query.value(11).toString();
    t.durationMs = query.value(12).toLongLong();
    t.rating = query.value(13).toInt();
    t.comment = query.value(14).toString();
    t.color = query.value(15).isNull() ? QVariant() : QVariant(query.value(15).toInt());
    t.bitrate = query.value(16).toInt();
    t.sampleRate = query.value(17).toInt();
    t.fileSize = query.value(18).toLongLong();
    t.audioHash = query.value(19).toString();
    t.dateAdded = query.value(20).toString();
    t.playCount = query.value(21).toInt();
    t.lastPlayed = query.value(22).toString();
    return t;
}

bool Database::removeTrack(qint64 trackId) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("DELETE FROM tracks WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), trackId);
    if (!query.exec()) {
        fail(QStringLiteral("removeTrack: ") + query.lastError().text());
        return false;
    }
    return true;
}

int Database::trackCount() const {
    QSqlQuery query(m_db);
    if (query.exec(QStringLiteral("SELECT COUNT(*) FROM tracks")) && query.next()) {
        return query.value(0).toInt();
    }
    return 0;
}

QString Database::uuidOfTrack(qint64 trackId) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT uuid FROM tracks WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), trackId);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return QString();
}

bool Database::setTrackField(qint64 trackId,
        const QString& field,
        const QVariant& value,
        const QString& origin) {
    if (!trackFields().contains(field)) {
        fail(QStringLiteral("setTrackField: unknown field ") + field);
        return false;
    }
    const QString now = nowUtc();
    QSqlQuery query(m_db);
    // The field name comes from the fixed list above, never from outside.
    query.prepare(QStringLiteral("UPDATE tracks SET %1=:value, modified=:now WHERE id=:id")
                    .arg(field));
    query.bindValue(QStringLiteral(":value"), value);
    query.bindValue(QStringLiteral(":now"), now);
    query.bindValue(QStringLiteral(":id"), trackId);
    if (!query.exec() || query.numRowsAffected() != 1) {
        fail(QStringLiteral("setTrackField: ") + query.lastError().text());
        return false;
    }
    QSqlQuery originQuery(m_db);
    originQuery.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO track_field_origins (track_id, field, origin, changed) "
            "VALUES (:id, :field, :origin, :now)"));
    originQuery.bindValue(QStringLiteral(":id"), trackId);
    originQuery.bindValue(QStringLiteral(":field"), field);
    originQuery.bindValue(QStringLiteral(":origin"), origin);
    originQuery.bindValue(QStringLiteral(":now"), now);
    if (!originQuery.exec()) {
        fail(QStringLiteral("setTrackField: ") + originQuery.lastError().text());
        return false;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("field"), field);
    payload.insert(QStringLiteral("value"), QJsonValue::fromVariant(value));
    return logChange(QStringLiteral("track"), uuidOfTrack(trackId), QStringLiteral("set"), payload, origin);
}

QString Database::fieldOrigin(qint64 trackId, const QString& field) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT origin FROM track_field_origins WHERE track_id=:id AND field=:field"));
    query.bindValue(QStringLiteral(":id"), trackId);
    query.bindValue(QStringLiteral(":field"), field);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return QString();
}

// ---- Files ----

bool Database::setTrackFile(qint64 trackId,
        const QString& device,
        const QString& path,
        const QString& format) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO track_files (track_id, device, path, format) "
            "VALUES (:id, :device, :path, :format)"));
    query.bindValue(QStringLiteral(":id"), trackId);
    query.bindValue(QStringLiteral(":device"), device);
    query.bindValue(QStringLiteral(":path"), path);
    query.bindValue(QStringLiteral(":format"), nullIfEmpty(format));
    if (!query.exec()) {
        fail(QStringLiteral("setTrackFile: ") + query.lastError().text());
        return false;
    }
    return true;
}

qint64 Database::trackIdForFile(const QString& device, const QString& path) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT track_id FROM track_files WHERE device=:device AND path=:path"));
    query.bindValue(QStringLiteral(":device"), device);
    query.bindValue(QStringLiteral(":path"), path);
    if (query.exec() && query.next()) {
        return query.value(0).toLongLong();
    }
    return 0;
}

QString Database::trackFile(qint64 trackId, const QString& device) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT path FROM track_files WHERE track_id=:id AND device=:device LIMIT 1"));
    query.bindValue(QStringLiteral(":id"), trackId);
    query.bindValue(QStringLiteral(":device"), device);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return QString();
}

// ---- Sources ----

bool Database::setTrackSource(qint64 trackId,
        const QString& source,
        const QString& sourceId,
        const QString& stamp) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO track_sources (track_id, source, source_id, stamp) "
            "VALUES (:id, :source, :sourceId, :stamp)"));
    query.bindValue(QStringLiteral(":id"), trackId);
    query.bindValue(QStringLiteral(":source"), source);
    query.bindValue(QStringLiteral(":sourceId"), sourceId);
    query.bindValue(QStringLiteral(":stamp"), nullIfEmpty(stamp));
    if (!query.exec()) {
        fail(QStringLiteral("setTrackSource: ") + query.lastError().text());
        return false;
    }
    return true;
}

qint64 Database::trackIdForSource(const QString& source, const QString& sourceId) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT track_id FROM track_sources WHERE source=:source AND source_id=:sourceId"));
    query.bindValue(QStringLiteral(":source"), source);
    query.bindValue(QStringLiteral(":sourceId"), sourceId);
    if (query.exec() && query.next()) {
        return query.value(0).toLongLong();
    }
    return 0;
}

QString Database::sourceStamp(const QString& source, const QString& sourceId) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT stamp FROM track_sources WHERE source=:source AND source_id=:sourceId"));
    query.bindValue(QStringLiteral(":source"), source);
    query.bindValue(QStringLiteral(":sourceId"), sourceId);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return QString();
}

// ---- Analysis ----

QList<Database::Cue> Database::cues(qint64 trackId) const {
    QList<Cue> result;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT kind, slot, position_ms, length_ms, name, color FROM cues "
            "WHERE track_id=:id ORDER BY kind, slot, position_ms"));
    query.bindValue(QStringLiteral(":id"), trackId);
    if (!query.exec()) {
        return result;
    }
    while (query.next()) {
        Cue cue;
        cue.kind = static_cast<Cue::Kind>(query.value(0).toInt());
        cue.slot = query.value(1).toInt();
        cue.positionMs = query.value(2).toDouble();
        cue.lengthMs = query.value(3).toDouble();
        cue.name = query.value(4).toString();
        cue.color = query.value(5).isNull() ? QVariant() : QVariant(query.value(5).toInt());
        result.append(cue);
    }
    return result;
}

bool Database::setCues(qint64 trackId, const QList<Cue>& cues, const QString& origin) {
    QSqlQuery remove(m_db);
    remove.prepare(QStringLiteral("DELETE FROM cues WHERE track_id=:id"));
    remove.bindValue(QStringLiteral(":id"), trackId);
    if (!remove.exec()) {
        fail(QStringLiteral("setCues: ") + remove.lastError().text());
        return false;
    }
    const QString now = nowUtc();
    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
            "INSERT INTO cues (track_id, kind, slot, position_ms, length_ms, name, color, "
            "origin, modified) VALUES (:id, :kind, :slot, :pos, :len, :name, :color, :origin, "
            ":now)"));
    for (const Cue& cue : cues) {
        insert.bindValue(QStringLiteral(":id"), trackId);
        insert.bindValue(QStringLiteral(":kind"), static_cast<int>(cue.kind));
        insert.bindValue(QStringLiteral(":slot"), cue.slot);
        insert.bindValue(QStringLiteral(":pos"), cue.positionMs);
        insert.bindValue(QStringLiteral(":len"), cue.lengthMs);
        insert.bindValue(QStringLiteral(":name"), nullIfEmpty(cue.name));
        insert.bindValue(QStringLiteral(":color"), cue.color.isValid() ? cue.color : QVariant());
        insert.bindValue(QStringLiteral(":origin"), origin);
        insert.bindValue(QStringLiteral(":now"), now);
        if (!insert.exec()) {
            fail(QStringLiteral("setCues: ") + insert.lastError().text());
            return false;
        }
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("count"), static_cast<int>(cues.size()));
    return logChange(QStringLiteral("cues"), uuidOfTrack(trackId), QStringLiteral("set"), payload, origin);
}

bool Database::setBeatgrid(qint64 trackId,
        const QByteArray& data,
        const QString& version,
        const QString& origin) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO beatgrids (track_id, version, data, origin, modified) "
            "VALUES (:id, :version, :data, :origin, :now)"));
    query.bindValue(QStringLiteral(":id"), trackId);
    query.bindValue(QStringLiteral(":version"), nullIfEmpty(version));
    query.bindValue(QStringLiteral(":data"), data);
    query.bindValue(QStringLiteral(":origin"), origin);
    query.bindValue(QStringLiteral(":now"), nowUtc());
    if (!query.exec()) {
        fail(QStringLiteral("setBeatgrid: ") + query.lastError().text());
        return false;
    }
    return true;
}

QByteArray Database::beatgrid(qint64 trackId, QString* pVersion, QString* pOrigin) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT data, version, origin FROM beatgrids WHERE track_id=:id"));
    query.bindValue(QStringLiteral(":id"), trackId);
    if (query.exec() && query.next()) {
        if (pVersion) {
            *pVersion = query.value(1).toString();
        }
        if (pOrigin) {
            *pOrigin = query.value(2).toString();
        }
        return query.value(0).toByteArray();
    }
    return QByteArray();
}

bool Database::setPhrases(qint64 trackId, const QJsonObject& phrases, const QString& origin) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO phrases (track_id, data, origin, modified) "
            "VALUES (:id, :data, :origin, :now)"));
    query.bindValue(QStringLiteral(":id"), trackId);
    query.bindValue(QStringLiteral(":data"),
            QString::fromUtf8(QJsonDocument(phrases).toJson(QJsonDocument::Compact)));
    query.bindValue(QStringLiteral(":origin"), origin);
    query.bindValue(QStringLiteral(":now"), nowUtc());
    if (!query.exec()) {
        fail(QStringLiteral("setPhrases: ") + query.lastError().text());
        return false;
    }
    return true;
}

QJsonObject Database::phrases(qint64 trackId) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT data FROM phrases WHERE track_id=:id"));
    query.bindValue(QStringLiteral(":id"), trackId);
    if (query.exec() && query.next()) {
        return QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object();
    }
    return QJsonObject();
}

bool Database::setWaveform(qint64 trackId,
        const QString& kind,
        const QByteArray& data,
        const QString& origin) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO waveforms (track_id, kind, data, origin, modified) "
            "VALUES (:id, :kind, :data, :origin, :now)"));
    query.bindValue(QStringLiteral(":id"), trackId);
    query.bindValue(QStringLiteral(":kind"), kind);
    query.bindValue(QStringLiteral(":data"), qCompress(data));
    query.bindValue(QStringLiteral(":origin"), origin);
    query.bindValue(QStringLiteral(":now"), nowUtc());
    if (!query.exec()) {
        fail(QStringLiteral("setWaveform: ") + query.lastError().text());
        return false;
    }
    return true;
}

QByteArray Database::waveform(qint64 trackId, const QString& kind) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT data FROM waveforms WHERE track_id=:id AND kind=:kind"));
    query.bindValue(QStringLiteral(":id"), trackId);
    query.bindValue(QStringLiteral(":kind"), kind);
    if (query.exec() && query.next()) {
        return qUncompress(query.value(0).toByteArray());
    }
    return QByteArray();
}

// ---- My Tags ----

qint64 Database::tagId(const QString& group, const QString& name, bool create) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT id FROM tags WHERE grp=:grp AND name=:name"));
    query.bindValue(QStringLiteral(":grp"), group);
    query.bindValue(QStringLiteral(":name"), name);
    if (query.exec() && query.next()) {
        return query.value(0).toLongLong();
    }
    if (!create) {
        return 0;
    }
    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral("INSERT INTO tags (grp, name) VALUES (:grp, :name)"));
    insert.bindValue(QStringLiteral(":grp"), group);
    insert.bindValue(QStringLiteral(":name"), name);
    if (!insert.exec()) {
        fail(QStringLiteral("tagId: ") + insert.lastError().text());
        return 0;
    }
    return insert.lastInsertId().toLongLong();
}

bool Database::setTrackTags(qint64 trackId, const QList<qint64>& tagIds) {
    QSqlQuery remove(m_db);
    remove.prepare(QStringLiteral("DELETE FROM track_tags WHERE track_id=:id"));
    remove.bindValue(QStringLiteral(":id"), trackId);
    if (!remove.exec()) {
        fail(QStringLiteral("setTrackTags: ") + remove.lastError().text());
        return false;
    }
    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO track_tags (track_id, tag_id) VALUES (:id, :tag)"));
    for (const qint64 tag : tagIds) {
        insert.bindValue(QStringLiteral(":id"), trackId);
        insert.bindValue(QStringLiteral(":tag"), tag);
        if (!insert.exec()) {
            fail(QStringLiteral("setTrackTags: ") + insert.lastError().text());
            return false;
        }
    }
    return true;
}

QList<qint64> Database::trackTags(qint64 trackId) const {
    QList<qint64> result;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT tag_id FROM track_tags WHERE track_id=:id"));
    query.bindValue(QStringLiteral(":id"), trackId);
    if (query.exec()) {
        while (query.next()) {
            result.append(query.value(0).toLongLong());
        }
    }
    return result;
}

// ---- Playlists ----

bool Database::savePlaylist(Playlist* pPlaylist) {
    if (!pPlaylist) {
        return false;
    }
    const QString now = nowUtc();
    QSqlQuery query(m_db);
    const bool insert = pPlaylist->id <= 0;
    if (insert) {
        if (pPlaylist->uuid.isEmpty()) {
            pPlaylist->uuid = newUuid();
        }
        query.prepare(QStringLiteral(
                "INSERT INTO playlists (uuid, parent_id, name, folder, seq, smart_rules, "
                "created, modified) VALUES (:uuid, :parent, :name, :folder, :seq, :smart, "
                ":now, :now)"));
        query.bindValue(QStringLiteral(":uuid"), pPlaylist->uuid);
    } else {
        query.prepare(QStringLiteral(
                "UPDATE playlists SET parent_id=:parent, name=:name, folder=:folder, seq=:seq, "
                "smart_rules=:smart, modified=:now WHERE id=:id"));
        query.bindValue(QStringLiteral(":id"), pPlaylist->id);
    }
    query.bindValue(QStringLiteral(":parent"),
            pPlaylist->parentId > 0 ? QVariant(pPlaylist->parentId) : QVariant());
    query.bindValue(QStringLiteral(":name"), pPlaylist->name);
    query.bindValue(QStringLiteral(":folder"), pPlaylist->folder ? 1 : 0);
    query.bindValue(QStringLiteral(":seq"), pPlaylist->seq);
    query.bindValue(QStringLiteral(":smart"), nullIfEmpty(pPlaylist->smartRules));
    query.bindValue(QStringLiteral(":now"), now);
    if (!query.exec()) {
        fail(QStringLiteral("savePlaylist: ") + query.lastError().text());
        return false;
    }
    if (insert) {
        pPlaylist->id = query.lastInsertId().toLongLong();
    }
    return true;
}

bool Database::removePlaylist(qint64 playlistId) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("DELETE FROM playlists WHERE id=:id"));
    query.bindValue(QStringLiteral(":id"), playlistId);
    if (!query.exec()) {
        fail(QStringLiteral("removePlaylist: ") + query.lastError().text());
        return false;
    }
    return true;
}

QList<Database::Playlist> Database::playlists() const {
    QList<Playlist> result;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral(
                "SELECT id, uuid, parent_id, name, folder, seq, smart_rules FROM playlists "
                "ORDER BY parent_id, seq, id"))) {
        return result;
    }
    while (query.next()) {
        Playlist p;
        p.id = query.value(0).toLongLong();
        p.uuid = query.value(1).toString();
        p.parentId = query.value(2).toLongLong();
        p.name = query.value(3).toString();
        p.folder = query.value(4).toInt() != 0;
        p.seq = query.value(5).toInt();
        p.smartRules = query.value(6).toString();
        result.append(p);
    }
    return result;
}

bool Database::setPlaylistTracks(qint64 playlistId, const QList<qint64>& trackIds) {
    QSqlQuery remove(m_db);
    remove.prepare(QStringLiteral("DELETE FROM playlist_tracks WHERE playlist_id=:id"));
    remove.bindValue(QStringLiteral(":id"), playlistId);
    if (!remove.exec()) {
        fail(QStringLiteral("setPlaylistTracks: ") + remove.lastError().text());
        return false;
    }
    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
            "INSERT INTO playlist_tracks (playlist_id, seq, track_id) VALUES (:id, :seq, :track)"));
    int seq = 0;
    for (const qint64 trackId : trackIds) {
        insert.bindValue(QStringLiteral(":id"), playlistId);
        insert.bindValue(QStringLiteral(":seq"), seq++);
        insert.bindValue(QStringLiteral(":track"), trackId);
        if (!insert.exec()) {
            fail(QStringLiteral("setPlaylistTracks: ") + insert.lastError().text());
            return false;
        }
    }
    return true;
}

QList<qint64> Database::playlistTracks(qint64 playlistId) const {
    QList<qint64> result;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT track_id FROM playlist_tracks WHERE playlist_id=:id ORDER BY seq"));
    query.bindValue(QStringLiteral(":id"), playlistId);
    if (query.exec()) {
        while (query.next()) {
            result.append(query.value(0).toLongLong());
        }
    }
    return result;
}

bool Database::setPlaylistSource(
        qint64 playlistId, const QString& source, const QString& sourceId) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO playlist_sources (playlist_id, source, source_id) "
            "VALUES (:id, :source, :sourceId)"));
    query.bindValue(QStringLiteral(":id"), playlistId);
    query.bindValue(QStringLiteral(":source"), source);
    query.bindValue(QStringLiteral(":sourceId"), sourceId);
    if (!query.exec()) {
        fail(QStringLiteral("setPlaylistSource: ") + query.lastError().text());
        return false;
    }
    return true;
}

qint64 Database::playlistIdForSource(const QString& source, const QString& sourceId) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "SELECT playlist_id FROM playlist_sources WHERE source=:source AND "
            "source_id=:sourceId"));
    query.bindValue(QStringLiteral(":source"), source);
    query.bindValue(QStringLiteral(":sourceId"), sourceId);
    if (query.exec() && query.next()) {
        return query.value(0).toLongLong();
    }
    return 0;
}

// ---- History ----

qint64 Database::startHistorySession(
        const QString& device, const QString& name, const QString& started) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT INTO history_sessions (device, name, started) VALUES (:device, :name, :now)"));
    query.bindValue(QStringLiteral(":device"), nullIfEmpty(device));
    query.bindValue(QStringLiteral(":name"), nullIfEmpty(name));
    query.bindValue(QStringLiteral(":now"), started.isEmpty() ? nowUtc() : started);
    if (!query.exec()) {
        fail(QStringLiteral("startHistorySession: ") + query.lastError().text());
        return 0;
    }
    return query.lastInsertId().toLongLong();
}

bool Database::addHistoryTrack(qint64 sessionId, qint64 trackId, const QString& played) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT INTO history_tracks (session_id, seq, track_id, played) VALUES (:session, "
            "(SELECT COALESCE(MAX(seq), -1) + 1 FROM history_tracks WHERE session_id=:session), "
            ":track, :now)"));
    query.bindValue(QStringLiteral(":session"), sessionId);
    query.bindValue(QStringLiteral(":track"), trackId > 0 ? QVariant(trackId) : QVariant());
    query.bindValue(QStringLiteral(":now"), played.isEmpty() ? nowUtc() : played);
    if (!query.exec()) {
        fail(QStringLiteral("addHistoryTrack: ") + query.lastError().text());
        return false;
    }
    return true;
}

// ---- Change list ----

bool Database::logChange(const QString& entity,
        const QString& entityUuid,
        const QString& op,
        const QJsonObject& payload,
        const QString& origin) {
    if (!m_changeLogging) {
        return true;
    }
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT INTO changes (entity, entity_uuid, op, payload, origin, created) "
            "VALUES (:entity, :uuid, :op, :payload, :origin, :now)"));
    query.bindValue(QStringLiteral(":entity"), entity);
    query.bindValue(QStringLiteral(":uuid"), nullIfEmpty(entityUuid));
    query.bindValue(QStringLiteral(":op"), op);
    query.bindValue(QStringLiteral(":payload"),
            QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
    query.bindValue(QStringLiteral(":origin"), origin);
    query.bindValue(QStringLiteral(":now"), nowUtc());
    if (!query.exec()) {
        fail(QStringLiteral("logChange: ") + query.lastError().text());
        return false;
    }
    return true;
}

QList<Database::Change> Database::pendingChanges(const QString& target) const {
    QList<Change> result;
    QSqlQuery query(m_db);
    // A change never goes back to where it came from.
    query.prepare(QStringLiteral(
            "SELECT id, entity, entity_uuid, op, payload, origin, created FROM changes c "
            "WHERE c.origin != :target AND NOT EXISTS (SELECT 1 FROM change_deliveries d "
            "WHERE d.change_id = c.id AND d.target = :target) ORDER BY id"));
    query.bindValue(QStringLiteral(":target"), target);
    if (!query.exec()) {
        return result;
    }
    while (query.next()) {
        Change c;
        c.id = query.value(0).toLongLong();
        c.entity = query.value(1).toString();
        c.entityUuid = query.value(2).toString();
        c.op = query.value(3).toString();
        c.payload = QJsonDocument::fromJson(query.value(4).toString().toUtf8()).object();
        c.origin = query.value(5).toString();
        c.created = query.value(6).toString();
        result.append(c);
    }
    return result;
}

bool Database::markDelivered(const QString& target, const QList<qint64>& changeIds) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO change_deliveries (change_id, target, delivered) "
            "VALUES (:id, :target, :now)"));
    const QString now = nowUtc();
    for (const qint64 id : changeIds) {
        query.bindValue(QStringLiteral(":id"), id);
        query.bindValue(QStringLiteral(":target"), target);
        query.bindValue(QStringLiteral(":now"), now);
        if (!query.exec()) {
            fail(QStringLiteral("markDelivered: ") + query.lastError().text());
            return false;
        }
    }
    return true;
}

// ---- Meta ----

QString Database::meta(const QString& key) const {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT value FROM meta WHERE key=:key"));
    query.bindValue(QStringLiteral(":key"), key);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return QString();
}

bool Database::setMeta(const QString& key, const QString& value) {
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("INSERT OR REPLACE INTO meta (key, value) VALUES (:key, :value)"));
    query.bindValue(QStringLiteral(":key"), key);
    query.bindValue(QStringLiteral(":value"), value);
    if (!query.exec()) {
        fail(QStringLiteral("setMeta: ") + query.lastError().text());
        return false;
    }
    return true;
}

} // namespace flxxx3db
} // namespace mixxx
