#pragma once

#include <QFuture>
#include <QDateTime>
#include <QHash>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>

#include "library/flxxx3/cdjexport.h"
#include <memory>
#include <optional>

#include "preferences/usersettings.h"
#include "qml/qmltrackproxy.h"
#include "track/track_decl.h"

class QNetworkAccessManager;
class QTcpServer;
class QTcpSocket;
class QUdpSocket;
class QTimer;

namespace mixxx {
namespace qml {

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
/// FLXXX3 WLAN SYNC between the computer and the phone.
///
/// The computer (Windows) is the server: it answers in the home network (TCP port 47400, a
/// small HTTP server) and can be found by a UDP broadcast (port 47401). A phone pairs once with
/// a 6-digit code that the computer shows for 5 minutes; then it gets a token and fetches the
/// Rekordbox collection of the computer: tracks with stars, comment, key, BPM, cues and the
/// playlists. The computer only READS rekordbox.xml, it never writes it.
///
/// The phone (client) stores what it fetched in <settings>/flxxx3_pc_library.json and finds
/// the same tracks among its own files: by file name (without extension, MP3 on the phone vs.
/// AIFF on the computer), then by artist and title, each time with the length (+- 2 s).
/// Tracks that fit more than one file are marked "ambiguous" and are left for the user.
class QmlPcSyncProxy : public QObject {
    Q_OBJECT
    // ---- computer (server) ----
    Q_PROPERTY(bool serverAvailable READ serverAvailable CONSTANT)
    Q_PROPERTY(bool serverEnabled READ serverEnabled WRITE setServerEnabled NOTIFY serverChanged)
    Q_PROPERTY(bool serverRunning READ serverRunning NOTIFY serverChanged)
    /// Computer: a deck plays in the DJ mode, the library is not read again meanwhile.
    Q_PROPERTY(bool onAir MEMBER m_onAir NOTIFY onAirChanged FINAL)
    Q_PROPERTY(QString serverError READ serverError NOTIFY serverChanged)
    Q_PROPERTY(QStringList addresses READ addresses NOTIFY serverChanged)
    Q_PROPERTY(QString pairingCode READ pairingCode NOTIFY serverChanged)
    Q_PROPERTY(QVariantList pairedDevices READ pairedDevices NOTIFY serverChanged)
    Q_PROPERTY(QString xmlPath READ xmlPath WRITE setXmlPath NOTIFY serverChanged)
    Q_PROPERTY(QString computerName READ computerName CONSTANT)
    // Names of the phones that reached this computer in the last seconds.
    Q_PROPERTY(QStringList connectedDevices READ connectedDevices NOTIFY serverChanged)
    // "Connect phone" on the computer: waiting for a paired phone (startWaiting). The phone
    // that came while waiting (empty: none yet), a sync it was asked for, and its result.
    Q_PROPERTY(bool waiting READ waiting NOTIFY serverChanged)
    Q_PROPERTY(QString sessionPhone READ sessionPhone NOTIFY serverChanged)
    Q_PROPERTY(bool sessionSyncing READ sessionSyncing NOTIFY serverChanged)
    Q_PROPERTY(QString sessionResult READ sessionResult NOTIFY serverChanged)
    // ---- phone (client) ----
    Q_PROPERTY(bool paired READ paired NOTIFY clientChanged)
    Q_PROPERTY(QString pcName READ pcName NOTIFY clientChanged)
    Q_PROPERTY(QString pcHost READ pcHost NOTIFY clientChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY clientChanged)
    Q_PROPERTY(QString status READ status NOTIFY clientChanged)
    Q_PROPERTY(QString lastSync READ lastSync NOTIFY clientChanged)
    Q_PROPERTY(QVariantList foundComputers READ foundComputers NOTIFY clientChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY clientChanged)
    // Phone: the paired computer answered the last check.
    Q_PROPERTY(bool pcOnline READ pcOnline NOTIFY clientChanged)
    // Phone, "Connect to PC": "idle", "searching", "connected", "failed".
    Q_PROPERTY(QString connectState READ connectState NOTIFY clientChanged)
    // What the last sync brought (counts for the screen).
    Q_PROPERTY(int trackCount READ trackCount NOTIFY libraryChanged)
    Q_PROPERTY(int playlistCount READ playlistCount NOTIFY libraryChanged)
    Q_PROPERTY(int matchedCount READ matchedCount NOTIFY libraryChanged)
    Q_PROPERTY(int ambiguousCount READ ambiguousCount NOTIFY libraryChanged)
    Q_PROPERTY(int missingCount READ missingCount NOTIFY libraryChanged)
    // Phone: files of the music folders that the computer does not know.
    Q_PROPERTY(int phoneOnlyCount READ phoneOnlyCount NOTIFY libraryChanged)
    // ---- playlists (rekordbox library from master.db) ----
    // The playlists can be changed (the collection comes from master.db, not rekordbox.xml).
    Q_PROPERTY(bool playlistsEditable READ playlistsEditable NOTIFY libraryChanged)
    // Changes not yet in rekordbox (computer: not yet written; phone: not yet sent).
    Q_PROPERTY(int pendingChanges READ pendingChanges NOTIFY changesChanged)
    // "" (all written / sent), "waiting" (computer: rekordbox is open), "sending" (phone),
    // otherwise an error.
    Q_PROPERTY(QString changesState READ changesState NOTIFY changesChanged)
    // Tag view of the computer: texts that are not in their files yet (the song is loaded), and
    // how many edits can be taken back.
    Q_PROPERTY(int tagsWaiting READ tagsWaiting NOTIFY tagEditsChanged)
    Q_PROPERTY(int tagUndoCount READ tagUndoCount NOTIFY tagEditsChanged)
    // IMPORT FROM REKORDBOX: "" (not yet), "importing", "done HH:mm" or the error.
    Q_PROPERTY(QString importState READ importState NOTIFY importStateChanged)
    // EXPORT FOR CDJ: "" (nothing), "running", "done", "error"; the text and 0..1 with it.
    Q_PROPERTY(QString exportState READ exportState NOTIFY exportChanged)
    Q_PROPERTY(QString exportText READ exportText NOTIFY exportChanged)
    Q_PROPERTY(double exportProgress READ exportProgress NOTIFY exportChanged)
    // Computer: master.db of rekordbox (empty setting: the usual place).
    Q_PROPERTY(QString dbPath READ dbPath WRITE setDbPath NOTIFY serverChanged)
    // Computer: the music folders of FLXXX3 are the library; rekordbox tracks outside of them
    // are only in the playlists (count and their folders), and tracks rekordbox does not know.
    Q_PROPERTY(int outsideCount READ outsideCount NOTIFY libraryChanged)
    Q_PROPERTY(QStringList outsideFolders READ outsideFolders NOTIFY libraryChanged)
    Q_PROPERTY(int ownCount READ ownCount NOTIFY libraryChanged)
    // Computer: unusually many changes wait for master.db; they are written only after a
    // confirmation (changesState "confirm").
    Q_PROPERTY(int changesWeight READ changesWeight NOTIFY changesChanged)
    QML_NAMED_ELEMENT(PcSync)
    QML_SINGLETON
  public:
    explicit QmlPcSyncProxy(QObject* parent = nullptr);
    ~QmlPcSyncProxy() override;

