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
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QUrl>
#include <algorithm>
#include <functional>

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

const Logger kLogger("FLXXX3DbImport");

const QString kDevicePc = QStringLiteral("pc");
const QString kSourceRekordbox = QStringLiteral("rekordbox");
const QString kSourceMixxx = QStringLiteral("mixxx");
const QString kWaveformSummary = QStringLiteral("summary"); // Mixxx waveform summary format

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

TrackPointer temporaryTrack(const QString& location, int sampleRate, int bitrate, double seconds) {
    TrackPointer track = Track::newTemporary(location);
    track->setAudioProperties(mixxx::audio::ChannelCount(2),
            mixxx::audio::SampleRate(sampleRate > 0 ? sampleRate : 44100),
            mixxx::audio::Bitrate(bitrate > 0 ? bitrate : 0),
            mixxx::Duration::fromSeconds(seconds));
    return track;
}

struct Counts {
    int tracks = 0;
    int cues = 0;
    int playlists = 0;
    int smartLists = 0;
    int playlistEntries = 0;
    int tags = 0;
    int taggedTracks = 0;
    int histories = 0;
    int historyEntries = 0;
    int beatgrids = 0;
    int waveforms = 0;
    int mixxxOnly = 0;
    int mixxxMatched = 0;
    int mixxxWins = 0;
    int notes = 0;
    int notesMissing = 0;
    int flxxx3History = 0;
};

} // namespace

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

    // path key -> track id, rekordbox ContentID -> track id
    QHash<QString, qint64> byPath;
    QHash<QString, qint64> byContent;
    // rekordbox ContentID -> the stamp the import of the computer compares with (see
    // QmlPcSyncProxy / RekordboxFeature::importLocalData): updated_at of the track and of its
    // cues, then the time of the analysis file.
    QHash<QString, QString> rekordboxStamp;
    QHash<qint64, QString> contentOfTrack;

    db.setChangeLogging(false);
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

    // ---- 1. rekordbox (master.db) ----
