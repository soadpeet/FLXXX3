// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include "qml/flxxx3dbimport.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QUrl>
#include <algorithm>
#include <functional>
#include <tuple>

#include "library/dao/analysisdao.h"
#include "library/flxxx3/flxxx3db.h"
#include "library/rekordbox/rekordboxfeature.h"
#include "track/beats.h"
#include "track/cueinfo.h"
#include "track/track.h"
#include "util/db/dbconnectionpooled.h"
#include "util/db/dbconnectionpooler.h"
#include "util/logger.h"
#include "waveform/waveform.h"
#include "waveform/waveformfactory.h"
#ifdef FLXXX3_REKORDBOX_DB
#include "qml/rekordboxmasterdb.h"
#endif

namespace mixxx {
namespace flxxx3db {

namespace {

const Logger kLogger("FLXXX3Db");

const QString kDevicePc = QStringLiteral("pc");
const QString kSourceRekordbox = QStringLiteral("rekordbox");
const QString kSourceMixxx = QStringLiteral("mixxx");
const QString kOriginFlxxx3 = QStringLiteral("flxxx3");
const QString kWaveformSummary = QStringLiteral("summary"); // Mixxx waveform summary format

// rekordbox track colours 1..8 (Pink, Red, Orange, Yellow, Green, Aqua, Blue, Purple), as
// FLXXX3 shows them (see QmlPcSyncProxy).
constexpr int kRekordboxColors[] = {
        0xf870f8, 0xf02828, 0xff8c00, 0xf0dc00, 0x30d040, 0x20d0d0, 0x3070ff, 0x9640e0};

// Paths are compared like the file system does: on Windows without case.
QString pathKey(const QString& path) {
    const QString clean = QDir::fromNativeSeparators(path);
#ifdef Q_OS_WIN
    return clean.toLower();
#else
    return clean;
#endif
}

QJsonObject readJsonFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

QString text(const QJsonObject& row, const char* key) {
    return row.value(QLatin1String(key)).toString();
}
qint64 number(const QJsonObject& row, const char* key) {
    const QJsonValue v = row.value(QLatin1String(key));
    return v.isString() ? v.toString().toLongLong() : static_cast<qint64>(v.toDouble());
}
// rekordbox ids are big numbers in text columns or integers: always as text.
QString idOf(const QJsonObject& row, const char* key) {
    const QJsonValue v = row.value(QLatin1String(key));
    return v.isString() ? v.toString() : QString::number(static_cast<qint64>(v.toDouble()));
}

// rekordbox cue kind -> hot cue slot (A = 0); -1 for memory cues. Kinds: 1-3 = A-C,
// 5-11 = D-J (4 is not used).
int hotCueSlot(int kind) {
    if (kind >= 1 && kind <= 3) {
        return kind - 1;
    }
    if (kind >= 5 && kind <= 11) {
        return kind - 2;
    }
    return -1;
}
// ... and back.
int rekordboxCueKind(int slot) {
    if (slot >= 0 && slot <= 2) {
        return slot + 1;
    }
    if (slot >= 3 && slot <= 9) {
        return slot + 2;
    }
    return -1; // no hot cue of rekordbox
}

TrackPointer temporaryTrack(const QString& location, int sampleRate, int bitrate, double seconds) {
    TrackPointer track = Track::newTemporary(location);
    track->setAudioProperties(mixxx::audio::ChannelCount(2),
            mixxx::audio::SampleRate(sampleRate > 0 ? sampleRate : 44100),
            mixxx::audio::Bitrate(bitrate > 0 ? bitrate : 0),
            mixxx::Duration::fromSeconds(seconds));
    return track;
}

// rekordbox source id -> (track id, stamp)
struct Known {
    qint64 trackId = 0;
    QString stamp;
    QString analysisPath;
    QString fileName;
};
QHash<QString, Known> knownSources(const Database& db, const QString& source) {
    QHash<QString, Known> known;
    QSqlQuery query(db.database());
    query.prepare(QStringLiteral(
            "SELECT source_id, track_id, stamp, analysis_path, file_name FROM track_sources "
            "WHERE source = :source"));
    query.bindValue(QStringLiteral(":source"), source);
    if (query.exec()) {
        while (query.next()) {
            known.insert(query.value(0).toString(),
                    Known{query.value(1).toLongLong(),
                            query.value(2).toString(),
                            query.value(3).toString(),
                            query.value(4).toString()});
        }
    }
    return known;
}

#ifdef FLXXX3_REKORDBOX_DB
// The track of a row of djmdContent (see RekordboxMasterDb::readForImport()).
Database::Track trackOfRow(const QJsonObject& row) {
    Database::Track t;
    t.uuid = text(row, "UUID");
    t.title = text(row, "Title");
    t.artist = text(row, "Artist");
    t.album = text(row, "Album");
    t.genre = text(row, "Genre");
    t.label = text(row, "Label");
    t.remixer = text(row, "Remixer");
    t.composer = text(row, "Composer");
    t.year = static_cast<int>(number(row, "ReleaseYear"));
    t.bpm = number(row, "BPM") / 100.0;
    t.keyText = text(row, "KeyText");
    t.durationMs = number(row, "Length") * 1000;
    t.rating = static_cast<int>(std::clamp<qint64>(number(row, "Rating"), 0, 5));
    t.comment = text(row, "Commnt");
    const qint64 color = number(row, "ColorID");
    if (color >= 1 && color <= 8) {
        t.color = kRekordboxColors[color - 1];
    }
    t.bitrate = static_cast<int>(number(row, "BitRate"));
    t.sampleRate = static_cast<int>(number(row, "SampleRate"));
    t.fileSize = number(row, "FileSize");
    t.dateAdded = text(row, "StockDate");
    if (t.dateAdded.isEmpty()) {
        t.dateAdded = text(row, "DateCreated");
    }
    if (t.dateAdded.isEmpty()) {
        t.dateAdded = text(row, "created_at");
    }
    t.playCount = static_cast<int>(number(row, "DJPlayCount"));
    return t;
}

Database::Cue cueOfRow(const QJsonObject& row) {
    const int kind = static_cast<int>(number(row, "Kind"));
    const qint64 inMs = number(row, "InMsec");
    const qint64 outMs = number(row, "OutMsec");
    Database::Cue cue;
    cue.positionMs = static_cast<double>(inMs);
    cue.lengthMs = outMs > 0 && outMs > inMs ? static_cast<double>(outMs - inMs) : 0.0;
    cue.name = text(row, "Comment");
    // The colour of rekordbox (its code; 0: none).
    cue.color = RekordboxFeature::hotCueColorOfCode(static_cast<int>(number(row, "ColorTableIndex")));
    const int slot = hotCueSlot(kind);
    if (slot >= 0) {
        cue.kind = Database::Cue::Kind::Hot;
        cue.slot = slot;
    } else {
        cue.kind = cue.lengthMs > 0 ? Database::Cue::Kind::Loop : Database::Cue::Kind::Memory;
        cue.slot = -1;
    }
    return cue;
}

// The analysis file and rekordbox's name of the file (FileNameL).
bool setSourceFiles(const Database& db,
        const QString& content,
        const QString& analysisPath,
        const QString& fileName) {
    QSqlQuery query(db.database());
    query.prepare(QStringLiteral(
            "UPDATE track_sources SET analysis_path = :path, file_name = :name "
            "WHERE source = 'rekordbox' AND source_id = :id"));
    query.bindValue(QStringLiteral(":path"),
            analysisPath.isEmpty() ? QVariant() : QVariant(analysisPath));
    query.bindValue(QStringLiteral(":name"), fileName.isEmpty() ? QVariant() : QVariant(fileName));
    query.bindValue(QStringLiteral(":id"), content);
    return query.exec();
}

bool uuidTaken(const Database& db, const QString& uuid) {
    QSqlQuery check(db.database());
    check.prepare(QStringLiteral("SELECT 1 FROM tracks WHERE uuid=:uuid"));
    check.bindValue(QStringLiteral(":uuid"), uuid);
    return check.exec() && check.next();
}

// Writes the whole sync; db is in a transaction. Returns an error or an empty string.
QString applyRekordbox(Database* pDb, const QJsonObject& rb, QString* pSummary) {
    Database& db = *pDb;
    const QHash<QString, Known> known = knownSources(db, kSourceRekordbox);
    const bool fillColors = db.meta(QStringLiteral("cue_colors")) != QLatin1String("1");

    // What FLXXX3 / the phone changed and rekordbox does not have yet: stays.
    QSet<QString> localFields; // uuid + '/' + field
    QSet<QString> localCues;   // uuid
    for (const Database::Change& change : db.pendingChanges(kSourceRekordbox)) {
        if (change.entity == QStringLiteral("track")) {
            localFields.insert(change.entityUuid + QLatin1Char('/') +
                    change.payload.value(QStringLiteral("field")).toString());
        } else if (change.entity == QStringLiteral("cues")) {
            localCues.insert(change.entityUuid);
        }
    }

    // Stamps: updated_at of the track and of each of its cues, then the time of the analysis
    // file (as the import of the computer forms them, see RekordboxFeature).
    QHash<QString, QString> stampOf;
    QHash<QString, QString> anlzOf;
    QHash<QString, QJsonObject> rowOf;
    QStringList order;
    for (const QJsonValue& value : rb.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject row = value.toObject();
        const QString content = idOf(row, "ID");
        rowOf.insert(content, row);
        order.append(content);
        stampOf.insert(content, text(row, "updated_at"));
        const QString anlz = text(row, "anlz");
        if (!anlz.isEmpty()) {
            anlzOf.insert(content, anlz);
        }
    }
    QHash<QString, QList<Database::Cue>> cuesOf;
    for (const QJsonValue& value : rb.value(QStringLiteral("cues")).toArray()) {
        const QJsonObject row = value.toObject();
        const QString content = idOf(row, "ContentID");
        if (!rowOf.contains(content)) {
            continue;
        }
        cuesOf[content].append(cueOfRow(row));
        stampOf[content] += QLatin1Char('|') + text(row, "updated_at");
    }
    for (auto it = anlzOf.cbegin(); it != anlzOf.cend(); ++it) {
        stampOf[it.key()] += QLatin1Char('|') +
                QString::number(QFileInfo(it.value()).lastModified().toMSecsSinceEpoch());
    }

    // ---- Tracks ----
    int added = 0;
    int changed = 0;
    int removed = 0;
    int analysed = 0;
    int cueCount = 0;
    QHash<QString, qint64> byContent;
    for (const QString& content : std::as_const(order)) {
        const QJsonObject row = rowOf.value(content);
        const QString stamp = stampOf.value(content);
        const Known old = known.value(content);
        const QString anlz = anlzOf.value(content);
        if (old.trackId > 0 && old.stamp == stamp) {
            byContent.insert(content, old.trackId);
            if (fillColors) {
                // Once: the hot cue colours (taken since; the cues themselves are there).
                QSqlQuery update(db.database());
                update.prepare(QStringLiteral(
                        "UPDATE cues SET color = :color WHERE track_id = :id AND kind = :kind "
                        "AND slot = :slot AND abs(position_ms - :pos) < 0.5 AND "
                        "origin = 'rekordbox'"));
                for (const Database::Cue& cue : cuesOf.value(content)) {
                    if (!cue.color.isValid()) {
                        continue;
                    }
                    update.bindValue(QStringLiteral(":color"), cue.color);
                    update.bindValue(QStringLiteral(":id"), old.trackId);
                    update.bindValue(QStringLiteral(":kind"), static_cast<int>(cue.kind));
                    update.bindValue(QStringLiteral(":slot"), cue.slot);
                    update.bindValue(QStringLiteral(":pos"), cue.positionMs);
                    if (!update.exec()) {
                        return update.lastError().text();
                    }
                }
            }
            if ((old.analysisPath != anlz || old.fileName != text(row, "FileNameL")) &&
                    !setSourceFiles(db, content, anlz, text(row, "FileNameL"))) {
                return QStringLiteral("cannot store the analysis path");
            }
            continue;
        }
        Database::Track t = trackOfRow(row);
        if (old.trackId > 0) {
            const auto previous = db.track(old.trackId);
            if (!previous) {
                return db.lastError();
            }
            t.id = previous->id;
            t.uuid = previous->uuid;
            t.audioHash = previous->audioHash;
            t.lastPlayed = previous->lastPlayed;
            const auto keep = [&](const char* field) {
                return localFields.contains(t.uuid + QLatin1Char('/') + QLatin1String(field));
            };
            if (keep("title")) t.title = previous->title;
            if (keep("artist")) t.artist = previous->artist;
            if (keep("album")) t.album = previous->album;
            if (keep("genre")) t.genre = previous->genre;
            if (keep("label")) t.label = previous->label;
            if (keep("remixer")) t.remixer = previous->remixer;
            if (keep("composer")) t.composer = previous->composer;
            if (keep("year")) t.year = previous->year;
            if (keep("key_text")) t.keyText = previous->keyText;
            if (keep("rating")) t.rating = previous->rating;
            if (keep("comment")) t.comment = previous->comment;
            if (keep("color")) t.color = previous->color;
        } else if (!t.uuid.isEmpty() && uuidTaken(db, t.uuid)) {
            t.uuid.clear(); // rekordbox's UUID is kept; a clash (copied entries) gets a new one
        }
        if (!db.saveTrack(&t)) {
            return db.lastError();
        }
        const QString path = text(row, "FolderPath");
        if (!path.isEmpty()) {
            // Moved: the old place goes (the track would show twice).
            QSqlQuery oldFiles(db.database());
            oldFiles.prepare(QStringLiteral(
                    "DELETE FROM track_files WHERE track_id = :id AND device = :device AND "
                    "path <> :path"));
            oldFiles.bindValue(QStringLiteral(":id"), t.id);
            oldFiles.bindValue(QStringLiteral(":device"), kDevicePc);
            oldFiles.bindValue(QStringLiteral(":path"), QDir::fromNativeSeparators(path));
            oldFiles.exec();
            db.setTrackFile(t.id,
                    kDevicePc,
                    QDir::fromNativeSeparators(path),
                    QFileInfo(path).suffix().toLower());
        }
        if (!localCues.contains(t.uuid)) {
            QList<Database::Cue> cues = cuesOf.value(content);
            // Only when they changed (each change goes on the change list for the phone).
            QList<Database::Cue> before = old.trackId > 0 ? db.cues(t.id) : QList<Database::Cue>();
            const auto order = [](const Database::Cue& a, const Database::Cue& b) {
                return std::tie(a.kind, a.slot, a.positionMs) < std::tie(b.kind, b.slot, b.positionMs);
            };
            std::sort(cues.begin(), cues.end(), order);
            std::sort(before.begin(), before.end(), order);
            const bool same = cues.size() == before.size() &&
                    std::equal(cues.cbegin(),
                            cues.cend(),
                            before.cbegin(),
                            [](const Database::Cue& a, const Database::Cue& b) {
                                return a.kind == b.kind && a.slot == b.slot &&
                                        qFuzzyCompare(1.0 + a.positionMs, 1.0 + b.positionMs) &&
                                        qFuzzyCompare(1.0 + a.lengthMs, 1.0 + b.lengthMs) &&
                                        a.name == b.name && a.color == b.color;
                            });
            if (!same) {
                if (!db.setCues(t.id, cues, kSourceRekordbox)) {
                    return db.lastError();
                }
                cueCount += static_cast<int>(cues.size());
            }
        }
        // Beat grid and waveform summary from the analysis file of rekordbox. A beat grid
        // changed in FLXXX3 stays until rekordbox analyses the track again (its analysis file
        // changes; writing cues into rekordbox does not touch it).
        if (!anlz.isEmpty()) {
            const TrackPointer track =
                    temporaryTrack(path, t.sampleRate, t.bitrate, t.durationMs / 1000.0);
            RekordboxFeature::readAnalysisForImport(track, anlz);
            QString gridOrigin;
            if (old.trackId > 0) {
                db.beatgrid(t.id, nullptr, &gridOrigin);
            }
            const bool analysedAgain = old.trackId <= 0 ||
                    old.stamp.section(QLatin1Char('|'), -1) != stamp.section(QLatin1Char('|'), -1);
            const bool keepGrid = gridOrigin == kOriginFlxxx3 && !analysedAgain;
            if (const mixxx::BeatsPointer beats = keepGrid ? nullptr : track->getBeats()) {
                db.setBeatgrid(t.id, beats->toByteArray(), beats->getVersion(), kSourceRekordbox);
            }
            if (const ConstWaveformPointer summary = track->getWaveformSummary()) {
                db.setWaveform(t.id, kWaveformSummary, summary->toByteArray(), kSourceRekordbox);
            }
            ++analysed;
        }
        db.setTrackSource(t.id, kSourceRekordbox, content, stamp);
        if (!setSourceFiles(db, content, anlz, text(row, "FileNameL"))) {
            return QStringLiteral("cannot store the analysis path");
        }
        byContent.insert(content, t.id);
        ++(old.trackId > 0 ? changed : added);
    }
    // Gone from rekordbox: the source goes; the track too unless another source knows it.
    for (auto it = known.cbegin(); it != known.cend(); ++it) {
        if (rowOf.contains(it.key())) {
            continue;
        }
        QSqlQuery query(db.database());
        query.prepare(QStringLiteral(
                "DELETE FROM track_sources WHERE source = :source AND source_id = :id"));
        query.bindValue(QStringLiteral(":source"), kSourceRekordbox);
        query.bindValue(QStringLiteral(":id"), it.key());
        if (!query.exec()) {
            return query.lastError().text();
        }
        query.prepare(QStringLiteral("SELECT 1 FROM track_sources WHERE track_id = :id"));
        query.bindValue(QStringLiteral(":id"), it.value().trackId);
        if (query.exec() && !query.next()) {
            db.removeTrack(it.value().trackId);
        }
        ++removed;
    }

    // ---- Playlists and folders (Attribute 0 list, 1 folder, 4 smart list) ----
    QHash<QString, QJsonObject> playlistRows;
    QStringList playlistOrder;
    for (const QJsonValue& value : rb.value(QStringLiteral("playlists")).toArray()) {
        const QJsonObject row = value.toObject();
        playlistRows.insert(idOf(row, "ID"), row);
        playlistOrder.append(idOf(row, "ID"));
    }
    QHash<qint64, Database::Playlist> existing;
    for (const Database::Playlist& p : db.playlists()) {
        existing.insert(p.id, p);
    }
    QHash<QString, qint64> playlistIdOf;
    int playlistsChanged = 0;
    std::function<qint64(const QString&, int)> makePlaylist = [&](const QString& id,
                                                                 int depth) -> qint64 {
        if (playlistIdOf.contains(id)) {
            return playlistIdOf.value(id);
        }
        if (!playlistRows.contains(id) || depth > 32) {
            return 0;
        }
        const QJsonObject row = playlistRows.value(id);
        const QString parent = idOf(row, "ParentID");
        Database::Playlist p;
        p.id = db.playlistIdForSource(kSourceRekordbox, id);
        if (p.id > 0) {
            p.uuid = existing.value(p.id).uuid;
        }
        p.parentId = parent == QStringLiteral("root") ? 0 : makePlaylist(parent, depth + 1);
        p.name = text(row, "Name");
        const int attribute = static_cast<int>(number(row, "Attribute"));
        p.folder = attribute == 1;
        p.seq = static_cast<int>(number(row, "Seq"));
        if (attribute == 4) {
            QJsonObject rules;
            rules.insert(QStringLiteral("rekordbox"), text(row, "SmartList"));
            p.smartRules = QString::fromUtf8(QJsonDocument(rules).toJson(QJsonDocument::Compact));
        }
        const Database::Playlist before = existing.value(p.id);
        if (p.id == 0 || before.parentId != p.parentId || before.name != p.name ||
                before.folder != p.folder || before.seq != p.seq ||
                before.smartRules != p.smartRules) {
            const bool isNew = p.id == 0;
            if (!db.savePlaylist(&p)) {
                return 0;
            }
            if (isNew) {
                db.setPlaylistSource(p.id, kSourceRekordbox, id);
            }
            ++playlistsChanged;
        }
        playlistIdOf.insert(id, p.id);
        return p.id;
    };
    for (const QString& id : std::as_const(playlistOrder)) {
        if (makePlaylist(id, 0) == 0) {
            return QStringLiteral("playlist ") + id + QStringLiteral(": ") + db.lastError();
        }
    }
    QHash<QString, QList<qint64>> entries;
    for (const QJsonValue& value : rb.value(QStringLiteral("playlistTracks")).toArray()) {
        const QJsonObject row = value.toObject();
        const qint64 trackId = byContent.value(idOf(row, "ContentID"));
        if (trackId > 0) {
            entries[idOf(row, "PlaylistID")].append(trackId);
        }
    }
    int playlistEntries = 0;
    for (auto it = playlistIdOf.cbegin(); it != playlistIdOf.cend(); ++it) {
        const QList<qint64> tracks = entries.value(it.key());
        playlistEntries += static_cast<int>(tracks.size());
        if (db.playlistTracks(it.value()) != tracks) {
            if (!db.setPlaylistTracks(it.value(), tracks)) {
                return db.lastError();
            }
            ++playlistsChanged;
        }
    }
    // Lists rekordbox no longer has (lists of FLXXX3 alone have no rekordbox source).
    {
        QSqlQuery query(db.database());
        query.prepare(QStringLiteral(
                "SELECT source_id, playlist_id FROM playlist_sources WHERE source = :source"));
        query.bindValue(QStringLiteral(":source"), kSourceRekordbox);
        QList<qint64> gone;
        if (query.exec()) {
            while (query.next()) {
                if (!playlistRows.contains(query.value(0).toString())) {
                    gone.append(query.value(1).toLongLong());
                }
            }
        }
        for (const qint64 id : std::as_const(gone)) {
            db.removePlaylist(id);
            ++playlistsChanged;
        }
    }

    // ---- My Tags: groups (Attribute 1) hold the tags (ParentID = group) ----
    QHash<QString, QJsonObject> tagRows;
    for (const QJsonValue& value : rb.value(QStringLiteral("myTags")).toArray()) {
        const QJsonObject row = value.toObject();
        tagRows.insert(idOf(row, "ID"), row);
    }
    QHash<QString, qint64> tagIdOf;
    for (auto it = tagRows.cbegin(); it != tagRows.cend(); ++it) {
        if (number(it.value(), "Attribute") == 1) {
            continue; // a group
        }
        const QString group = text(tagRows.value(idOf(it.value(), "ParentID")), "Name");
        const qint64 tag = db.tagId(group, text(it.value(), "Name"), true);
        if (tag > 0) {
            tagIdOf.insert(it.key(), tag);
        }
    }
    QHash<qint64, QList<qint64>> tagsOfTrack;
    for (const QJsonValue& value : rb.value(QStringLiteral("songMyTags")).toArray()) {
        const QJsonObject row = value.toObject();
        const qint64 trackId = byContent.value(idOf(row, "ContentID"));
        const qint64 tag = tagIdOf.value(idOf(row, "MyTagID"));
        if (trackId > 0 && tag > 0) {
            tagsOfTrack[trackId].append(tag);
        }
    }
    int tagged = 0;
    for (auto it = byContent.cbegin(); it != byContent.cend(); ++it) {
        QList<qint64> tags = tagsOfTrack.value(it.value());
        QList<qint64> before = db.trackTags(it.value());
        std::sort(tags.begin(), tags.end());
        std::sort(before.begin(), before.end());
        if (tags != before) {
            db.setTrackTags(it.value(), tags);
        }
        tagged += tags.isEmpty() ? 0 : 1;
    }

    // ---- History: the lists (Attribute 0; folders are left out), by name ----
    QHash<QString, QList<qint64>> historyTracks;
    for (const QJsonValue& value : rb.value(QStringLiteral("historyTracks")).toArray()) {
        const QJsonObject row = value.toObject();
        historyTracks[idOf(row, "HistoryID")].append(byContent.value(idOf(row, "ContentID")));
    }
    QHash<QString, QPair<qint64, int>> sessions; // name -> (id, number of tracks)
    {
        QSqlQuery query(db.database());
        if (query.exec(QStringLiteral(
                    "SELECT s.id, s.name, (SELECT COUNT(*) FROM history_tracks h WHERE "
                    "h.session_id = s.id) FROM history_sessions s WHERE s.device = 'rekordbox'"))) {
            while (query.next()) {
                sessions.insert(query.value(1).toString(),
                        qMakePair(query.value(0).toLongLong(), query.value(2).toInt()));
            }
        }
    }
    int histories = 0;
    int historiesChanged = 0;
    for (const QJsonValue& value : rb.value(QStringLiteral("histories")).toArray()) {
        const QJsonObject row = value.toObject();
        if (number(row, "Attribute") != 0) {
            continue;
        }
        ++histories;
        const QString name = text(row, "Name");
        const QList<qint64> tracks = historyTracks.value(idOf(row, "ID"));
        const auto before = sessions.value(name, qMakePair(qint64(0), -1));
        if (before.first > 0 && before.second == tracks.size()) {
            continue;
        }
        const QString started = text(row, "DateCreated");
        qint64 session = before.first;
        if (session > 0) {
            QSqlQuery query(db.database());
            query.prepare(QStringLiteral("DELETE FROM history_tracks WHERE session_id = :id"));
            query.bindValue(QStringLiteral(":id"), session);
            if (!query.exec()) {
                return query.lastError().text();
            }
        } else {
            session = db.startHistorySession(kSourceRekordbox, name, started);
            if (session <= 0) {
                return db.lastError();
            }
        }
        for (const qint64 trackId : tracks) {
            db.addHistoryTrack(session, trackId, started);
        }
        ++historiesChanged;
    }

    *pSummary = QStringLiteral(
            "%1 tracks (%2 new, %3 changed, %4 removed, %5 analysis files read, %6 cues), "
            "%7 playlists/folders (%8 changes, %9 entries), %10 tags (%11 tracks tagged, "
            "%12 assignments in rekordbox), %13 histories (%14 new or changed)")
                        .arg(byContent.size())
                        .arg(added)
                        .arg(changed)
                        .arg(removed)
                        .arg(analysed)
                        .arg(cueCount)
                        .arg(playlistIdOf.size())
                        .arg(playlistsChanged)
                        .arg(playlistEntries)
                        .arg(tagIdOf.size())
                        .arg(tagged)
                        .arg(rb.value(QStringLiteral("songMyTags")).toArray().size())
                        .arg(histories)
                        .arg(historiesChanged);
    return QString();
}
#endif

struct Counts {
    int mixxxOnly = 0;
    int mixxxMatched = 0;
    int mixxxWins = 0;
    int waveforms = 0;
    int notes = 0;
    int notesMissing = 0;
    int flxxx3History = 0;
};

} // namespace

QMutex& batchMutex() {
    static QMutex s_mutex;
    return s_mutex;
}

#ifdef FLXXX3_REKORDBOX_DB
SyncResult syncFromRekordbox(Database* pDb, const QString& masterDbPath, bool force) {
    SyncResult result;
    QMutexLocker locker(&batchMutex());
    const QString stamp = QString::number(qml::RekordboxMasterDb::changeStamp(masterDbPath));
    if (!force && pDb->meta(QStringLiteral("rekordbox_stamp")) == stamp &&
            pDb->meta(QStringLiteral("cue_colors")) == QLatin1String("1")) {
        result.ok = true;
        return result;
    }
    result.ran = true;
    QElapsedTimer timer;
    timer.start();
    QString error;
    const QJsonObject rb = qml::RekordboxMasterDb::readForImport(masterDbPath, &error);
    if (rb.isEmpty()) {
        result.error = QStringLiteral("master.db: ") + error;
        return result;
    }
    const qint64 readMs = timer.restart();
    if (!pDb->begin()) {
        result.error = pDb->lastError();
        return result;
    }
    error = applyRekordbox(pDb, rb, &result.summary);
    if (error.isEmpty()) {
        pDb->setMeta(QStringLiteral("rekordbox_stamp"), stamp);
        pDb->setMeta(QStringLiteral("cue_colors"), QStringLiteral("1"));
    }
    if (!error.isEmpty() || !pDb->commit()) {
        if (error.isEmpty()) {
            error = pDb->lastError();
        }
        pDb->rollback();
        result.error = error;
        return result;
    }
    result.ok = true;
    result.summary += QStringLiteral("; master.db read %1 ms, written %2 ms")
                              .arg(readMs)
                              .arg(timer.elapsed());
    return result;
}

QList<Database::Cue> cuesOfRekordbox(const QJsonArray& cues) {
    QList<Database::Cue> result;
    for (const QJsonValue& value : cues) {
        const QJsonArray cue = value.toArray();
        result.append(cueOfRow(QJsonObject{{QStringLiteral("Kind"), cue.at(0).toInt()},
                {QStringLiteral("InMsec"), cue.at(1).toInt()},
                {QStringLiteral("OutMsec"), cue.at(2).toInt(-1)},
                {QStringLiteral("Comment"), cue.at(3).toString()},
                {QStringLiteral("ColorTableIndex"), cue.at(4).toInt()}}));
    }
    return result;
}

QJsonObject rekordboxLibrary(const Database& db) {
    const QSqlDatabase sql = db.database();
    QJsonArray tracks;
    QJsonObject analysis;
    QHash<qint64, QString> contentOf;
    QHash<qint64, QJsonObject> infoOf;
    QSqlQuery query(sql);
    query.setForwardOnly(true);
    query.exec(QStringLiteral(
            "SELECT s.source_id, t.id, t.title, t.artist, t.album, t.genre, t.duration_ms, "
            "t.bpm, t.key_text, t.rating, t.comment, t.color, f.path, s.stamp, s.analysis_path, "
            "s.file_name, t.date_added, t.year "
            "FROM track_sources s JOIN tracks t ON t.id = s.track_id "
            "LEFT JOIN track_files f ON f.track_id = t.id AND f.device = 'pc' "
            "WHERE s.source = 'rekordbox' ORDER BY s.source_id"));
    while (query.next()) {
        const QString id = query.value(0).toString();
        const qint64 trackId = query.value(1).toLongLong();
        const QString path = query.value(12).toString();
        QJsonObject track;
        track.insert(QStringLiteral("id"), id);
        track.insert(QStringLiteral("title"), query.value(2).toString());
        track.insert(QStringLiteral("artist"), query.value(3).toString());
        track.insert(QStringLiteral("album"), query.value(4).toString());
        track.insert(QStringLiteral("genre"), query.value(5).toString());
        track.insert(QStringLiteral("duration"),
                static_cast<qint64>(std::llround(query.value(6).toLongLong() / 1000.0)));
        track.insert(QStringLiteral("bpm"), query.value(7).toDouble());
        track.insert(QStringLiteral("key"), query.value(8).toString());
        track.insert(QStringLiteral("rating"), query.value(9).toInt());
        track.insert(QStringLiteral("comment"), query.value(10).toString());
        track.insert(QStringLiteral("path"), path);
        QString file = query.value(15).toString();
        if (file.isEmpty()) {
            file = QFileInfo(path).fileName();
        }
        track.insert(QStringLiteral("file"), file);
        track.insert(QStringLiteral("added"), query.value(16).toString());
        track.insert(QStringLiteral("year"), query.value(17).toInt());
        tracks.append(track);
        contentOf.insert(trackId, id);
        // For the import of beat grid, waveform and cues when a track is loaded: the stamp
        // without the time of the analysis file (the import adds it itself).
        QJsonObject info;
        int colorIndex = 0;
        if (!query.value(11).isNull()) {
            const int rgb = query.value(11).toInt();
            for (int i = 0; i < 8; ++i) {
                if (kRekordboxColors[i] == rgb) {
                    colorIndex = i + 1;
                }
            }
        }
        info.insert(QStringLiteral("color"), colorIndex);
        // The stamp of rekordbox without the time of the analysis file (the import adds it
        // itself, see RekordboxFeature::importLocalData()).
        QString stamp = query.value(13).toString();
        const QString anlz = query.value(14).toString();
        if (!anlz.isEmpty()) {
            info.insert(QStringLiteral("anlz"), anlz);
            stamp.truncate(std::max<qsizetype>(0, stamp.lastIndexOf(QLatin1Char('|'))));
        }
        info.insert(QStringLiteral("stamp"), stamp);
        infoOf.insert(trackId, info);
    }
    QSqlQuery cues(sql);
    cues.setForwardOnly(true);
    cues.exec(QStringLiteral(
            "SELECT track_id, kind, slot, position_ms, length_ms, name, color FROM cues "
            "ORDER BY track_id, position_ms"));
    QHash<qint64, QJsonArray> cuesOf;
    while (cues.next()) {
        const qint64 trackId = cues.value(0).toLongLong();
        if (!infoOf.contains(trackId)) {
            continue;
        }
        const auto kind = static_cast<Database::Cue::Kind>(cues.value(1).toInt());
        int rbKind = 0;
        // Hot cues, and loops on a hot cue pad.
        if (kind == Database::Cue::Kind::Hot ||
                (kind == Database::Cue::Kind::Loop && cues.value(2).toInt() >= 0)) {
            rbKind = rekordboxCueKind(cues.value(2).toInt());
            if (rbKind < 0) {
                continue;
            }
        }
        const qint64 inMs = std::llround(cues.value(3).toDouble());
        const double lengthMs = cues.value(4).toDouble();
        const qint64 outMs = lengthMs > 0 ? inMs + std::llround(lengthMs) : -1;
        // Hot cues: the colour as rekordbox's code (0: none).
        const int colorCode = rbKind > 0 && !cues.value(6).isNull()
                ? RekordboxFeature::hotCueColorCode(cues.value(6).toInt())
                : 0;
        cuesOf[trackId].append(
                QJsonArray{rbKind, inMs, outMs, cues.value(5).toString(), colorCode});
    }
    for (auto it = infoOf.begin(); it != infoOf.end(); ++it) {
        if (cuesOf.contains(it.key())) {
            it.value().insert(QStringLiteral("cues"), cuesOf.value(it.key()));
        }
        analysis.insert(contentOf.value(it.key()), it.value());
    }

    // Playlist tree (normal playlists and folders; smart lists are left out, as before).
    struct Entry {
        qint64 id;
        QString sourceId;
        QString name;
        bool folder;
    };
    QHash<qint64, QList<Entry>> childrenOf;
    QSqlQuery lists(sql);
    lists.setForwardOnly(true);
    lists.exec(QStringLiteral(
            "SELECT p.id, ps.source_id, p.name, p.folder, COALESCE(p.parent_id, 0) "
            "FROM playlists p JOIN playlist_sources ps ON ps.playlist_id = p.id AND "
            "ps.source = 'rekordbox' WHERE COALESCE(p.smart_rules, '') = '' "
            "ORDER BY p.seq, p.name"));
    while (lists.next()) {
        childrenOf[lists.value(4).toLongLong()].append(Entry{lists.value(0).toLongLong(),
                lists.value(1).toString(),
                lists.value(2).toString(),
                lists.value(3).toBool()});
    }
    QHash<qint64, QJsonArray> songs;
    QSqlQuery entries(sql);
    entries.setForwardOnly(true);
    entries.exec(QStringLiteral("SELECT playlist_id, track_id FROM playlist_tracks "
                                "ORDER BY playlist_id, seq"));
    while (entries.next()) {
        const QString content = contentOf.value(entries.value(1).toLongLong());
        if (!content.isEmpty()) {
            songs[entries.value(0).toLongLong()].append(content);
        }
    }
    std::function<QJsonArray(qint64, int)> build = [&](qint64 parent, int depth) {
        QJsonArray nodes;
        if (depth > 32) {
            return nodes;
        }
        for (const Entry& entry : childrenOf.value(parent)) {
            QJsonObject node;
            node.insert(QStringLiteral("id"), entry.sourceId);
            node.insert(QStringLiteral("name"), entry.name);
            node.insert(QStringLiteral("folder"), entry.folder);
            if (entry.folder) {
                node.insert(QStringLiteral("children"), build(entry.id, depth + 1));
            } else {
                node.insert(QStringLiteral("tracks"), songs.value(entry.id));
            }
            nodes.append(node);
        }
        return nodes;
    };
    QJsonObject library;
    library.insert(QStringLiteral("tracks"), tracks);
    library.insert(QStringLiteral("playlists"), build(0, 0));
    library.insert(QStringLiteral("source"), QStringLiteral("masterdb"));
    library.insert(QStringLiteral("analysis"), analysis);
    library.insert(QStringLiteral("editable"), true);
    return library;
}
#endif

ImportResult importOnce(UserSettingsPointer pConfig, mixxx::DbConnectionPoolPtr pMixxxDb) {
    ImportResult result;
    Database db;
    if (!db.open(Database::defaultPath(pConfig), &result.error)) {
        return result;
    }
    if (!db.meta(QStringLiteral("import_done")).isEmpty()) {
        result.ok = true;
        return result;
    }
    result.ran = true;
    QElapsedTimer timer;
    timer.start();
    Counts n;
    const QString settingsDir = pConfig->getSettingsPath();
    // The first takeover is no change.
    db.setChangeLogging(false);

    // ---- 1. rekordbox (master.db and its analysis files) ----
#ifdef FLXXX3_REKORDBOX_DB
    QString dbPath = pConfig->getValueString(
            ConfigKey(QStringLiteral("[FLXXX3]"), QStringLiteral("rekordbox_db")));
    if (dbPath.isEmpty()) {
        dbPath = qml::RekordboxMasterDb::defaultPath();
    }
    if (QFileInfo::exists(dbPath)) {
        const SyncResult sync = syncFromRekordbox(&db, dbPath, true);
        if (!sync.ok) {
            result.error = sync.error;
            kLogger.warning() << "takeover into flxxx3.db failed:" << sync.error;
            return result;
        }
        result.summary << QStringLiteral("rekordbox: ") + sync.summary;
    }
#endif

    QMutexLocker locker(&batchMutex());
    if (!db.begin()) {
        result.error = db.lastError();
        return result;
    }
    const auto fail = [&](const QString& error) {
        db.rollback();
        result.error = error;
        kLogger.warning() << "takeover into flxxx3.db failed:" << error;
        return result;
    };
    // What rekordbox gave: path key -> track id, track id -> its stamp.
    QHash<QString, qint64> byPath;
    {
        QSqlQuery query(db.database());
        query.prepare(QStringLiteral("SELECT path, track_id FROM track_files WHERE device = :d"));
        query.bindValue(QStringLiteral(":d"), kDevicePc);
        if (query.exec()) {
            while (query.next()) {
                byPath.insert(pathKey(query.value(0).toString()), query.value(1).toLongLong());
            }
        }
    }
    QHash<qint64, QString> rekordboxStampOf;
    {
        const QHash<QString, Known> known = knownSources(db, kSourceRekordbox);
        for (auto it = known.cbegin(); it != known.cend(); ++it) {
            rekordboxStampOf.insert(it.value().trackId, it.value().stamp);
        }
    }

    // ---- 2. The Mixxx library ----
    if (pMixxxDb) {
        mixxx::DbConnectionPooler pooler(pMixxxDb);
        const QSqlDatabase mixxxDb = mixxx::DbConnectionPooled(pMixxxDb);
        AnalysisDao analysisDao(pConfig);
        analysisDao.initialize(mixxxDb);
        // What the import of the computer took over last (path key -> stamp).
        const QJsonObject importStamps = readJsonFile(
                QDir(settingsDir).filePath(QStringLiteral("flxxx3_rekordbox_import.json")));
        QSqlQuery library(mixxxDb);
        if (!library.exec(QStringLiteral(
                    "SELECT l.id, tl.location, l.artist, l.title, l.album, l.year, l.genre, "
                    "l.comment, l.duration, l.bitrate, l.samplerate, l.bpm, l.key, l.rating, "
                    "l.color, l.datetime_added, l.timesplayed, l.last_played_at, l.beats, "
                    "l.beats_version FROM library l JOIN track_locations tl ON tl.id = l.location "
                    "WHERE l.mixxx_deleted = 0 AND tl.fs_deleted = 0"))) {
            return fail(QStringLiteral("Mixxx library: ") + library.lastError().text());
        }
        QSqlQuery cueQuery(mixxxDb);
        cueQuery.prepare(QStringLiteral(
                "SELECT type, position, length, hotcue, label, color FROM cues WHERE track_id=:id"));
        while (library.next()) {
            const qint64 mixxxId = library.value(0).toLongLong();
            const QString location = library.value(1).toString();
            const int sampleRate = library.value(10).toInt();
            qint64 trackId = byPath.value(pathKey(location));
            // Cues and beat grid of FLXXX3 win when FLXXX3 took over exactly the version of
            // rekordbox that is there now (or the track is not in rekordbox at all): then
            // they may have been changed in FLXXX3 since.
            bool mixxxWins = true;
            const bool inRekordbox = rekordboxStampOf.contains(trackId);
            if (trackId > 0) {
                const QString taken =
                        importStamps.value(RekordboxFeature::localKey(location)).toString();
                mixxxWins = !inRekordbox ||
                        (!taken.isEmpty() && taken == rekordboxStampOf.value(trackId));
                ++n.mixxxMatched;
            } else {
                Database::Track t;
                t.artist = library.value(2).toString();
                t.title = library.value(3).toString();
                t.album = library.value(4).toString();
                t.year = library.value(5).toString().left(4).toInt();
                t.genre = library.value(6).toString();
                t.comment = library.value(7).toString();
                t.durationMs = static_cast<qint64>(library.value(8).toDouble() * 1000.0);
                t.bitrate = library.value(9).toInt();
                t.sampleRate = sampleRate;
                t.bpm = library.value(11).toDouble();
                t.keyText = library.value(12).toString();
                t.rating = std::clamp(library.value(13).toInt(), 0, 5);
                if (!library.value(14).isNull()) {
                    t.color = library.value(14).toInt();
                }
                t.dateAdded = library.value(15).toString();
                t.playCount = library.value(16).toInt();
                t.lastPlayed = library.value(17).toString();
                if (!db.saveTrack(&t)) {
                    return fail(db.lastError());
                }
                trackId = t.id;
                db.setTrackFile(trackId,
                        kDevicePc,
                        QDir::fromNativeSeparators(location),
                        QFileInfo(location).suffix().toLower());
                byPath.insert(pathKey(location), trackId);
                ++n.mixxxOnly;
            }
            db.setTrackSource(trackId, kSourceMixxx, QString::number(mixxxId), QString());
            if (!mixxxWins) {
                continue;
            }
            bool changed = false;
            const QByteArray beats = library.value(18).toByteArray();
            if (!beats.isEmpty()) {
                db.setBeatgrid(trackId, beats, library.value(19).toString(), kOriginFlxxx3);
                changed = true;
            }
            if (sampleRate > 0) {
                QList<Database::Cue> cues;
                cueQuery.bindValue(QStringLiteral(":id"), mixxxId);
                if (cueQuery.exec()) {
                    while (cueQuery.next()) {
                        const auto type = static_cast<mixxx::CueType>(cueQuery.value(0).toInt());
                        const int hotcue = cueQuery.value(3).toInt();
                        // Positions are engine samples (2 per frame).
                        const double toMs = 1000.0 / 2.0 / sampleRate;
                        Database::Cue cue;
                        cue.positionMs = cueQuery.value(1).toDouble() * toMs;
                        cue.lengthMs = std::max(0.0, cueQuery.value(2).toDouble() * toMs);
                        cue.name = cueQuery.value(4).toString();
                        if (!cueQuery.value(5).isNull()) {
                            cue.color = cueQuery.value(5).toInt();
                        }
                        if (type == mixxx::CueType::HotCue) {
                            // FLXXX3 keeps the memory cues of rekordbox as hot cues 16 and up.
                            if (hotcue >= 16) {
                                cue.kind = cue.lengthMs > 0 ? Database::Cue::Kind::Loop
                                                            : Database::Cue::Kind::Memory;
                                cue.slot = -1;
                            } else {
                                cue.kind = Database::Cue::Kind::Hot;
                                cue.slot = hotcue;
                            }
                        } else if (type == mixxx::CueType::Loop) {
                            cue.kind = Database::Cue::Kind::Loop;
                            cue.slot = hotcue;
                        } else {
                            continue; // main cue, intro / outro, ... are not taken over
                        }
                        cues.append(cue);
                    }
                }
                if (!cues.isEmpty()) {
                    db.setCues(trackId, cues, kOriginFlxxx3);
                    changed = true;
                }
            }
            if (db.waveform(trackId, kWaveformSummary).isEmpty()) {
                const QList<AnalysisDao::AnalysisInfo> analyses =
                        analysisDao.getAnalysesForTrackByType(TrackId(QVariant(mixxxId)),
                                AnalysisDao::AnalysisType::TYPE_WAVESUMMARY);
                if (!analyses.isEmpty()) {
                    const ConstWaveformPointer summary(
                            WaveformFactory::loadWaveformFromAnalysis(analyses.first()));
                    if (summary) {
                        db.setWaveform(trackId,
                                kWaveformSummary,
                                summary->toByteArray(),
                                kOriginFlxxx3);
                        ++n.waveforms;
                    }
                }
            }
            if (changed && inRekordbox) {
                ++n.mixxxWins;
            }
        }
        result.summary << QStringLiteral(
                "FLXXX3 library: %1 matched, %2 only in FLXXX3, %3 with FLXXX3 cues/grid, "
                "%4 waveforms")
                                  .arg(n.mixxxMatched)
                                  .arg(n.mixxxOnly)
                                  .arg(n.mixxxWins)
                                  .arg(n.waveforms);
    }

    // ---- 3. The files of FLXXX3 ----
    // Stars, comments and fields from the phone: not written back yet -> on the change list.
    db.setChangeLogging(true);
    const QJsonArray notes =
            readJsonFile(QDir(settingsDir).filePath(QStringLiteral("flxxx3_track_notes.json")))
                    .value(QStringLiteral("notes"))
                    .toArray();
    for (const QJsonValue& value : notes) {
        const QJsonObject note = value.toObject();
        if (note.value(QStringLiteral("synced")).toBool()) {
            continue; // already in rekordbox: rekordbox's value is the one
        }
        const qint64 trackId = byPath.value(pathKey(note.value(QStringLiteral("key")).toString()));
        if (trackId <= 0) {
            ++n.notesMissing;
            continue;
        }
        const QString origin = QStringLiteral("phone");
        if (note.contains(QStringLiteral("rating"))) {
            db.setTrackField(trackId,
                    QStringLiteral("rating"),
                    note.value(QStringLiteral("rating")).toInt(),
                    origin);
        }
        if (note.contains(QStringLiteral("comment"))) {
            db.setTrackField(trackId,
                    QStringLiteral("comment"),
                    note.value(QStringLiteral("comment")).toString(),
                    origin);
        }
        const QJsonObject fields = note.value(QStringLiteral("fields")).toObject();
        for (auto it = fields.constBegin(); it != fields.constEnd(); ++it) {
            const QString field =
                    it.key() == QStringLiteral("key") ? QStringLiteral("key_text") : it.key();
            db.setTrackField(trackId, field, it.value().toVariant(), origin); // unknown: skipped
        }
        ++n.notes;
    }
    db.setChangeLogging(false);
    // The listening history of FLXXX3 (oldest first).
    const QJsonArray history =
            readJsonFile(QDir(settingsDir).filePath(QStringLiteral("flxxx3_history.json")))
                    .value(QStringLiteral("history"))
                    .toArray();
    if (!history.isEmpty()) {
        QList<QJsonObject> entries;
        for (const QJsonValue& value : history) {
            entries.append(value.toObject());
        }
        std::sort(entries.begin(), entries.end(), [](const QJsonObject& a, const QJsonObject& b) {
            return a.value(QStringLiteral("playedAt")).toDouble() <
                    b.value(QStringLiteral("playedAt")).toDouble();
        });
        const auto timeOf = [](const QJsonObject& entry) {
            return QDateTime::fromMSecsSinceEpoch(
                    static_cast<qint64>(entry.value(QStringLiteral("playedAt")).toDouble()),
                    QTimeZone::UTC)
                    .toString(Qt::ISODateWithMs);
        };
        const qint64 session = db.startHistorySession(
                kOriginFlxxx3, QStringLiteral("FLXXX3 history"), timeOf(entries.first()));
        for (const QJsonObject& entry : std::as_const(entries)) {
            const QString location =
                    QUrl(entry.value(QStringLiteral("url")).toString()).toLocalFile();
            db.addHistoryTrack(session, byPath.value(pathKey(location)), timeOf(entry));
            ++n.flxxx3History;
        }
    }
    // Files hidden in FLXXX3 (kept as they are for now).
    const QJsonArray hidden =
            readJsonFile(QDir(settingsDir).filePath(QStringLiteral("flxxx3_hidden_files.json")))
                    .value(QStringLiteral("files"))
                    .toArray();
    db.setMeta(QStringLiteral("hidden_files"),
            QString::fromUtf8(QJsonDocument(hidden).toJson(QJsonDocument::Compact)));
    result.summary << QStringLiteral(
            "FLXXX3 files: %1 notes (%2 without track), %3 history entries, %4 hidden files")
                              .arg(n.notes)
                              .arg(n.notesMissing)
                              .arg(n.flxxx3History)
                              .arg(hidden.size());

    db.setMeta(QStringLiteral("import_done"),
            QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    db.setMeta(QStringLiteral("import_summary"), result.summary.join(QLatin1Char('\n')));
    if (!db.commit()) {
        return fail(db.lastError());
    }
    result.ok = true;
    result.summary << QStringLiteral("%1 tracks in flxxx3.db, %2 ms")
                              .arg(db.trackCount())
                              .arg(timer.elapsed());
    return result;
}

} // namespace flxxx3db
} // namespace mixxx