    static QmlPcSyncProxy* create(
            QQmlEngine* pQmlEngine, [[maybe_unused]] QJSEngine* pJsEngine) {
        return new QmlPcSyncProxy(pQmlEngine);
    }
    /// The one instance QML made (null before QML first used PcSync).
    static QmlPcSyncProxy* instance();
    static void registerUserSettings(UserSettingsPointer pConfig) {
        s_pConfig = std::move(pConfig);
    }

    static constexpr quint16 kTcpPort = 47400;
    static constexpr quint16 kUdpPort = 47401;

    // ---- computer (server) ----
    bool serverAvailable() const;
    bool serverEnabled() const {
        return m_serverEnabled;
    }
    void setServerEnabled(bool enabled);
    bool serverRunning() const;
    QString serverError() const {
        return m_serverError;
    }
    QStringList addresses() const;
    QString pairingCode() const;
    QVariantList pairedDevices() const;
    QString xmlPath() const;
    void setXmlPath(const QString& path);
    QString computerName() const;
    QStringList connectedDevices() const;
    bool waiting() const {
        return m_waiting;
    }
    QString sessionPhone() const;
    bool sessionSyncing() const {
        return m_sessionSyncing;
    }
    QString sessionResult() const {
        return m_sessionResult;
    }

    /// Computer: "Connect phone" pressed: the sync is switched on and the computer waits for a
    /// paired phone; the first one that says hello is the phone of this session.
    Q_INVOKABLE void startWaiting();
    Q_INVOKABLE void stopWaiting();
    /// Computer: asks the phone of this session to fetch the collection (it does so at its
    /// next hello, within a few seconds).
    Q_INVOKABLE void requestSync();

