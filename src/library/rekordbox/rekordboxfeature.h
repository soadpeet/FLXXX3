// This feature reads tracks, playlists and folders from removable Recordbox
// prepared devices (USB drives, etc), by parsing the binary *.PDB files
// stored on each removable device. It does not read the locally stored
// Rekordbox database (Collection).

// It draws heavily from the hard work completed here:

//      https://github.com/Deep-Symmetry/crate-digger

// And uses the C++ Kaitai Struct binary parsing libraries:

//      http://kaitai.io
//      https://github.com/kaitai-io/kaitai_struct
//      https://github.com/kaitai-io/kaitai_struct_cpp_stl_runtime

// The *.PDB C++ files:

//      rekordbox_pdb.h
//      rekordbox_pdb.cpp

// Were generated from the following structure definition file:

//      https://github.com/Deep-Symmetry/crate-digger/blob/master/src/main/kaitai/rekordbox_pdb.ksy

#pragma once

#include <QFuture>
#include <QDateTime>
#include <functional>
#include <optional>
#include <QHash>
#include <QVariant>
#include <QFutureWatcher>
#include <QStringListModel>
#include <QtConcurrentRun>
#include <fstream>

#include "library/baseexternallibraryfeature.h"
#include "library/baseexternalplaylistmodel.h"
#include "library/baseexternaltrackmodel.h"
#include <QSet>

#include "library/treeitemmodel.h"
#include "track/trackid.h"
#include "util/db/dbconnectionpool.h"
#include "util/parented_ptr.h"

class TrackCollectionManager;
class BaseExternalPlaylistModel;

class RekordboxPlaylistModel : public BaseExternalPlaylistModel {
    Q_OBJECT
  public:
    RekordboxPlaylistModel(QObject* parent,
            TrackCollectionManager* pTrackCollectionManager,
            QSharedPointer<BaseTrackCache> trackSource);
    TrackPointer getTrack(const QModelIndex& index) const override;
#ifdef FLXXX3
    /// FLXXX3: reads the Rekordbox data of the track (MP3 scan, analysis files,
    /// waveform) on a worker thread, so that a flicked list does not block the GUI thread.
    /// Returns true if the data is there already; otherwise trackPrefetched() follows.
    bool prefetchTrack(const QModelIndex& index) const;
    /// The track object made by prefetchTrack() for the waveform preview of a list row (a
    /// temporary track: not in the library database, no tags read). Null if not ready.
    TrackPointer previewTrack(const QModelIndex& index) const;
    /// True if the preview of the row was made before (no file is read to find out).
    bool hasPreview(const QModelIndex& index) const;
    /// True for a track of a music folder (no Rekordbox data; its own library entry counts).
    bool isFolderTrack(const QModelIndex& index) const;
    /// Its id in the library (without loading the track).
    TrackId folderTrackId(const QModelIndex& index) const;
#endif
    bool isColumnHiddenByDefault(int column) override;
    bool isColumnInternal(int column) override;

  protected:
    void initSortColumnMapping() override;

#ifdef FLXXX3
  signals:
    /// The Rekordbox data of the track at `location` was read by prefetchTrack().
    void trackPrefetched(const QString& location);
#endif
};

class RekordboxFeature : public BaseExternalLibraryFeature {
    Q_OBJECT
  public:
    RekordboxFeature(Library* pLibrary, UserSettingsPointer pConfig);
    ~RekordboxFeature() override;

    QVariant title() override;
    static bool isSupported();
    void bindLibraryWidget(WLibrary* libraryWidget,
            KeyboardEventFilter* keyboard) override;