#ifdef FLXXX3_REKORDBOX_DB
    QString dbPath = pConfig->getValueString(ConfigKey(QStringLiteral("[FLXXX3]"), QStringLiteral("rekordbox_db")));
    if (dbPath.isEmpty()) {
        dbPath = qml::RekordboxMasterDb::defaultPath();
    }
    QHash<QString, QString> anlzOfContent;
    if (QFileInfo::exists(dbPath)) {
        QString error;
        const QJsonObject rb = qml::RekordboxMasterDb::readForImport(dbPath, &error);
        if (rb.isEmpty()) {
            return fail(QStringLiteral("master.db: ") + error);
        }
        // Tracks
        const QJsonArray rbTracks = rb.value(QStringLiteral("tracks")).toArray();
        for (const QJsonValue& value : rbTracks) {
            const QJsonObject row = value.toObject();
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
            if (row.contains(QStringLiteral("ColorCode"))) {
                t.color = static_cast<int>(number(row, "ColorCode"));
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
            if (!t.uuid.isEmpty() && db.trackIdForSource(kSourceRekordbox, idOf(row, "ID")) == 0) {
                // rekordbox's UUID is kept; a clash (copied entries) gets a new one.
                QSqlQuery check(db.database());
                check.prepare(QStringLiteral("SELECT 1 FROM tracks WHERE uuid=:uuid"));
                check.bindValue(QStringLiteral(":uuid"), t.uuid);
                if (check.exec() && check.next()) {
                    t.uuid.clear();
                }
            }
            if (!db.saveTrack(&t)) {
                return fail(db.lastError());
            }
            const QString content = idOf(row, "ID");
            const QString path = text(row, "FolderPath");
            if (!path.isEmpty()) {
                db.setTrackFile(t.id, kDevicePc, QDir::fromNativeSeparators(path),
                        QFileInfo(path).suffix().toLower());
                byPath.insert(pathKey(path), t.id);
            }
            byContent.insert(content, t.id);
            contentOfTrack.insert(t.id, content);
            rekordboxStamp.insert(content, text(row, "updated_at"));
            const QString anlz = text(row, "anlz");
            if (!anlz.isEmpty()) {
                anlzOfContent.insert(content, anlz);
            }
            ++n.tracks;
        }
        // Cues
        QHash<QString, QList<Database::Cue>> cuesOf;
        for (const QJsonValue& value : rb.value(QStringLiteral("cues")).toArray()) {
            const QJsonObject row = value.toObject();
            const QString content = idOf(row, "ContentID");
            if (!byContent.contains(content)) {
                continue;
            }
            const int kind = static_cast<int>(number(row, "Kind"));
            const qint64 inMs = number(row, "InMsec");
            const qint64 outMs = number(row, "OutMsec");
            Database::Cue cue;
            cue.positionMs = static_cast<double>(inMs);
            cue.lengthMs = outMs > inMs ? static_cast<double>(outMs - inMs) : 0.0;
            cue.name = text(row, "Comment");
            const int slot = hotCueSlot(kind);
            if (slot >= 0) {
                cue.kind = Database::Cue::Kind::Hot;
                cue.slot = slot;
            } else {
                cue.kind = cue.lengthMs > 0 ? Database::Cue::Kind::Loop
                                            : Database::Cue::Kind::Memory;
                cue.slot = -1;
            }
            cuesOf[content].append(cue);
            rekordboxStamp[content] += QLatin1Char('|') + text(row, "updated_at");
        }
        for (auto it = cuesOf.cbegin(); it != cuesOf.cend(); ++it) {
            if (!db.setCues(byContent.value(it.key()), it.value(), kSourceRekordbox)) {
                return fail(db.lastError());
            }
            n.cues += static_cast<int>(it.value().size());
        }
        // The stamps of the sources (as the import of the computer forms them).
        for (auto it = byContent.cbegin(); it != byContent.cend(); ++it) {
            QString stamp = rekordboxStamp.value(it.key());
            const QString anlz = anlzOfContent.value(it.key());
            if (!anlz.isEmpty()) {
                stamp += QLatin1Char('|') +
                        QString::number(QFileInfo(anlz).lastModified().toMSecsSinceEpoch());
            }
            rekordboxStamp.insert(it.key(), stamp);
            db.setTrackSource(it.value(), kSourceRekordbox, it.key(), stamp);
        }

        // Playlists and folders: parents first. Attribute 0 list, 1 folder, 4 smart list.
        QHash<QString, QJsonObject> playlistRows;
        QStringList playlistOrder;
        for (const QJsonValue& value : rb.value(QStringLiteral("playlists")).toArray()) {
            const QJsonObject row = value.toObject();
            playlistRows.insert(idOf(row, "ID"), row);
            playlistOrder.append(idOf(row, "ID"));
        }
        QHash<QString, qint64> playlistIdOf;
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
            p.parentId = parent == QStringLiteral("root") ? 0 : makePlaylist(parent, depth + 1);
            p.name = text(row, "Name");
            const int attribute = static_cast<int>(number(row, "Attribute"));
            p.folder = attribute == 1;
            p.seq = static_cast<int>(number(row, "Seq"));
            if (attribute == 4) {
                QJsonObject rules;
                rules.insert(QStringLiteral("rekordbox"), text(row, "SmartList"));
                p.smartRules = QString::fromUtf8(QJsonDocument(rules).toJson(QJsonDocument::Compact));
                ++n.smartLists;
            }
            if (!db.savePlaylist(&p)) {
                return 0;
            }
            db.setPlaylistSource(p.id, kSourceRekordbox, id);
            playlistIdOf.insert(id, p.id);
            ++n.playlists;
            return p.id;
        };
        for (const QString& id : std::as_const(playlistOrder)) {
            makePlaylist(id, 0);
        }
        QHash<QString, QList<qint64>> entries;
        for (const QJsonValue& value : rb.value(QStringLiteral("playlistTracks")).toArray()) {
            const QJsonObject row = value.toObject();
            const qint64 trackId = byContent.value(idOf(row, "ContentID"));
            if (trackId > 0) {
                entries[idOf(row, "PlaylistID")].append(trackId);
            }
        }
        for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
            const qint64 playlistId = playlistIdOf.value(it.key());
            if (playlistId > 0) {
                if (!db.setPlaylistTracks(playlistId, it.value())) {
                    return fail(db.lastError());
                }
                n.playlistEntries += static_cast<int>(it.value().size());
            }
        }

        // My Tags: groups (Attribute 1) hold the tags (ParentID = group).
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
                ++n.tags;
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
        for (auto it = tagsOfTrack.cbegin(); it != tagsOfTrack.cend(); ++it) {
            db.setTrackTags(it.key(), it.value());
            ++n.taggedTracks;
        }

        // History: the lists (Attribute 0; folders 1 are left out), in the order played.
        QHash<QString, QList<qint64>> historyTracks;
        for (const QJsonValue& value : rb.value(QStringLiteral("historyTracks")).toArray()) {
            const QJsonObject row = value.toObject();
            historyTracks[idOf(row, "HistoryID")].append(byContent.value(idOf(row, "ContentID")));
        }
        for (const QJsonValue& value : rb.value(QStringLiteral("histories")).toArray()) {
            const QJsonObject row = value.toObject();
            if (number(row, "Attribute") != 0) {
                continue;
            }
            const QString started = text(row, "DateCreated");
            const qint64 session = db.startHistorySession(kSourceRekordbox, text(row, "Name"), started);
            if (session <= 0) {
                return fail(db.lastError());
            }
            for (const qint64 trackId : historyTracks.value(idOf(row, "ID"))) {
                db.addHistoryTrack(session, trackId, started);
                ++n.historyEntries;
            }
            ++n.histories;
        }
        result.summary << QStringLiteral(
                "rekordbox: %1 tracks, %2 cues, %3 playlists/folders (%4 smart), %5 entries, "
                "%6 tags on %7 tracks (%10 assignments in rekordbox), %8 histories with %9 entries")
                                  .arg(n.tracks)
                                  .arg(n.cues)
                                  .arg(n.playlists)
                                  .arg(n.smartLists)
                                  .arg(n.playlistEntries)
                                  .arg(n.tags)
                                  .arg(n.taggedTracks)
                                  .arg(n.histories)
                                  .arg(n.historyEntries)
                                  .arg(rb.value(QStringLiteral("songMyTags")).toArray().size());

        // ---- 2. The analysis files of rekordbox: beat grid and waveform summary ----
        for (auto it = anlzOfContent.cbegin(); it != anlzOfContent.cend(); ++it) {
            const qint64 trackId = byContent.value(it.key());
            const auto t = db.track(trackId);
            if (!t) {
                continue;
            }
            const TrackPointer track = temporaryTrack(db.trackFile(trackId, kDevicePc),
                    t->sampleRate,
                    t->bitrate,
                    t->durationMs / 1000.0);
            RekordboxFeature::readAnalysisForImport(track, it.value());
            if (const mixxx::BeatsPointer beats = track->getBeats()) {
                if (db.setBeatgrid(trackId, beats->toByteArray(), beats->getVersion(), kSourceRekordbox)) {
                    ++n.beatgrids;
                }
            }
            if (const ConstWaveformPointer summary = track->getWaveformSummary()) {
                if (db.setWaveform(trackId, kWaveformSummary, summary->toByteArray(), kSourceRekordbox)) {
                    ++n.waveforms;
                }
            }
        }
        result.summary << QStringLiteral("rekordbox analysis: %1 beat grids, %2 waveforms")
                                  .arg(n.beatgrids)
                                  .arg(n.waveforms);
    }