    /// A new pairing code, valid for 5 minutes.
    Q_INVOKABLE void newPairingCode();
    /// Seconds the pairing code is still valid (0: no code).
    Q_INVOKABLE int pairingSecondsLeft() const;
    /// Removes a paired phone (its token no longer works).
    Q_INVOKABLE void removeDevice(const QString& id);
    /// Reads rekordbox.xml and tells what is in it: { ok, tracks, playlists, error }.
    Q_INVOKABLE QVariantMap checkXml() const;
    /// Computer: takes the collection from its own rekordbox.xml (source "rekordbox" of the
    /// music player). The tracks play from their paths when the files are there. Reads the
    /// file again only when it changed since the last time.
    Q_INVOKABLE void loadLocalCollection();
    /// Computer: tracks were analysed, the list is read again.
    Q_INVOKABLE void refreshAnalysis();

    // ---- phone (client) ----
    bool paired() const {
        return !m_token.isEmpty();
    }
    QString pcName() const {
        return m_pcName;
    }
    QString pcHost() const {
        return m_host;
    }
    bool busy() const {
        return m_busy;
    }
    QString status() const {
        return m_status;
    }
    QString lastSync() const;
    QVariantList foundComputers() const {
        return m_found;
    }
    bool searching() const {
        return m_searching;
    }
    bool pcOnline() const {
        return m_pcOnline;
    }
    QString connectState() const {
        return m_connectState;
    }
    int trackCount() const;
    int playlistCount() const;
    int matchedCount() const {
        return m_matched;
    }
    int phoneOnlyCount() const {
        return static_cast<int>(m_phoneOnly.size());
    }
    int ambiguousCount() const {
        return m_ambiguous;
    }
    int missingCount() const {
        return m_missing;
    }

    /// Looks for computers with FLXXX3 in the home network (about 2 seconds).
    Q_INVOKABLE void discover();
    /// Pairs with the computer at `host` with the code it shows. `deviceName` is shown there.
    Q_INVOKABLE void pair(const QString& host, const QString& code, const QString& deviceName);
    /// Fetches the Rekordbox collection of the paired computer.
    Q_INVOKABLE void sync();
    /// Forgets the computer (the fetched collection stays until the next pairing).
    Q_INVOKABLE void unpair();
    /// Phone, "Connect to PC" (paired): looks for the computer (last address and the home
    /// network) and stays connected (a hello every few seconds) until disconnectFromPc.
    Q_INVOKABLE void connectToPc();
    Q_INVOKABLE void disconnectFromPc();
    /// Finds the fetched tracks among the files of the phone again (after reading in folders).
    Q_INVOKABLE void rematch();
    /// Reads the tags of these files again (changed with another program, Mp3tag for example):
    /// title, artist, album, genre, year and cover go onto the tracks of the library; empty
    /// tags change nothing, and stars, key, BPM, beat grid and cues stay. In the background,
    /// answers with tagsRead() in parts. The player puts the texts into its lists (and those
    /// of rekordbox tracks on the way to rekordbox), like with "Edit info".
    Q_INVOKABLE void readTags(const QStringList& urls);

    // ---- tag view of the computer ----
    /// Writes texts into the tags of the file: `fields` name -> text ("title", "artist",
    /// "album", "genre", "year", "comment"); `was`: what FLXXX3 showed before (for
    /// undoTagEdit()). In the background; a song that is loaded waits until it is not any more
    /// (also over a restart). An error comes with tagEditFailed(). The lists of FLXXX3 are not
    /// changed here (TrackNotes).
    Q_INVOKABLE void writeTags(
            const QString& url, const QVariantMap& fields, const QVariantMap& was);
    /// Gives the file another name (`name` without the ending). FLXXX3 follows at once,
    /// rekordbox with EXPORT. Returns why not ("" when it is on its way).
    Q_INVOKABLE QString renameFile(const QString& url, const QString& name);
    /// Takes the last edit back, in the file as well: { url, fields } to show again in the
    /// lists, { busy: true } while a file is being written, or empty.
    Q_INVOKABLE QVariantMap undoTagEdit();
    int tagsWaiting() const;
    int tagUndoCount() const {
        return static_cast<int>(m_tagsDone.size());
    }

    // ---- playlists ----
    bool playlistsEditable() const;
    int pendingChanges() const {
        return static_cast<int>(m_changes.size());
    }
    QString changesState() const {
        return m_changesState;
    }
    QString dbPath() const;
    void setDbPath(const QString& path);

