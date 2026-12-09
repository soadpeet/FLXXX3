#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QVariant>
#include <optional>

#include "preferences/usersettings.h"

namespace mixxx {
namespace flxxx3db {

/// FLXXX3's own library database (flxxx3.db in the settings folder), next to rekordbox's
/// master.db and the library database of Mixxx.
///
/// One SQLite file, not encrypted, the same layout on the computer and the phone. It holds
/// what FLXXX3 knows about a track (tags, rating, comment, analysis, cues, phrases, preview
/// waveform), the playlists, the history, where every value came from (rekordbox or FLXXX3,
/// and when) and the list of changes that still have to go to the other devices / rekordbox.
///
/// The layout is versioned (PRAGMA user_version): open() creates a new file or brings an
/// older one up to kSchemaVersion. A Database object belongs to the thread that opened it
/// (each object has its own connection).
class Database {
  public:
    static constexpr int kSchemaVersion = 3;

    /// <settings>/flxxx3.db
    static QString defaultPath(const UserSettingsPointer& pConfig);

    Database();
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    /// Opens (or creates) the file and brings the layout up to date.
    bool open(const QString& path, QString* pError = nullptr);
    void close();
    bool isOpen() const;
    int schemaVersion() const;
    QString lastError() const {
        return m_lastError;
    }
    QSqlDatabase database() const {
        return m_db;
    }

    /// Several changes in one go (much faster, all or nothing).
    bool begin();
    bool commit();
    void rollback();

    // ---- Tracks ----
    // Origins of values: "rekordbox", "flxxx3", "phone", "file" (tags of the file), "mixxx".
    struct Track {
        qint64 id = 0; // 0: new
        QString uuid;  // set on insert when empty
        QString title;
        QString artist;
        QString album;
        QString genre;
        QString label;
        QString remixer;
        QString composer;
        int year = 0;
        double bpm = 0.0;
        QString keyText;
        qint64 durationMs = 0;
        int rating = 0; // 0..5 stars
        QString comment;
        QVariant color; // RGB as int, or invalid
        int bitrate = 0;
        int sampleRate = 0;
        qint64 fileSize = 0;
        QString audioHash; // fingerprint of the audio (finds the AIFF of the computer and
                           // the MP3 of the phone as the same track)
        QString dateAdded;
        int playCount = 0;
        QString lastPlayed;
    };
    /// Inserts (id 0) or updates the track; sets id and uuid.
    bool saveTrack(Track* pTrack);
    std::optional<Track> track(qint64 trackId) const;
    bool removeTrack(qint64 trackId);
    int trackCount() const;

    /// One field of a track, e.g. "rating" or "comment" (the names of the columns of `tracks`),
    /// with its origin: remembered per field and put on the change list.
    bool setTrackField(qint64 trackId,
            const QString& field,
            const QVariant& value,
            const QString& origin);
    /// Who set a field last and when (empty if never set through setTrackField()).
    QString fieldOrigin(qint64 trackId, const QString& field) const;

    // ---- Files: where a track lies on which device ("pc", "phone", a stick id) ----
    bool setTrackFile(qint64 trackId,
            const QString& device,
            const QString& path,
            const QString& format = QString());
    qint64 trackIdForFile(const QString& device, const QString& path) const;
    QString trackFile(qint64 trackId, const QString& device) const;

    // ---- Sources: the id of a track in another library (rekordbox ContentID, Mixxx id) ----
    /// `stamp` changes when the source changed the track (only then is it read again).
    bool setTrackSource(qint64 trackId,
            const QString& source,
            const QString& sourceId,
            const QString& stamp);
    qint64 trackIdForSource(const QString& source, const QString& sourceId) const;
    QString sourceStamp(const QString& source, const QString& sourceId) const;