    TreeItemModel* sidebarModel() const override;
#ifdef FLXXX3
    /// FLXXX3 on the computer: what rekordbox itself (master.db) knows about a file of the
    /// music folders. Beat grid and waveform come from its analysis file, the cues from
    /// master.db (the analysis files of the computer have none).
    struct LocalCue {
        int kind = 0; // 0 memory cue, 1-3 hot cue A-C, 5-11 hot cue D-J (as rekordbox)
        int inMs = 0;
        int outMs = -1; // of a loop, else -1
        // (A cue right at the start can lie a few milliseconds before 0: the -1 of "no end" is
        // then the larger one, and the cue became a loop without a length, which got lost.)
        bool isLoop() const {
            return outMs > 0 && outMs > inMs;
        }
        QString comment;
        int colorCode = 0; // hot cues: colour of rekordbox (ColorTableIndex), 0 = none
    };
    /// The 16 hot cue colours of rekordbox: RGB of a colour code (ColorTableIndex; invalid for
    /// 0 = no colour), and the code of an RGB colour (0: not one of the 16).
    static QVariant hotCueColorOfCode(int code);
    static int hotCueColorCode(int rgb);
    struct LocalTrack {
        QString anlzPath; // .../share/PIONEER/USBANLZ/.../ANLZ0000.DAT (may be empty)
        QString keyText;
        QVariant color;   // RGB as int, or invalid
        QList<LocalCue> cues;
        QString stamp;    // changes when rekordbox changed the track
        QString contentId; // the id of the track in rekordbox (and in flxxx3.db)
    };
    /// The whole table (by file location, see localKey()). `stampFile`: where the import keeps
    /// what it took over last (a track is read again only when rekordbox changed it).
    static void setLocalTracks(QHash<QString, LocalTrack> tracks, const QString& stampFile);
    static QString localKey(const QString& location);
    /// Files were moved (old -> new location): what the import took over counts for the new one.
    static void moveLocalStamps(const QList<QPair<QString, QString>>& moves);
    static void importDataForTrack(const TrackPointer& pTrack);
    /// A track analysed again in FLXXX3 (PREPARATION): its BPM and key of FLXXX3 are shown in
    /// place of those of rekordbox, its beat grid is in flxxx3.db.
    struct Reanalysed {
        double bpm = 0.0;
        QString keyText;
    };
    /// By the id of the track in rekordbox. `stampFile`: as for setLocalTracks(). `ownGrids`:
    /// from tracksWithOwnGrid(); the others were analysed again by rekordbox since, its values
    /// count for them.
    static QHash<QString, Reanalysed> reanalysedTracks(
            const QString& stampFile, const std::optional<QSet<QString>>& ownGrids);
    /// Tracks with a beat grid of FLXXX3 (analysed again or changed by hand); nothing when
    /// flxxx3.db cannot be read.
    static std::optional<QSet<QString>> tracksWithOwnGrid();
    /// Rekordbox knows this file and has an analysis of it.
    static bool hasLocalAnalysis(const QString& location);
    /// `pTrack` was just analysed again: kept for the next time (nothing to do for a track
    /// rekordbox does not know).
    static void keepReanalysed(const TrackPointer& pTrack);
    /// Beat grid, BPM and key of rekordbox again (the cues are the same in both).
    static bool restoreLocalAnalysis(const TrackPointer& pTrack);
    /// FLXXX3 sync, computer: the waveforms of rekordbox of a track (its id in rekordbox) for
    /// the phone, only the sections the waveform needs. Empty: rekordbox has none. `pStamp`:
    /// changes when rekordbox analyses the track again.
    /// `known`: the stamp the phone has; unchanged: empty, `*pStamp == known`. No analysis:
    /// stamp "none".
    static QByteArray waveformForSync(
            const QString& contentId, const QString& known, QString* pStamp);
    /// The same for a file that rekordbox does not know or did not analyse: waveform and beat
    /// grid of the analysis of FLXXX3 itself. `database`: the library of FLXXX3.
    static QByteArray ownWaveformForSync(const QString& location,
            const QString& known,
            const QSqlDatabase& database,
            const UserSettingsPointer& pConfig,
            QString* pStamp);
    // ---- FLXXX3 sync: hot cues and memory cues (times as rekordbox on the computer has them) ----
    /// The cues as one text (sorted, no cues: empty) and back. Equal: a few ms do not count.
    static QString cuesToText(QList<LocalCue> cues);
    static QList<LocalCue> cuesFromText(const QString& text);
    static bool sameCues(const QList<LocalCue>& a, const QList<LocalCue>& b);
    /// More memory cues than FLXXX3 shows: they are never sent back (would drop the rest).
    static bool tooManyMemoryCues(const QList<LocalCue>& cues);
    /// Computer: how much later its times for this file are than the music (ms).
    static double cueLeadMs(const QString& location);
    /// Computer: the cues of a track of rekordbox (by its id there) as FLXXX3 has them now;
    /// nothing: not such a track. And new ones for it (from the phone).
    static std::optional<QList<LocalCue>> localCues(const QString& contentId);
    static QHash<QString, LocalTrack> localTracks();
    static void setLocalCues(const QString& contentId, const QList<LocalCue>& cues);
    /// The cues on a track. `leadMs`: from cueLeadMs() of the computer (phone), nothing: this
    /// is the computer. `known`: cues that were put on the track before, their exact times are
    /// given back for those that did not move.
    static QList<LocalCue> trackCues(const TrackPointer& pTrack,
            std::optional<double> leadMs,
            const QList<LocalCue>& known = {});
    /// Replaces all hot cues and memory cues of a track. False: not possible (sample rate).
    static bool setTrackCues(const TrackPointer& pTrack,
            std::optional<double> leadMs,
            const QList<LocalCue>& cues);
    /// Phone: called with every track that is loaded into a player (before it is loaded).
    static void setTrackLoadHandler(std::function<void(const TrackPointer&)> handler);
    /// FLXXX3 sync, phone: file location -> where the waveforms of rekordbox taken over from
    /// the computer lie (path without extension; empty: none).
    static void setSyncedWaveformLookup(std::function<QString(const QString&)> lookup);
    /// FLXXX3 sync, phone: called (in any thread) when a beat grid was changed by hand on a deck.
    static void setGridEditedHandler(std::function<void(const QString& location,
                    const QString& version,
                    const QByteArray& grid,
                    int sampleRate)> handler);
    /// FLXXX3 sync, computer: a beat grid changed on the phone (`modified`: when). Kept in
    /// flxxx3.db and put on `pTrack` (the file here, may be null). `offsetMs`: the
    /// syncedTimingOffsetMs() there (an older FLXXX3: not known). Returns "taken", "older"
    /// (changed here since: that one counts), "format" (unreadable)
    /// or "unknown" (rekordbox does not know the track).
    static QString takePhoneGrid(const QString& contentId,
            const QString& version,
            const QByteArray& grid,
            int sampleRate,
            std::optional<double> offsetMs,
            const QDateTime& modified,
            const TrackPointer& pTrack);
    /// FLXXX3 sync, phone: how much later the times of rekordbox are than the times of this file
    /// here, in ms (encoder silence of MP3 files).
    static double syncedTimingOffsetMs(const QString& location);
    /// flxxx3.db: beat grid and waveform previews of the tracks of rekordbox come from there
    /// (empty: from the analysis files of rekordbox).
    static void setOwnDatabase(const QString& path);
    /// Called (GUI thread) when the cues of a loaded track of rekordbox were changed on a
    /// deck: its file and the cues as rekordbox keeps them. Beat grid changes go into
    /// flxxx3.db by themselves.
    static void setLocalCuesChangedHandler(
            std::function<void(const QString& location, const QList<LocalCue>& cues)> handler);
    /// True if the folder holds a Rekordbox export (PIONEER/rekordbox/export.pdb).
    /// Such library folders are read like a stick.
    static bool hasRekordboxExport(const QString& folderPath);
    /// The sources of the combined list. limited = false: all sticks (PLAYER mode).
    /// true (DJ mode): the sticks whose id is not in `off`, and the music folders if `folders`.
    static void chooseSources(bool limited, const QStringList& off, bool folders);
    /// DJ mode: shows a playlist of the library of the player (PLAYER / PREPARATION) in the
    /// track list. `tracks`: { location, title, artist, album, genre, comment, key, bpm,
    /// duration, rating, year } in its order. Nothing happens when it is shown like that already.
    static void showOwnPlaylist(const QString& key, const QVariantList& tracks);
    /// What the library of the player knows about the files of the music folders (rekordbox,
    /// the sync, own analysis), by localKey(): shown in the list of the DJ mode like the export
    /// of a stick. Empty or 0: the value of the library of FLXXX3 stays.
    struct FolderTrackInfo {
        QString title;
        QString artist;
        QString album;
        QString genre;
        QString comment;
        QString key;
        double bpm = 0.0;
        int year = 0;
        int rating = 0;
    };
    static void setFolderTrackInfo(QHash<QString, FolderTrackInfo> info);