    /// All playlists and folders in tree order: [{ id, name, folder, depth, count }].
    Q_INVOKABLE QVariantList playlistList() const;
    /// The ids of the playlists that hold the track.
    Q_INVOKABLE QStringList playlistsOfTrack(const QString& trackId) const;
    /// The tracks of the collection whose file is not on the disk: [{ title, artist, path }].
    Q_INVOKABLE QVariantList missingFiles() const;
    /// Lists for the library check: kind "missing" (file not on the disk), "outside" (in rekordbox,
    /// the file is outside the music folders), "own" (in the music folders, not in rekordbox) or
    /// "removed" (taken out of FLXXX3, the file is still on the disk).
    /// [{ title, artist, path }]
    Q_INVOKABLE QVariantList checkList(const QString& kind) const;
    /// Tracks that are there more than once (same file name or same artist and title, in
    /// different files): [{ title, artist, files: [{ path, size, rekordbox }] }].
    Q_INVOKABLE QVariantList duplicates() const;
    /// Shows the file in the file manager (Windows: Explorer with the file marked).
    Q_INVOKABLE void revealFile(const QString& pathOrUrl) const;
    /// Takes a file out of the library of FLXXX3; `fromDisk`: also into the recycle bin.
    /// It stays in rekordbox. Returns an error text ("" when done).
    Q_INVOKABLE QString removeFile(const QString& pathOrUrl, bool fromDisk);
    // Several files at once (the collection is read again once).
    Q_INVOKABLE QString removeFiles(const QStringList& pathsOrUrls, bool fromDisk);
    /// Files taken out of the library come back ("removed" of checkList).
    Q_INVOKABLE void restoreFiles(const QStringList& paths);
    /// Deletes tracks from the rekordbox collection (master.db, with all playlists); written
    /// like the playlist changes (backup first, only while rekordbox is closed).
    Q_INVOKABLE int deleteTracks(const QStringList& trackIds);
    /// Computer (Windows): the folder picker of Windows, several folders at once.
    Q_INVOKABLE QStringList pickFolders() const;
    /// Computer, "Sort into folders": the rules of the user, kept in
    /// <settings>/flxxx3_folder_rules.json: { from, rules: [{ conditions: [{ field, op, value,
    /// value2 }], folder }] }. All conditions of a rule must fit, the first rule that fits counts.
    /// field "rating" (op is / min / max), "bpm" (between), "genre", "comment", "artist",
    /// "title", "album", "key" (contains / not / is / empty). `from`: the folders whose tracks
    /// are looked at, with the folders in them (none: all music folders).
    Q_INVOKABLE QVariantMap folderRules() const;
    Q_INVOKABLE void saveFolderRules(const QVariantMap& setup);
    /// What the rules would do, nothing is changed: { rules: [{ toMove, there, problem,
    /// outside (the folder is in none of the music folders) }],
    /// moves: [{ ids, title, artist, rating, from, to, folder, rule, problem }], unmatched }.
    /// `there`: tracks of the library that fit and are in the folder (or a folder in it) already.
    Q_INVOKABLE QVariantMap folderPlan(const QVariantMap& setup) const;
    /// Moves the files (entries of folderPlan) on the disk and in rekordbox, FLXXX3 and Mixxx:
    /// { moved, errors: [text] }. Only while rekordbox is closed, after a backup of master.db.
    Q_INVOKABLE QVariantMap moveFiles(const QVariantList& moves);
    /// The last run of moveFiles that can be taken back: { count, time } (count 0: none).
    Q_INVOKABLE QVariantMap lastMove() const;
    Q_INVOKABLE QVariantMap undoLastMove();
    /// The folder picker of Windows, one folder, opened in `start`.
    Q_INVOKABLE QString pickFolder(const QString& title, const QString& start) const;
    /// The id in the collection of the file at `url` ("" if it is not in it).
    Q_INVOKABLE QString trackIdForUrl(const QString& url) const;
    /// The id a playlist has now (a new playlist gets its rekordbox id once it is written).
    Q_INVOKABLE QString resolvePlaylistId(const QString& id) const;
    /// Playlist changes. They show at once and go to rekordbox: on the computer when rekordbox
    /// is closed, from the phone when it is connected to the computer.
    Q_INVOKABLE bool addToPlaylist(const QString& playlistId, const QString& trackId);
    Q_INVOKABLE bool removeFromPlaylist(const QString& playlistId, const QString& trackId);
    /// The same for several tracks at once (saved and shown once). Returns how many changed.
    Q_INVOKABLE int addTracksToPlaylist(const QString& playlistId, const QStringList& trackIds);
    Q_INVOKABLE int removeTracksFromPlaylist(
            const QString& playlistId, const QStringList& trackIds);
    /// Order of a playlist: the track to the place before `beforeId` ("": to the end). `nth` /
    /// `beforeNth`: which one, when a track is in the playlist more than once (0: the first).
    Q_INVOKABLE bool moveInPlaylist(const QString& playlistId,
            const QString& trackId,
            int nth,
            const QString& beforeId,
            int beforeNth);
    /// Several of them, one after the other: { track, nth, before, beforeNth }.
    Q_INVOKABLE void moveTracksInPlaylist(const QString& playlistId, const QVariantList& moves);
    /// A normal playlist (not a folder)?
    Q_INVOKABLE bool isPlaylist(const QString& playlistId) const;
    /// A new playlist or folder in `parentId` ("" top level); returns its (temporary) id.
    Q_INVOKABLE QString createPlaylist(
            const QString& parentId, const QString& name, bool folder);
    Q_INVOKABLE bool renamePlaylist(const QString& playlistId, const QString& name);
    // Into the folder `parentId` ("" = top level), before `beforeId` ("" = at the end).
    Q_INVOKABLE bool movePlaylist(
            const QString& playlistId, const QString& parentId, const QString& beforeId);
    Q_INVOKABLE bool deletePlaylist(const QString& playlistId);
    /// Computer: writes the waiting changes now (after an error); phone: sends them.
    Q_INVOKABLE void writeChangesNow();
    /// Computer: the waiting changes in words, one line each.
    Q_INVOKABLE QStringList changeDescriptions() const;
    /// Computer: many changes were looked at and are wanted: write them.
    Q_INVOKABLE void confirmChanges();
    /// Computer: takes over what changed in rekordbox (master.db) into the library of FLXXX3.
    /// Only on request (ADVANCED SETTINGS > LIBRARY), never by itself.
    QString importState() const {
        return m_importState;
    }
    Q_INVOKABLE void importFromRekordbox();