    // ---- Analysis ----
    struct Cue {
        enum class Kind {
            Memory = 0,
            Hot = 1,
            Loop = 2,
        };
        Kind kind = Kind::Hot;
        int slot = -1; // hot cue A = 0, B = 1, ...; -1 for memory cues
        double positionMs = 0.0;
        double lengthMs = 0.0; // loops
        QString name;
        QVariant color; // RGB as int, or invalid
    };
    /// Memory cues, then hot cues (by slot), then loops.
    QList<Cue> cues(qint64 trackId) const;
    /// Replaces all cues of the track.
    bool setCues(qint64 trackId, const QList<Cue>& cues, const QString& origin);

    /// The beat grid as Mixxx stores it (serialized beats).
    bool setBeatgrid(qint64 trackId,
            const QByteArray& data,
            const QString& version,
            const QString& origin);
    QByteArray beatgrid(qint64 trackId,
            QString* pVersion = nullptr,
            QString* pOrigin = nullptr) const;

    /// Phrases (intro, outro, end, ...) as JSON (not filled at present).
    bool setPhrases(qint64 trackId, const QJsonObject& phrases, const QString& origin);
    QJsonObject phrases(qint64 trackId) const;

    /// Waveforms by kind, e.g. "preview3band" (small, for the list rows). Stored compressed.
    bool setWaveform(qint64 trackId,
            const QString& kind,
            const QByteArray& data,
            const QString& origin);
    QByteArray waveform(qint64 trackId, const QString& kind) const;

    // ---- My Tags (like rekordbox: tags in groups) ----
    qint64 tagId(const QString& group, const QString& name, bool create);
    bool setTrackTags(qint64 trackId, const QList<qint64>& tagIds);
    QList<qint64> trackTags(qint64 trackId) const;

    // ---- Playlists and folders (a tree, ordered by seq) ----
    struct Playlist {
        qint64 id = 0; // 0: new
        QString uuid;
        qint64 parentId = 0; // 0: top level
        QString name;
        bool folder = false;
        int seq = 0;
        QString smartRules; // JSON of a smart list (empty: normal list)
    };
    bool savePlaylist(Playlist* pPlaylist);
    bool removePlaylist(qint64 playlistId); // with everything inside
    QList<Playlist> playlists() const;
    bool setPlaylistTracks(qint64 playlistId, const QList<qint64>& trackIds);
    QList<qint64> playlistTracks(qint64 playlistId) const;
    /// The id of a playlist in another library (rekordbox).
    bool setPlaylistSource(qint64 playlistId, const QString& source, const QString& sourceId);
    qint64 playlistIdForSource(const QString& source, const QString& sourceId) const;

    // ---- History ----
    /// `name`: e.g. the name of a rekordbox history; `started` empty: now.
    qint64 startHistorySession(const QString& device,
            const QString& name = QString(),
            const QString& started = QString());
    /// `played` empty: now.
    bool addHistoryTrack(qint64 sessionId, qint64 trackId, const QString& played = QString());

    // ---- Change list (what still has to go to the other side) ----
    struct Change {
        qint64 id = 0;
        QString entity; // "track", "playlist", "cue", ...
        QString entityUuid;
        QString op; // "set", "add", "remove", "create", "delete", "move", ...
        QJsonObject payload;
        QString origin;
        QString created;
    };
    /// Off: changes are not put on the change list (the first takeover is no change).
    void setChangeLogging(bool on) {
        m_changeLogging = on;
    }
    bool logChange(const QString& entity,
            const QString& entityUuid,
            const QString& op,
            const QJsonObject& payload,
            const QString& origin);
    /// Changes not yet delivered to `target` ("rekordbox", "phone", ...), oldest first.
    QList<Change> pendingChanges(const QString& target) const;
    bool markDelivered(const QString& target, const QList<qint64>& changeIds);

    // ---- Small settings of the database itself ----
    QString meta(const QString& key) const;
    bool setMeta(const QString& key, const QString& value);

  private:
    bool migrate();
    bool exec(const QString& sql);
    QString uuidOfTrack(qint64 trackId) const;
    void fail(const QString& error) const;

    QString m_connectionName;
    QSqlDatabase m_db;
    mutable QString m_lastError;
    bool m_changeLogging = true;
};

} // namespace flxxx3db
} // namespace mixxx