    /// Waveform previews of the list rows for files of the computer (not a stick): from the
    /// analysis file of rekordbox on this computer, else from the own stored analysis.
    /// prefetchFolderPreview() returns true if the preview is ready; otherwise it is read on
    /// the worker thread of the list previews and `done` runs on the GUI thread afterwards.
    /// folderPreviewTrack() is the temporary track that holds it (null: none).
    static bool prefetchFolderPreview(const QString& location,
            TrackId trackId,
            double durationSeconds,
            UserSettingsPointer pConfig,
            mixxx::DbConnectionPoolPtr pDbConnectionPool,
            std::function<void()> done);
    static bool hasFolderPreview(const QString& location);
    /// For the takeover into flxxx3.db: reads beat grid and waveform summary of the analysis
    /// file `anlzPath` (.DAT of rekordbox on this computer) onto `pTrack` (a temporary track
    /// with sample rate and duration set). Any thread.
    static void readAnalysisForImport(const TrackPointer& pTrack, const QString& anlzPath);
    static TrackPointer folderPreviewTrack(const QString& location);
    /// New results of the own analysis: previews that were missing or came from the own
    /// analysis are read again.
    static void forgetOwnPreviews();
#endif

  public slots:
    void activate() override;
    void activateChild(const QModelIndex& index) override;
    void refreshLibraryModels();
    void onRekordboxDevicesFound();
    void onTracksFound();