    // ---- EXPORT FOR CDJ (computer, PREPARATION): playlists onto a stick or into a folder ----
    /// The drives to export to: [{root, name, sizeGb, freeGb, kind}] (kind: "empty",
    /// "flxxx3", "rekordbox"; not the system drive).
    Q_INVOKABLE QVariantList exportDrives() const;
    /// "empty", "flxxx3" (FLXXX3 exported there before) or "rekordbox".
    Q_INVOKABLE QString exportTargetKind(const QString& root) const;
    /// The playlists of the library as a tree in order: [{id, name, depth, folder, count}].
    Q_INVOKABLE QVariantList exportPlaylists() const;
    /// Starts the export in the background (a library of rekordbox there is moved aside).
    Q_INVOKABLE void startCdjExport(const QString& root, const QVariantList& playlistIds);
    Q_INVOKABLE void cancelCdjExport();
    QString exportState() const {
        return m_exportState;
    }
    QString exportText() const {
        return m_exportText;
    }
    double exportProgress() const {
        return m_exportProgress;
    }
    /// Computer: the waiting changes are thrown away (master.db stays as it is).
    Q_INVOKABLE void discardChanges();
    int outsideCount() const {
        return m_outside;
    }
    QStringList outsideFolders() const {
        return m_outsideFolders;
    }
    int ownCount() const {
        return m_own;
    }
    int changesWeight() const;

    /// The playlists of the computer as a tree: [{ id, name, path, folder, count, children }].
    Q_INVOKABLE QVariantList playlistTree() const;
    /// The tracks of a playlist (`path` from the tree) or of the whole collection ("").
    /// Each: { id, title, artist, album, genre, duration, rating, comment, key, bpm, year,
    /// added (to the library), created (the file; both "yyyy-MM-dd…"), url
    /// (local file, empty if not found), match ("name", "tags", "ambiguous", "missing") }.
    Q_INVOKABLE QVariantList playlistTracks(const QString& path) const;
    /// DJ mode: shows the tracks of playlistTracks() that are on this device in its library.
    Q_INVOKABLE void showInDjLibrary(const QString& path) const;

    /// Small waveforms in the list of the computer (column "Waveform"): true when the one of
    /// this file is ready (or there is none); otherwise it is read in the background and
    /// listWaveReady() follows.
    Q_INVOKABLE bool prepareListWave(const QString& url, double duration);
    /// The track that holds it, with the hot cues and memory cues as they are now (null: not
    /// analysed). listCuesChanged(): they were changed on a deck or by the phone.
    Q_INVOKABLE mixxx::qml::QmlTrackProxy* listWave(const QString& url);

