#pragma once

#include <QSet>
#include <QHash>
#include <QJSEngine>
#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

#include "preferences/usersettings.h"

namespace mixxx {
namespace qml {

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
/// FLXXX3 PLAYER mode: the stars and comments that were given to tracks in FLXXX3.
///
/// A note is kept per file (key: the cleaned file path) together with what is needed to find the
/// same track on another computer later (file name, artist, title, length) and the values the
/// track had before (base), so that a later synchronisation can see what was changed here.
/// Nothing is ever written into the music files or into the Rekordbox data of a stick.
///
/// The notes are stored in <settings>/flxxx3_track_notes.json. The file is written as a whole
/// into a temporary file that then replaces the old one (QSaveFile), so a crash or a full disk
/// never leaves a half written file. A file that cannot be read is kept under another name.
class QmlTrackNotesProxy : public QObject {
    Q_OBJECT
    // Changes with every change of a note (for bindings in the lists).
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    // Notes that were not synchronised yet.
    Q_PROPERTY(int pendingCount READ pendingCount NOTIFY changed)
    // Values changed here and on the PC differently (to be decided, see conflicts()).
    Q_PROPERTY(int conflictCount READ conflictCount NOTIFY changed)
    QML_NAMED_ELEMENT(TrackNotes)
    QML_SINGLETON
  public:
    explicit QmlTrackNotesProxy(QObject* parent = nullptr);
    ~QmlTrackNotesProxy() override;

    static QmlTrackNotesProxy* create(
            QQmlEngine* pQmlEngine, [[maybe_unused]] QJSEngine* pJsEngine) {
        return new QmlTrackNotesProxy(pQmlEngine);
    }
    static void registerUserSettings(UserSettingsPointer pConfig) {
        s_pConfig = std::move(pConfig);
    }

    int revision() const {
        return m_revision;
    }
    int pendingCount() const;
    int conflictCount() const;
    /// The one instance QML made (null before QML first used TrackNotes).
    static QmlTrackNotesProxy* instance() {
        return s_pInstance;
    }

    /// The note of a track (url or path): { rating, comment, modified, synced } or an empty map.
    Q_INVOKABLE QVariantMap note(const QString& url) const;
    Q_INVOKABLE bool hasNote(const QString& url) const;
    /// Stores stars (0..5) and comment of a track. `track` describes the track as the list knows
    /// it: url, title, artist, duration and its current `rating` / `comment` (the base values).
    /// When stars and comment are the same as the base values again, the note is removed.
    Q_INVOKABLE void setNote(const QVariantMap& track, int rating, const QString& comment);
    /// Only the stars (the comment stays as it is).
    Q_INVOKABLE void setRating(const QVariantMap& track, int rating);
    /// Only the comment (the stars stay as they are).
    Q_INVOKABLE void setComment(const QVariantMap& track, const QString& comment);
    /// Changes a text of a track: "title", "artist", "album", "genre" or "year". Kept in the note as
    /// `fields` (with the value before the first change in `baseFields`); the value it had
    /// before removes the change again.
    Q_INVOKABLE void setField(const QVariantMap& track, const QString& name, const QString& value);
    /// Many changes at once: between these two the file is written and changed() sent only once.
    Q_INVOKABLE void beginBatch();
    Q_INVOKABLE void endBatch();
    /// Sync: the hot cues and memory cues of a track were changed on this phone (`value`, as
    /// RekordboxFeature::cuesToText()); `base`: those it had from the computer.
    void setCues(const QVariantMap& track, const QString& value, const QString& base);
    /// Called after resolveConflict() for "cues" with the two values.
    static void setCueConflictHandler(std::function<void(const QString& key,
                    bool keepPhone,
                    const QString& phone,
                    const QString& pc)> handler) {
        s_cueConflictHandler = std::move(handler);
    }
    /// They are not on the computer yet (also: a conflict is open).
    bool cuesPending(const QString& url) const;
    /// All notes that were not synchronised yet (for the synchronisation with the computer).
    Q_INVOKABLE QVariantList pendingNotes() const;

    // ---- Synchronisation with the computer (QmlPcSyncProxy) ----
    // The values of a note by name: "rating", "comment", "title", "artist", "album", "genre",
    // "cues".
    /// What the note changed: field -> {value, base} (only fields that differ from the base).
    static QVariantMap changedFields(const QVariantMap& note);
    /// The PC answered a sent note (`modified`: the time of the note when it was sent; a note
    /// changed since is left as it is). `accepted`: fields the PC has now; `conflicts`: field ->
    /// the value on the PC (that changed differently since).
    void noteSent(const QString& key,
            const QString& modified,
            const QStringList& accepted,
            const QVariantMap& conflicts);
    /// The values the PC has now for the track of the note (field -> value). Fields not changed
    /// here (or already on the PC) follow them, so changes made in rekordbox show up here.
    void takePcValues(const QString& key, const QVariantMap& values);
    QStringList noteKeys() const {
        return m_notes.keys();
    }
    /// The open conflicts: [{ key, title, artist, field, phone, pc }].
    Q_INVOKABLE QVariantList conflicts() const;
    /// Decides a conflict: `keepPhone` sends the value of the phone again (it then replaces the
    /// one of the PC), otherwise the value of the PC is taken here.
    Q_INVOKABLE void resolveConflict(const QString& key, const QString& field, bool keepPhone);

    /// The key of a track: the cleaned local path (lower case on Windows).
    static QString keyOf(const QString& urlOrPath);

    /// A quick rough waveform of a file (like simple music players show at once): the peak
    /// level 0..1 at `points` places spread over the track, read in the background from short
    /// pieces of the audio. Answers with sketchReady(url, levels); kept for the last tracks.
    Q_INVOKABLE void sketch(const QString& url, int points);

    /// Listening history of the music player (newest first, at most 500 tracks), kept in
    /// <settings>/flxxx3_history.json. `track`: url, title, artist, album, duration.
    Q_INVOKABLE void addHistory(const QVariantMap& track);
    /// The history: the tracks with `playedAt` (ms since 1970); `url` is empty when the file is
    /// not on this device any more.
    Q_INVOKABLE QVariantList history();
    Q_INVOKABLE void clearHistory();

  signals:
    void changed();
    void historyChanged();
    void sketchReady(const QString& url, const QVariantList& levels);

  public:
    /// Files were moved (old -> new path): notes and history follow them.
    void moveFiles(const QList<QPair<QString, QString>>& moves);

  private:
    QVariantMap startNote(const QVariantMap& track) const;
    void storeNote(const QVariantMap& track, QVariantMap note);
    void load();
    bool save();
    void notesChanged();
    int m_batch = 0;
    bool m_batchChanged = false;
    QString filePath() const;

    static inline UserSettingsPointer s_pConfig;
    static inline QmlTrackNotesProxy* s_pInstance = nullptr;
    static inline std::function<void(const QString&, bool, const QString&, const QString&)>
            s_cueConflictHandler;
    QHash<QString, QVariantMap> m_notes;
    int m_revision = 0;
    bool m_loaded = false;
    bool m_backupDone = false;
    QHash<QString, QVariantList> m_sketches; // url -> levels (the last few tracks)
    QStringList m_sketchOrder;
    void loadHistory();
    void saveHistory();
    QVariantList m_history;
    bool m_historyLoaded = false;
};

} // namespace qml
} // namespace mixxx
