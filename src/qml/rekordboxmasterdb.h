#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace mixxx {
namespace qml {

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
/// FLXXX3 on the computer: the rekordbox 6/7 library itself (master.db, an SQLCipher 4
/// database), read and written without rekordbox.xml.
///
/// Reading works on a copy of the files (rekordbox may be running). Writing only while
/// rekordbox is closed, and always after a backup of master.db into
/// Documents/FLXXX3-Backups/auto-<time> (the newest 20 are kept).
///
/// Entries that rekordbox marks as deleted (rb_local_deleted = 1) are left out: rekordbox keeps
/// them for its cloud sync, they are not in the collection any more.
///
/// Changes (JSON objects, "op"):
///   { op: "add",    playlist, track }           track into a playlist (at the end)
///   { op: "remove", playlist, track }           track out of a playlist
///   { op: "moveTrack", playlist, track, nth, before, beforeNth }
///                                               another place in the playlist: before the
///                                               track `before` ("": at the end); nth: which
///                                               one if a track is in it more than once
///   { op: "moveFile", track, from, to }         the file lies in another folder now (full
///                                               paths). If rekordbox has another path than
///                                               `from`, nothing at all is written.
///   { op: "create", id, parent, name, folder }  new playlist / folder; `id` is a temporary
///                                               id ("new-…") that later changes may use;
///                                               parent "" or "root": top level
///   { op: "rename", playlist, name }
///   { op: "delete", playlist }                  with everything inside (folder)
class RekordboxMasterDb {
  public:
    /// %APPDATA%/Pioneer/rekordbox/master.db
    static QString defaultPath();
    /// Where the backups go (Documents/FLXXX3-Backups).
    static QString backupRoot();
    /// rekordbox.exe is running (then master.db must not be written).
    static bool rekordboxRunning();
    /// Another value whenever the files (master.db and its -wal) have changed.
    static qint64 changeStamp(const QString& dbPath);

    /// Tracks and playlists in the form rekordbox.xml gives them to the sync:
    /// { tracks: [{ id, title, artist, album, genre, duration, bpm, key, rating, comment,
    ///   path, file }], playlists: [{ id, name, folder, children | tracks }] }.
    static QJsonObject readLibrary(const QString& dbPath, QString* pError);
    /// Everything for the takeover into flxxx3.db (read only, from a copy). Arrays of rows
    /// with the column names of rekordbox: "tracks" (djmdContent with the names of artist,
    /// album, genre, label, remixer, composer, key, the color code and the full path of the
    /// analysis file in "anlz"), "cues", "playlists", "playlistTracks", "myTags",
    /// "songMyTags", "histories", "historyTracks". Rows rekordbox marks as deleted are left out.
    static QJsonObject readForImport(const QString& dbPath, QString* pError);

    /// Applies the changes in one transaction (with `makeBackup` after a backup). Changes that
    /// no longer fit (playlist gone, track not in the collection) are skipped. `pNewIds` gets
    /// the real ids of the playlists made by "create" (temporary id -> id) and resolves the
    /// ones made earlier.
    static bool applyChanges(const QString& dbPath,
            const QJsonArray& changes,
            bool makeBackup,
            QHash<QString, QString>* pNewIds,
            QString* pError);
};

} // namespace qml
} // namespace mixxx