  signals:
    void listWaveReady(const QString& url);
    void listCuesChanged(const QString& url);
    void serverChanged();
    void clientChanged();
    void onAirChanged();
    void libraryChanged();
    void changesChanged();
    void importStateChanged();
    void exportChanged();
    /// Files were moved by moveFiles: old url -> new url.
    void filesMoved(const QVariantMap& urls);
    /// readTags(): [{ url, title, artist, album, genre, comment, changed }], `failed`: files of
    /// this part that could not be read; `done` of `total` files so far.
    void tagsRead(const QVariantList& tracks, int failed, int done, int total);
    void tagEditsChanged();
    void tagEditFailed(const QString& file, const QString& error);
    /// A text waits for a file that only the preview deck still holds.
    void tagFileInPreview();

  private:
    /// One edit of the tag view on its way into its file.
    struct TagJob {
        QString path;
        QVariantMap fields; // name -> new text (empty: only another name)
        QVariantMap was;    // what FLXXX3 showed before
        QString to;         // the new path
        bool undo = false;
        int tries = 0;
    };
    void loadTagEdits();
    void saveTagEdits();
    void runTagJobs();
    void tagJobDone(const TagJob& job, const QMap<QString, QString>& before);
    void tagJobFailed(TagJob job, const QString& error);
    QString renameNow(const TagJob& job);
    void applyRenames(QJsonObject* pLibrary) const;
    void addOldNames(QJsonObject* pLibrary) const;
    QList<TagJob> m_tagJobs;
    QJsonArray m_tagsDone;   // for undoTagEdit(), the newest last
    QJsonObject m_oldNames;  // file (localKey) -> its earlier names
    bool m_tagWriting = false;
    QTimer* m_pTagTimer = nullptr;
    struct FileMove {
        QStringList ids; // the tracks with this file
        QString title;
        QString from;
        QString to;
    };
    QVariantMap runFileMoves(const QList<FileMove>& moves, bool undo);
    void fileMovesDone(const QList<FileMove>& moves); // everything but rekordbox
    void saveFileMoves(const QList<FileMove>& moves, const QString& state);
    QList<FileMove> loadFileMoves(QString* pState, QString* pTime) const;
    void recoverFileMoves(); // FLXXX3 was ended in the middle of it
    bool m_fileMovesChecked = false;
    void readNextTags();
    QStringList m_tagQueue; // files whose tags are still to be read
    int m_tagsTotal = 0;
    bool m_tagsReading = false;
    // server
    void startServer();
    void stopServer();
    void onNewConnection();
    void onSocketReadyRead(QTcpSocket* pSocket);
    void handleRequest(QTcpSocket* pSocket,
            const QByteArray& method,
            const QByteArray& path,
            const QHash<QByteArray, QByteArray>& headers,
            const QByteArray& body);
    void reply(QTcpSocket* pSocket, int code, const QJsonObject& body);
    void replyBinary(QTcpSocket* pSocket, const QByteArray& body);
    void onDiscoveryDatagram();
    QJsonObject readXml(QString* pError) const;
    void loadDevices();
    void saveDevices();
    QString deviceForToken(const QByteArray& token) const;

    // client
    void loadClient();
    void saveClient();
    void loadLibrary();
    bool saveLibrary();
    void match();
    // Phone: the waveforms of rekordbox from the computer (after the collection).
    void syncWaveforms();
    void fetchWaveforms();
    void installWaveformLookup();
    QString waveformDir() const;
    void loadWaveformStamps();
    void saveWaveformStamps();
    void setStatus(const QString& status, bool busy);
    void onDiscoveryAnswer();
    void ping();
    void tryHost(const QString& host, quint16 port);
    void setConnectState(const QString& state);

    QString settingsFile(const QString& name) const;

