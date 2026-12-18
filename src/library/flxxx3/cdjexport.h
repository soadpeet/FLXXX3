#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

#include "library/flxxx3/flxxx3db.h"

namespace mixxx {
namespace flxxx3db {

/// Export of playlists for Pioneer CDJs / XDJs: on a stick or into a folder, laid out like
/// rekordbox does it (Contents/ with the songs, PIONEER/rekordbox/export.pdb with the library,
/// PIONEER/USBANLZ/ with the analysis files: beat grid, cues, waveforms).
///
/// The analysis files of rekordbox (on this computer) are taken over when there are any, with the
/// cues of FLXXX3 and the path on the stick; otherwise beat grid and cues come from flxxx3.db.
///
/// A later export onto the same target adds its playlists (a playlist of the same name in the
/// same folder is replaced): what was exported is remembered in
/// PIONEER/rekordbox/flxxx3-export.json.
///
/// Songs without waveform of rekordbox get the waveform of FLXXX3 (in the formats of rekordbox).
/// Also written: exportLibrary.db (CDJ-3000X, OPUS-QUAD, XDJ-AZ; computer only) and the covers
/// (PIONEER/Artwork, from the tags of the songs). Not written: exportExt.pdb (only My Tags).
///
/// AI disclaimer: this file was written autonomously by an AI agent (Claude).
class CdjExport {
  public:
    enum class Target {
        Empty,     ///< no library there
        Flxxx3,    ///< written by FLXXX3 before (playlists are added)
        Rekordbox, ///< written by rekordbox (is moved aside when replaced)
    };
    static Target targetKind(const QString& root);

    struct Result {
        QString error; // empty: done
        int tracks = 0;
        int copied = 0;
        int playlists = 0;
        int withoutWaveform = 0;
        int withArtwork = 0;
        QStringList warnings;
        QString movedAside; // folder with the library of rekordbox that was there
    };
    /// false: stop.
    using Progress = std::function<bool(int done, int total, const QString& what)>;

    /// A song that is not in flxxx3.db (only in the music folders: in the library of Mixxx).
    struct LooseTrack {
        Database::Track track; // uuid: stays the same for the same file
        QString path;          // on this computer
        QByteArray grid;       // serialized beats of Mixxx
        QString gridVersion;
        QList<Database::Cue> cues;
    };
    /// The songs of lists as the library shows them (with changes not in flxxx3.db yet).
    struct ListContents {
        QHash<qint64, QStringList> paths; // list of flxxx3.db -> files in order
        QHash<QString, LooseTrack> loose; // key: looseKey(path)
        // Waveforms of FLXXX3 (compressed file in settings/analysis), for songs that
        // rekordbox did not analyse. Key: looseKey(path).
        QHash<QString, QString> waveformFiles;
    };
    static QString looseKey(const QString& path);

    /// `playlistIds`: playlists or folders of flxxx3.db (a folder with everything inside).
    /// `contents`: lists in there are taken from it instead of flxxx3.db.
    /// Runs in a worker thread (opens its own connection to the database).
    static Result run(const QString& dbPath,
            const QString& root,
            const QList<qint64>& playlistIds,
            const Progress& progress,
            const ListContents& contents = ListContents());

    /// The export database alone (for tests): tracks, playlists as in the manifest.
    static QByteArray buildPdb(const QByteArray& manifestJson);
    /// exportLibrary.db (Device Library Plus, encrypted) of the manifest; error or empty.
    /// Computer only (SQLCipher); elsewhere an error.
    static QString writeLibraryPlus(const QByteArray& manifestJson, const QString& path);
};

} // namespace flxxx3db
} // namespace mixxx