  private slots:
    void htmlLinkClicked(const QUrl& link);
#ifdef FLXXX3
    void checkRemovableVolumes();
    void onMountedVolumesRead();
    void parseNextDevice();
    void rebuildAllSticksList();
#endif

  private:
    QString formatRootViewHtml() const;
    std::unique_ptr<BaseSqlTableModel> createPlaylistModelForPlaylist(
            const QVariant& data) override;

    parented_ptr<TreeItemModel> m_pSidebarModel;
    parented_ptr<RekordboxPlaylistModel> m_pRekordboxPlaylistModel;

    QFutureWatcher<QList<TreeItem*>> m_devicesFutureWatcher;
    QFuture<QList<TreeItem*>> m_devicesFuture;
    QFutureWatcher<QString> m_tracksFutureWatcher;
    QFuture<QString> m_tracksFuture;
    // The worker thread that reads a device builds the playlist tree into this detached item,
    // which nothing else touches; when it is done the GUI thread copies the entries into the
    // sidebar (attachParsedTree). Before, the worker read and extended the sidebar item itself
    // while the GUI thread used it: data races that corrupted memory (random crashes).
    std::unique_ptr<TreeItem> m_pParseTree;
    QString m_parseDevicePath;
    void startDeviceParse(TreeItem* pDevice);
    // Looks for sticks (and FLXXX3: library folders with a Rekordbox export) on a worker thread.
    void startDeviceSearch();
    void attachParsedTree();
    QString m_title;

    QSharedPointer<BaseTrackCache> m_trackSource;
#ifdef FLXXX3
    // FLXXX3: ids of the removable volumes mounted at the last check.
    QSet<QString> m_mountedVolumes;
    // Reading /proc/self/mountinfo takes 3-10 ms, so it runs off the GUI thread.
    QFutureWatcher<QSet<QString>> m_mountedFutureWatcher;
    bool m_volumesChecked = false;
    bool m_silentParse = false;
    bool m_manualScan = false;
    bool m_shown = false;
    QString m_devicePlaylist;
    QStringList m_devicePlaylists;
    // The playlist the user opened (empty: all tracks); kept across rescans.
    QString m_userPlaylist;
    void showCurrentList();
    // The playlist of the player that was opened last (its name in the tables, its tracks).
    QString m_ownPlaylist;
    QVariantList m_ownTracks;
    bool fillOwnPlaylist();
    void refreshSources();
    bool isSourceActive(const QString& devicePath) const;
    bool rebuildFolderTracks();
    QSet<TrackId> applyFolderTrackInfo();
    void onLibraryTracksChanged(const QSet<TrackId>& trackIds);
    // Music folders without a Rekordbox export.
    QStringList m_plainFolders;
    // What the rows of the music folders were made from (empty: not made yet).
    QString m_folderStamp;
    QTimer m_folderTimer;
    // Library folders at the last check: those with a Rekordbox export are read like a stick.
    QStringList m_libraryFolders;
#endif
};

#ifdef BUILD_TESTING
// FLXXX3: entry points for the tests (src/test/rekordboxfeature_test.cpp).
#include "audio/types.h"
#include "track/track_decl.h"
#include "track/trackid.h"
#include "util/db/dbconnectionpool.h"
class QSqlDatabase;
class TreeItem;
namespace mixxx::rekordboxtest {
// The export.pdb of a stick or folder (empty if there is none).
QString findPdbPath(const QString& devicePath);
// The temporary tables the import fills (rekordbox_library, _playlists, _playlist_tracks).
void createTables(QSqlDatabase& database);
// Reads the export.pdb of devicePath into the tables and the playlist tree below
// pDeviceItem; returns devicePath, or an empty string if the database could not be opened.
QString parseDevice(mixxx::DbConnectionPoolPtr dbConnectionPool,
        const QString& device,
        const QString& devicePath,
        TreeItem* pDeviceItem);
// Puts beat grid, cues and waveform from the analysis files (anlzPath: the .DAT file) on
// the track, as on loading a track from a stick (without timing offset).
void readAnalysis(const TrackPointer& track,
        mixxx::audio::SampleRate sampleRate,
        const QString& anlzPath);
} // namespace mixxx::rekordboxtest
#endif