    // playlist changes
    void addChange(QJsonObject change);
    void changesAdded(); // after one or several new changes: saved, shown and sent
    // A change since the last changesAdded() that is more than a value of a track.
    bool m_listsChanged = false;
    bool m_collectChanges = false; // several at once: changesAdded() only after the last one
    bool applyToLibrary(const QJsonObject& change);
    // Computer: the marked tracks into the playlists in memory; those rekordbox knows by now
    // come back as playlist changes.
    QList<QJsonObject> resolvePendingTracks();
    // Computer: changes of tracks only FLXXX3 knows ("fx:") moved from m_changes to the marked
    // tracks. True if there were any.
    bool takeOwnTrackChanges();
    // Computer: where the marked tracks are in their playlists (before which track of
    // rekordbox), so that they are there again when the library is read anew.
    void savePendingPlaces();
    // Computer: a track moved before one rekordbox does not know: the place in rekordbox.
    void addRekordboxPlace(QJsonObject* pChange) const;
    void loadChanges();
    void saveChanges();
    void setChangesState(const QString& state);
    void writeChanges();  // computer
    void sendChanges();   // phone
    /// Phone: stars, comments and texts changed here go to the PC (false: nothing to send).
    bool sendNotes();
    /// Phone: notes follow what the PC has now (changes made in rekordbox).
    void takePcValuesIntoNotes();
    /// Computer: the notes of a phone ({ notes: [{ key, modified, id, fields }] }).
    QJsonObject receiveNotes(const QJsonArray& notes);
    /// Computer: beat grids changed on the phone.
    QJsonObject receiveGrids(const QJsonArray& grids);
    /// Phone: a beat grid was changed by hand: kept until the computer has it.
    void gridEdited(const QString& location,
            const QString& version,
            const QByteArray& grid,
            int sampleRate,
            const QString& modified);
    /// Phone: those grids to the computer (false: nothing to send). `thenSync`: sync() after it.
    bool sendGrids(bool thenSync);
    // Computer: cues changed on a deck (rekordbox kinds) and stars / comments given in the
    // player of the computer: into flxxx3.db and onto the change list for rekordbox.
    void deckCuesChanged(const QString& location, const QJsonArray& cues);
    // Computer: the cues of every track, into the library a phone gets.
    void addCuesForPhone(QJsonObject* pLibrary);
    // Computer: new cues of a rekordbox track into flxxx3.db and (waiting) for rekordbox.
    bool keepCues(const QString& id, const QJsonArray& cues, const QString& origin);
    // Computer: cues from a phone. Accepted, "busy" (the track plays), or the cues of the
    // computer in `pConflict` (changed there since).
    enum class CuesResult { Taken, Same, Conflict, Busy, Unknown };
    CuesResult takePhoneCues(
            const QString& id, const QJsonObject& field, QString* pConflict);
    // Phone: the cues of the computer (by file) and what is on the tracks of this phone.
    struct SyncedCues {
        QString id;
        QString text; // RekordboxFeature::cuesToText()
        double leadMs = 0.0;
    };
    void installCueLookup();
    void trackLoadedOnPhone(const TrackPointer& pTrack);
    // DJ mode: BPM, key, stars and texts of the library of the player for its track list.
    void sendFolderTrackInfo();
    QTimer* m_pFolderInfoTimer = nullptr;
    bool m_folderInfoSent = false;
    bool m_folderInfoNotes = false;
    void compareCues(const TrackPointer& pTrack);
    void restoreNotedCues(const TrackPointer& pTrack, const SyncedCues& synced);
    void comparePlayerCues();
    void compareStoredCues();
    void noteCueEdits();
    std::optional<QString> appliedCues(const QString& id) const;
    void setAppliedCues(const QString& id, const QString& text);
    void takePlayerNotes();
    bool m_listCuesWatched = false;
    void watchListCues(const TrackPointer& pTrack);
    // Computer: stars / comment / a text of a track that is not in rekordbox ("fx:12"): onto
    // the track in the library of FLXXX3, and kept for rekordbox in case it gets the track.
    bool setOwnTrackField(const QString& id, const QString& field, const QVariant& value);
    void resolvePendingFields();
    bool m_playerNotesConnected = false;
    bool usesMasterDb() const;
    /// Reads the library (flxxx3.db, synced with master.db) in the background; its end calls
    /// loadLocalCollection() again.
    void startLibraryRead(qint64 stamp, bool import);
    void setImportState(const QString& state);
    void mergeMusicFolders(QJsonObject* pLibrary);
    qint64 musicFoldersStamp() const;
    QString describeChange(const QJsonObject& change) const;

    static inline UserSettingsPointer s_pConfig;

    // server
    bool m_serverEnabled = false;
    QTcpServer* m_pServer = nullptr;
    QUdpSocket* m_pDiscovery = nullptr;
    QHash<QTcpSocket*, QByteArray> m_buffers;
    QString m_serverError;
    QString m_pairingCode;
    QDateTime m_pairingValidUntil;
    int m_wrongCodes = 0;
    QVariantList m_devices; // { id, name, token, paired, lastSeen }
    QHash<QString, QDateTime> m_lastContact; // device id -> last request (not saved)
    QTimer* m_pConnectedTimer = nullptr;
    QStringList m_connected;
    bool m_waiting = false;
    QString m_sessionDevice; // id of the phone of this "Connect phone"
    QString m_lastSessionPhone;
    bool m_sessionSyncRequested = false;
    bool m_sessionSyncing = false;
    QString m_sessionResult;