#endif

    // ---- 3. The Mixxx library ----
    if (pMixxxDb) {
        mixxx::DbConnectionPooler pooler(pMixxxDb);
        const QSqlDatabase mixxxDb = mixxx::DbConnectionPooled(pMixxxDb);
        AnalysisDao analysisDao(pConfig);
        analysisDao.initialize(mixxxDb);
        // What the import of the computer took over last (path key -> stamp).
        const QJsonObject importStamps =
                readJsonFile(QDir(settingsDir).filePath(QStringLiteral("flxxx3_rekordbox_import.json")));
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
            if (trackId > 0) {
                const QString content = contentOfTrack.value(trackId);
                const QString taken = importStamps.value(RekordboxFeature::localKey(location)).toString();
                mixxxWins = !taken.isEmpty() && taken == rekordboxStamp.value(content);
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
                db.setTrackFile(trackId, kDevicePc, QDir::fromNativeSeparators(location),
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
                db.setBeatgrid(trackId, beats, library.value(19).toString(), QStringLiteral("flxxx3"));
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
                    db.setCues(trackId, cues, QStringLiteral("flxxx3"));
                    changed = true;
                }
            }
            if (db.waveform(trackId, kWaveformSummary).isEmpty()) {
                const QList<AnalysisDao::AnalysisInfo> analyses = analysisDao.getAnalysesForTrackByType(
                        TrackId(QVariant(mixxxId)), AnalysisDao::AnalysisType::TYPE_WAVESUMMARY);
                if (!analyses.isEmpty()) {
                    const ConstWaveformPointer summary(
                            WaveformFactory::loadWaveformFromAnalysis(analyses.first()));
                    if (summary) {
                        db.setWaveform(trackId, kWaveformSummary, summary->toByteArray(), QStringLiteral("flxxx3"));
                        ++n.waveforms;
                    }
                }
            }
            if (changed && contentOfTrack.contains(trackId)) {
                ++n.mixxxWins;
            }
        }
        result.summary << QStringLiteral(
                "FLXXX3 library: %1 matched, %2 only in FLXXX3, %3 with FLXXX3 cues/grid")
                                  .arg(n.mixxxMatched)
                                  .arg(n.mixxxOnly)
                                  .arg(n.mixxxWins);
    }

    // ---- 4. The files of FLXXX3 ----
    // Stars, comments and fields from the phone: not written back yet -> on the change list.
    db.setChangeLogging(true);
    const QJsonArray notes =
            readJsonFile(QDir(settingsDir).filePath(QStringLiteral("flxxx3_track_notes.json")))
                    .value(QStringLiteral("notes"))
                    .toArray();
    for (const QJsonValue& value : notes) {
        const QJsonObject note = value.toObject();
        const qint64 trackId = byPath.value(pathKey(note.value(QStringLiteral("key")).toString()));
        if (trackId <= 0) {
            ++n.notesMissing;
            continue;
        }
        const QString origin = QStringLiteral("phone");
        if (note.contains(QStringLiteral("rating"))) {
            db.setTrackField(trackId, QStringLiteral("rating"), note.value(QStringLiteral("rating")).toInt(), origin);
        }
        if (note.contains(QStringLiteral("comment"))) {
            db.setTrackField(trackId, QStringLiteral("comment"), note.value(QStringLiteral("comment")).toString(), origin);
        }
        const QJsonObject fields = note.value(QStringLiteral("fields")).toObject();
        for (auto it = fields.constBegin(); it != fields.constEnd(); ++it) {
            const QString field = it.key() == QStringLiteral("key") ? QStringLiteral("key_text") : it.key();
            db.setTrackField(trackId, field, it.value().toVariant(), origin); // unknown: skipped
        }
        ++n.notes;
    }
    db.setChangeLogging(false);
    // The listening history of FLXXX3 (oldest first).
    QJsonArray history =
            readJsonFile(QDir(settingsDir).filePath(QStringLiteral("flxxx3_history.json")))
                    .value(QStringLiteral("history"))
                    .toArray();
    if (!history.isEmpty()) {
        QList<QJsonObject> entries;
        for (const QJsonValue& value : std::as_const(history)) {
            entries.append(value.toObject());
        }
        std::sort(entries.begin(), entries.end(), [](const QJsonObject& a, const QJsonObject& b) {
            return a.value(QStringLiteral("playedAt")).toDouble() < b.value(QStringLiteral("playedAt")).toDouble();
        });
        const auto timeOf = [](const QJsonObject& entry) {
            return QDateTime::fromMSecsSinceEpoch(
                    static_cast<qint64>(entry.value(QStringLiteral("playedAt")).toDouble()), QTimeZone::UTC)
                    .toString(Qt::ISODateWithMs);
        };
        const qint64 session = db.startHistorySession(
                QStringLiteral("flxxx3"), QStringLiteral("FLXXX3 history"), timeOf(entries.first()));
        for (const QJsonObject& entry : std::as_const(entries)) {
            const QString location = QUrl(entry.value(QStringLiteral("url")).toString()).toLocalFile();
            db.addHistoryTrack(session, byPath.value(pathKey(location)), timeOf(entry));
            ++n.flxxx3History;
        }
    }
    // Files hidden in FLXXX3 (kept as they are for now).
    const QJsonArray hidden =
            readJsonFile(QDir(settingsDir).filePath(QStringLiteral("flxxx3_hidden_files.json")))
                    .value(QStringLiteral("files"))
                    .toArray();
    db.setMeta(QStringLiteral("hidden_files"), QString::fromUtf8(QJsonDocument(hidden).toJson(QJsonDocument::Compact)));
    result.summary << QStringLiteral("FLXXX3 files: %1 notes (%2 without track), %3 history entries, %4 hidden files")
                              .arg(n.notes)
                              .arg(n.notesMissing)
                              .arg(n.flxxx3History)
                              .arg(hidden.size());

    db.setMeta(QStringLiteral("import_done"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    db.setMeta(QStringLiteral("import_summary"), result.summary.join(QLatin1Char('\n')));
    if (!db.commit()) {
        return fail(db.lastError());
    }
    result.ok = true;
    result.summary << QStringLiteral("%1 tracks in flxxx3.db, %2 ms").arg(db.trackCount()).arg(timer.elapsed());
    return result;
}

} // namespace flxxx3db
} // namespace mixxx
