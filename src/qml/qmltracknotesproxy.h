#pragma once

#include <QHash>
#include <QJSEngine>
#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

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
    QML_NAMED_ELEMENT(TrackNotes)
    QML_SINGLETON
  public:
    explicit QmlTrackNotesProxy(QObject* parent = nullptr);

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

    /// The note of a track (url or path): { rating, comment, modified, synced } or an empty map.
    Q_INVOKABLE QVariantMap note(const QString& url) const;
    Q_INVOKABLE bool hasNote(const QString& url) const;
    /// Stores stars (0..5) and comment of a track. `track` describes the track as the list knows
    /// it: url, title, artist, duration and its current `rating` / `comment` (the base values).
    /// When stars and comment are the same as the base values again, the note is removed.
    Q_INVOKABLE void setNote(const QVariantMap& track, int rating, const QString& comment);
    /// All notes that were not synchronised yet (for the synchronisation with the computer).
    Q_INVOKABLE QVariantList pendingNotes() const;

    /// The key of a track: the cleaned local path (lower case on Windows).
    static QString keyOf(const QString& urlOrPath);

  signals:
    void changed();

  private:
    void load();
    bool save();
    QString filePath() const;

    static inline UserSettingsPointer s_pConfig;
    QHash<QString, QVariantMap> m_notes;
    int m_revision = 0;
    bool m_loaded = false;
    bool m_backupDone = false;
};

} // namespace qml
} // namespace mixxx