    // client
    QNetworkAccessManager* m_pNetwork = nullptr;
    bool m_onAir = false;
    void askForComputers();
    QUdpSocket* m_pSearch = nullptr;
    QTimer* m_pSearchTimer = nullptr;
    QString m_host;
    quint16 m_port = kTcpPort;
    QString m_token;
    QString m_pcName;
    QDateTime m_lastSync;
    bool m_busy = false;
    bool m_searching = false;
    QString m_status;
    QVariantList m_found;
    QTimer* m_pPingTimer = nullptr;
    QTimer* m_pConnectTimer = nullptr; // gives up the search
    bool m_pcOnline = false;
    QString m_connectState = QStringLiteral("idle");
    int m_connectAttempt = 0;
    int m_failedPings = 0;
    QDateTime m_localXmlTime; // computer: rekordbox.xml when it was read last
    QString m_localXmlPath;
    QJsonObject m_library;                // what the computer sent
    QHash<QString, QVariantMap> m_matches; // track id -> { url, match }
    // Phone: waveforms of rekordbox taken over (track id -> stamp of the computer), still to
    // fetch, and how many in this sync.
    QHash<QString, QString> m_waveformStamps;
    bool m_waveformStampsLoaded = false;
    QStringList m_waveformsPending;
    int m_waveformsTotal = 0;
    QString m_doneStatus;
    QJsonArray m_phoneOnly;               // phone: files the computer does not know

    // playlist changes
    QJsonArray m_changes;                 // { uid, op, ... } not yet in rekordbox
    // Computer: tracks only FLXXX3 knows, put into rekordbox playlists ({ playlist, path,
    // before, beforeNth }: in the order of the playlist; before "": at its end).
    // Shown in the playlist at once; written into it once rekordbox knows the file.
    QJsonArray m_pendingTracks;
    // Stars and texts of tracks rekordbox does not know yet: {path, field, value}.
    QJsonArray m_pendingFields;
    QHash<QString, QString> m_newIds;     // temporary playlist id -> rekordbox id
    QString m_changesState;
    QTimer* m_pWriteTimer = nullptr;      // computer: writes a little after the last change
    qint64 m_dbStamp = 0;                 // computer: master.db when it was read last
    // Computer: master.db read in the background right at the start (while the window is
    // built); loadLocalCollection takes it when it is done.
    QFuture<QPair<QJsonObject, QString>> m_prefetch;
    // IMPORT FROM REKORDBOX: asked for / running in the background.
    bool m_importRequested = false;
    bool m_prefetchImport = false;
    QString m_importState;
    // EXPORT FOR CDJ
    QString m_exportState;
    QString m_exportText;
    double m_exportProgress = 0.0;
    // The songs of the lists of flxxx3.db as the library shows them (for EXPORT FOR CDJ).
    mixxx::flxxx3db::CdjExport::ListContents cdjListContents(mixxx::flxxx3db::Database* pDb) const;
    std::shared_ptr<std::atomic_bool> m_exportCancel;
    qint64 m_prefetchStamp = 0;
    qint64 m_writtenStamp = 0;            // computer: master.db after our last write
    QDateTime m_lastBackup;               // computer
    bool m_sending = false;               // phone
    bool m_syncAfterSend = false;         // phone: sync() waits for the changes to go out
    bool m_notesSent = false;             // phone: the notes of this sync went out already
    bool m_gridsSent = false;             // phone: the beat grids too
    void takeSyncedKey(const TrackPointer& pTrack);
    QHash<QString, QString> m_keyLookup;           // phone: file key -> musical key
    QHash<QString, SyncedCues> m_cueLookup;        // phone: file key -> cues of the computer
    QHash<QString, QPair<QString, QString>> m_cueEdits; // phone: file -> cues, cues before
    QTimer* m_pCueTimer = nullptr;
    bool m_puttingCues = false;                    // phone: not a change by the user
    bool m_cueNotesSent = false;                   // phone: the stored cues of this sync too
    bool m_gridsSending = false;          // phone
    qint64 m_gridRetryAt = 0;             // phone: the computer could not take one: not at once again
    bool m_syncAfterGrids = false;        // phone: sync() waits for the beat grids to go out
    QTimer* m_pGridTimer = nullptr;       // phone: sends a little after the last change
    QStringList m_seenUids;               // computer: changes already taken (no doubles)
    int m_matched = 0;
    int m_ambiguous = 0;
    int m_missing = 0;
    int m_outside = 0;
    int m_own = 0;
    QStringList m_outsideFolders;
    qint64 m_foldersStamp = 0;             // computer: the music folders when read last
    bool m_changesConfirmed = false;       // computer: many changes, confirmed
};

} // namespace qml
} // namespace mixxx
