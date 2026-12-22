#include "library/rekordbox/rekordboxfeature.h"
#include <QCryptographicHash>
#include <QFile>
#include <QtEndian>
#include <QDataStream>

#include "waveform/rekordbox3band.h"
#include "waveform/rekordbox3bandscale.h"

#include <mp3guessenc.h>
#include <rekordbox_anlz.h>

#include <QTimer>
#include <QRegularExpression>
#include <algorithm>
#include <optional>
#include <limits>
#include <cstdlib>
#include <cmath>
#include <rekordbox_pdb.h>

// Diagnostic lines of the Rekordbox import: logcat on Android, the normal log elsewhere.
#define RB_LOG(tag, ...) mixxx::platform::logDiagnostic(tag, QString::asprintf(__VA_ARGS__))

#include <QDir>
#include <QElapsedTimer>
#include <QMap>
#include <QMessageBox>
#include <QSettings>
#include <QString>
#include <QStorageInfo>
#include <QStringList>
#include <QStringDecoder>
#include <QtDebug>

#include "engine/engine.h"
#include "library/dao/trackschema.h"
#include "library/library.h"
#include "library/queryutil.h"
#include "library/rekordbox/rekordboxconstants.h"
#ifdef FLXXX3
#include "library/flxxx3/flxxx3db.h"
#endif
#include "platform/platformservices.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "library/treeitem.h"
#include "moc_rekordboxfeature.cpp"
#include "track/beats.h"
#include "track/cue.h"
#include "track/trackref.h"
#ifdef __ANDROID__
#include "util/androidtrackcache.h"
#endif
#include <QCoreApplication>
#include <atomic>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QtConcurrent>

#include "track/keyfactory.h"
#include "track/keyutils.h"
#include "library/dao/analysisdao.h"
#include "track/track.h"
#include "util/color/color.h"
#include "util/db/dbconnectionpooled.h"
#include "util/db/dbconnectionpooler.h"
#include "util/sandbox.h"
#include "waveform/waveform.h"
#include "waveform/waveformfactory.h"
#include "widget/wlibrary.h"
#include "widget/wlibrarytextbrowser.h"

#define IS_RECORDBOX_DEVICE "::isRecordboxDevice::"
#define IS_NOT_RECORDBOX_DEVICE "::isNotRecordboxDevice::"

namespace {

const QString kRekordboxLibraryTable = QStringLiteral("rekordbox_library");
const QString kRekordboxPlaylistsTable = QStringLiteral("rekordbox_playlists");
const QString kRekordboxPlaylistTracksTable = QStringLiteral("rekordbox_playlist_tracks");

// depending on the filesystem of the external media, rekordbox seems
// to store its metadata in different paths:
const QStringList kPdbPaths = {
        QStringLiteral("PIONEER/rekordbox/export.pdb"),  // FAT32/exFat
        QStringLiteral(".PIONEER/rekordbox/export.pdb"), // HFS+ media
};
const QString kPLaylistPathDelimiter = QStringLiteral("-->");

QString findRekordboxPdbPath(const QString& devicePath) {
    const QDir deviceDir(devicePath);
    for (const auto& pdbPath : kPdbPaths) {
        const QFileInfo pdbFileInfo(deviceDir.filePath(pdbPath));
        if (pdbFileInfo.exists() && pdbFileInfo.isFile()) {
            return pdbFileInfo.filePath();
        }
    }
    return {};
}

enum class IDForColor : uint8_t {
    Pink = 1,
    Red,
    Orange,
    Yellow,
    Green,
    Aqua,
    Blue,
    Purple
};

constexpr mixxx::RgbColor kColorForIDPink(0xF870F8);
constexpr mixxx::RgbColor kColorForIDRed(0xF870900);
constexpr mixxx::RgbColor kColorForIDOrange(0xF8A030);
constexpr mixxx::RgbColor kColorForIDYellow(0xF8E331);
constexpr mixxx::RgbColor kColorForIDGreen(0x1EE000);
constexpr mixxx::RgbColor kColorForIDAqua(0x16C0F8);
constexpr mixxx::RgbColor kColorForIDBlue(0x0150F8);
constexpr mixxx::RgbColor kColorForIDPurple(0x9808F8);
constexpr mixxx::RgbColor kColorForIDNoColor(0x0);

struct memory_cue_loop_t {
    mixxx::audio::FramePos startPosition;
    mixxx::audio::FramePos endPosition;
    QString comment;
    mixxx::RgbColor::optional_t color;
};

bool createLibraryTable(QSqlDatabase& database, const QString& tableName) {
    qDebug() << "Creating Rekordbox library table: " << tableName;

    QSqlQuery query(database);
    query.prepare(
            "CREATE TABLE IF NOT EXISTS " + tableName +
            " ("
            "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "    rb_id INTEGER,"
            "    artist TEXT,"
            // Not in the Rekordbox data; the search "artist:" looks here too and fails
            // without the column.
            "    album_artist TEXT,"
            "    title TEXT,"
            "    album TEXT,"
            "    year INTEGER,"
            "    genre TEXT,"
            "    tracknumber TEXT,"
            // Not unique: on a stick two entries can share a file or an analysis file, and
            // tracks that were not analysed have none. Those were missing in the playlists.
            "    location TEXT,"
            "    comment TEXT,"
            "    duration INTEGER,"
            "    bitrate TEXT,"
            "    bpm FLOAT,"
            "    key TEXT,"
            "    key_id INTEGER,"
            "    filetype TEXT,"
            "    rating INTEGER,"
            "    analyze_path TEXT,"
            "    device TEXT,"
            "    color INTEGER"
            ");");

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }
    // A track of a stick is there once by its Rekordbox id, a file of a music folder (no
    // analyze_path) once by its location.
    for (const QString& index : {
                 QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS ") + tableName +
                         QStringLiteral("_stick ON ") + tableName +
                         QStringLiteral(" (device, rb_id) WHERE analyze_path IS NOT NULL"),
                 QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS ") + tableName +
                         QStringLiteral("_folder ON ") + tableName +
                         QStringLiteral(" (location) WHERE analyze_path IS NULL")}) {
        if (!query.exec(index)) {
            LOG_FAILED_QUERY(query);
            return false;
        }
    }

    return true;
}

bool createPlaylistsTable(QSqlDatabase& database, const QString& tableName) {
    qDebug() << "Creating Rekordbox playlists table: " << tableName;

    QSqlQuery query(database);
    query.prepare(
            "CREATE TABLE IF NOT EXISTS " + tableName +
            " ("
            "    id INTEGER PRIMARY KEY,"
            "    name TEXT UNIQUE"
            ");");

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    return true;
}

bool createPlaylistTracksTable(QSqlDatabase& database, const QString& tableName) {
    qDebug() << "Creating Rekordbox playlist tracks table: " << tableName;

    QSqlQuery query(database);
    query.prepare(
            "CREATE TABLE IF NOT EXISTS " + tableName +
            " ("
            "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "    playlist_id INTEGER REFERENCES rekordbox_playlists(id),"
            "    track_id INTEGER REFERENCES rekordbox_library(id),"
            "    position INTEGER"
            ");");

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    return true;
}

bool dropTable(QSqlDatabase& database, const QString& tableName) {
    qDebug() << "Dropping Rekordbox table: " << tableName;

    QSqlQuery query(database);
    query.prepare("DROP TABLE IF EXISTS " + tableName);

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
        return false;
    }

    return true;
}

// This function is executed in a separate thread other than the main thread
// The returned list owns the pointers, but we can't use a unique_ptr because
// the result is passed by a const reference inside QFuture and than copied
// to the main thread requiring a copy-able object.
QList<TreeItem*> findRekordboxDevices(const QStringList& libraryFolders) {
    QThread* thisThread = QThread::currentThread();
    thisThread->setPriority(QThread::LowPriority);

    QList<TreeItem*> foundDevices;

#if defined(__WINDOWS__)
    // Repopulate drive list
    QFileInfoList drives = QDir::drives();
    // show drive letters
    foreach (QFileInfo drive, drives) {
        // Using drive.filePath() instead of drive.canonicalPath() as it
        // freezes interface too much if there is a network share mounted
        // (drive letter assigned) but unavailable
        //
        // drive.canonicalPath() make a system call to the underlying filesystem
        // introducing delay if it is unreadable.
        // drive.filePath() doesn't make any access to the filesystem and consequently
        // shorten the delay

        if (!findRekordboxPdbPath(drive.filePath()).isEmpty()) {
            QString displayPath = drive.filePath();
            if (displayPath.endsWith("/")) {
                displayPath.chop(1);
            }
            QList<QString> data;
            data << drive.filePath();
            data << IS_RECORDBOX_DEVICE;
            auto* pFoundDevice = new TreeItem(
                    std::move(displayPath),
                    QVariant(data));
            foundDevices << pFoundDevice;
        }
    }
#elif defined(__LINUX__)
    // To get devices on Linux, we look for directories under /media and
    // /run/media/$USER.
    QFileInfoList devices;

    // Add folders under /media to devices.
    devices += QDir(QStringLiteral("/media")).entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot);

    // Add folders under /media/$USER to devices.
    QDir mediaUserDir(QStringLiteral("/media/") + QString::fromLocal8Bit(qgetenv("USER")));
    devices += mediaUserDir.entryInfoList(
            QDir::AllDirs | QDir::NoDotAndDotDot);

    // Add folders under /run/media/$USER to devices.
    QDir runMediaUserDir(QStringLiteral("/run/media/") + QString::fromLocal8Bit(qgetenv("USER")));
    devices += runMediaUserDir.entryInfoList(
            QDir::AllDirs | QDir::NoDotAndDotDot);

    foreach (QFileInfo device, devices) {
        if (!findRekordboxPdbPath(device.filePath()).isEmpty()) {
            auto* pFoundDevice = new TreeItem(
                    device.fileName(),
                    QVariant(QList<QString>{device.filePath(), IS_RECORDBOX_DEVICE}));
            foundDevices << pFoundDevice;
        }
    }
#elif defined(__ANDROID__)
    // Android: removable volumes (USB sticks, SD cards) are mounted at
    // /storage/<volume-uuid>. /storage itself is not listable for apps
    // (drwx--x--x), so QDir::entryInfoList() returns nothing there. Ask the
    // mount table instead. "emulated" is the internal storage, "self" a helper.
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();

    for (const QStorageInfo& volume : volumes) {
        const QString root = volume.rootPath();
        // Removable volumes show up in the app's mount table as
        // /mnt/media_rw/<uuid>; the app-facing path is /storage/<uuid>.
        QStringList candidates;
        if (root.startsWith(QStringLiteral("/mnt/media_rw/"))) {
            candidates << QStringLiteral("/storage/") + QFileInfo(root).fileName();
            candidates << root;
        } else if (root.startsWith(QStringLiteral("/storage/")) &&
                !root.startsWith(QStringLiteral("/storage/emulated")) &&
                !root.startsWith(QStringLiteral("/storage/self"))) {
            candidates << root;
        }
        if (!volume.isValid() || !volume.isReady() || candidates.isEmpty()) {
            continue;
        }
        for (const QString& candidate : std::as_const(candidates)) {
            const QString pdbPath = findRekordboxPdbPath(candidate);
            if (!pdbPath.isEmpty()) {
                auto* pFoundDevice = new TreeItem(
                        QFileInfo(root).fileName(),
                        QVariant(QList<QString>{candidate, IS_RECORDBOX_DEVICE}));
                foundDevices << pFoundDevice;
                break;
            }
        }
    }
#else // __APPLE__
    QFileInfoList devices = QDir(QStringLiteral("/Volumes")).entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot);

    foreach (QFileInfo device, devices) {
        if (!findRekordboxPdbPath(device.filePath()).isEmpty()) {
            QList<QString> data;
            data << device.filePath();
            data << IS_RECORDBOX_DEVICE;
            auto* pFoundDevice = new TreeItem(
                    device.fileName(),
                    QVariant(data));
            foundDevices << pFoundDevice;
        }
    }
#endif

#ifdef FLXXX3
    // Library folders that hold a Rekordbox export (e.g. a stick copied to the computer) are
    // read like a stick. The folder path is the name of the device: it is unique and the
    // BROWSE screen filters by it.
    // The others are one playlist each (rebuildFolderTracks()).
    for (const QString& folder : libraryFolders) {
        foundDevices << new TreeItem(QString(folder),
                QVariant(QList<QString>{folder,
                        findRekordboxPdbPath(folder).isEmpty() ? IS_NOT_RECORDBOX_DEVICE
                                                               : IS_RECORDBOX_DEVICE}));
    }
#else
    Q_UNUSED(libraryFolders);
#endif

    return foundDevices;
}

template<typename Base, typename T>
inline bool instanceof (const T* ptr) {
    return dynamic_cast<const Base*>(ptr) != nullptr;
}

QString fromUtf16LeString(const std::string& toConvert) {
    // Kaitai uses std::string as single container for all string encodings.
    QStringDecoder decoder(QStringConverter::Utf16LE);
    return decoder(QByteArrayView(toConvert.data(), static_cast<qsizetype>(toConvert.length())));
}

QString fromUtf16BeString(const std::string& toConvert) {
    // Kaitai uses std::string as single container for all string encodings.
    int length = static_cast<int>(toConvert.length()) - 2; // strip off trailing nullbyte
    QStringDecoder decoder(QStringConverter::Utf16BE);
    return decoder(QByteArrayView(toConvert.data(), std::max(length, 0)));
}

// Functions getText and parseDeviceDB are roughly based on the following Java file:
// https://github.com/Deep-Symmetry/crate-digger/commit/f09fa9fc097a2a428c43245ddd542ac1370c1adc
// getText is needed because the strings in the PDB file "have a variety of obscure representations".

QString getText(rekordbox_pdb_t::device_sql_string_t* deviceString) {
    QString text;

    if (instanceof <rekordbox_pdb_t::device_sql_short_ascii_t>(deviceString->body())) {
        rekordbox_pdb_t::device_sql_short_ascii_t* shortAsciiString =
                static_cast<rekordbox_pdb_t::device_sql_short_ascii_t*>(deviceString->body());
        text = QString::fromStdString(shortAsciiString->text());
    } else if (instanceof <rekordbox_pdb_t::device_sql_long_ascii_t>(deviceString->body())) {
        rekordbox_pdb_t::device_sql_long_ascii_t* longAsciiString =
                static_cast<rekordbox_pdb_t::device_sql_long_ascii_t*>(deviceString->body());
        text = QString::fromStdString(longAsciiString->text());
    } else if (instanceof <rekordbox_pdb_t::device_sql_long_utf16le_t>(deviceString->body())) {
        rekordbox_pdb_t::device_sql_long_utf16le_t* longUtf16leString =
                static_cast<rekordbox_pdb_t::device_sql_long_utf16le_t*>(deviceString->body());
        text = fromUtf16LeString(longUtf16leString->text());
    }

    // Some strings read from Rekordbox *.PDB files contain random null characters
    // which if not removed cause Mixxx to crash when attempting to read file paths
    return text.remove(QChar('\x0'));
}

int createDevicePlaylist(QSqlDatabase& database, const QString& devicePath) {
    int playlistID = kInvalidPlaylistId;

    QSqlQuery queryInsertIntoDevicePlaylist(database);
    queryInsertIntoDevicePlaylist.prepare(
            "INSERT INTO " + kRekordboxPlaylistsTable +
            " (name) "
            "VALUES (:name)");

    queryInsertIntoDevicePlaylist.bindValue(":name", devicePath);

    if (!queryInsertIntoDevicePlaylist.exec()) {
        LOG_FAILED_QUERY(queryInsertIntoDevicePlaylist)
                << "devicePath: " << devicePath;
        return playlistID;
    }

    QSqlQuery idQuery(database);
    idQuery.prepare("select id from " + kRekordboxPlaylistsTable + " where name=:path");
    idQuery.bindValue(":path", devicePath);

    if (!idQuery.exec()) {
        LOG_FAILED_QUERY(idQuery)
                << "devicePath: " << devicePath;
        return playlistID;
    }

    while (idQuery.next()) {
        playlistID = idQuery.value(idQuery.record().indexOf("id")).toInt();
    }

    return playlistID;
}

mixxx::RgbColor colorFromID(int colorID) {
    switch (static_cast<IDForColor>(colorID)) {
    case IDForColor::Pink:
        return kColorForIDPink;
    case IDForColor::Red:
        return kColorForIDRed;
    case IDForColor::Orange:
        return kColorForIDOrange;
    case IDForColor::Yellow:
        return kColorForIDYellow;
    case IDForColor::Green:
        return kColorForIDGreen;
    case IDForColor::Aqua:
        return kColorForIDAqua;
    case IDForColor::Blue:
        return kColorForIDBlue;
    case IDForColor::Purple:
        return kColorForIDPurple;
    }
    return kColorForIDNoColor;
}

void insertTrack(
        QSqlDatabase& database,
        rekordbox_pdb_t::track_row_t* track,
        QSqlQuery& query,
        QSqlQuery& queryInsertIntoDevicePlaylistTracks,
        QMap<uint32_t, QString>& artistsMap,
        QMap<uint32_t, QString>& albumsMap,
        QMap<uint32_t, QString>& genresMap,
        QMap<uint32_t, QString>& keysMap,
        const QString& devicePath,
        const QString& device,
        int audioFilesCount) {
    int rbID = static_cast<int>(track->id());
    QString title = getText(track->title());
    QString artist = artistsMap[track->artist_id()];
    QString album = albumsMap[track->album_id()];
    QString year = QString::number(track->year());
    QString genre = genresMap[track->genre_id()];
    QString location = devicePath + getText(track->file_path());
    float bpm = static_cast<float>(track->tempo() / 100.0);
    int bitrate = static_cast<int>(track->bitrate());
    QString key = keysMap[track->key_id()];
    int playtime = static_cast<int>(track->duration());
    int rating = static_cast<int>(track->rating());
    QString comment = getText(track->comment());
    QString tracknumber = QString::number(track->track_number());
    QString anlzPath = devicePath + getText(track->analyze_path());

    query.bindValue(":rb_id", rbID);
    query.bindValue(":artist", artist);
    query.bindValue(":title", title);
    query.bindValue(":album", album);
    query.bindValue(":genre", genre);
    query.bindValue(":year", year);
    query.bindValue(":duration", playtime);
    query.bindValue(":location", location);
    query.bindValue(":rating", rating);
    query.bindValue(":comment", comment);
    query.bindValue(":tracknumber", tracknumber);
    query.bindValue(":key", key);
    query.bindValue(":filetype", QFileInfo(location).suffix().toLower());
    // The key sort of the library (ColumnCache) orders by key_id.
    query.bindValue(":key_id", static_cast<int>(KeyUtils::guessKeyFromText(key)));
    query.bindValue(":bpm", bpm);
    query.bindValue(":bitrate", bitrate);
    query.bindValue(":analyze_path", anlzPath);
    query.bindValue(":device", device);
    query.bindValue(":color",
            mixxx::RgbColor::toQVariant(
                    colorFromID(static_cast<int>(track->color_id()))));

    if (!query.exec()) {
        LOG_FAILED_QUERY(query);
    }

    int trackID = -1;
    QSqlQuery finderQuery(database);
    finderQuery.prepare("select id from " + kRekordboxLibraryTable +
            " where rb_id=:rb_id and device=:device");
    finderQuery.bindValue(":rb_id", rbID);
    finderQuery.bindValue(":device", device);

    if (!finderQuery.exec()) {
        LOG_FAILED_QUERY(finderQuery)
                << "rbID:" << rbID;
    }

    if (finderQuery.next()) {
        trackID = finderQuery.value(finderQuery.record().indexOf("id")).toInt();
    }

    // Insert into device all tracks playlist
    queryInsertIntoDevicePlaylistTracks.bindValue(":track_id", trackID);
    queryInsertIntoDevicePlaylistTracks.bindValue(":position", audioFilesCount);

    if (!queryInsertIntoDevicePlaylistTracks.exec()) {
        LOG_FAILED_QUERY(queryInsertIntoDevicePlaylistTracks)
                << "trackID:" << trackID
                << "position:" << audioFilesCount;
    }
}

void buildPlaylistTree(
        QSqlDatabase& database,
        TreeItem* parent,
        uint32_t parentID,
        QMap<uint32_t, QString>& playlistNameMap,
        QMap<uint32_t, bool>& playlistIsFolderMap,
        QMap<uint32_t, QMap<uint32_t, uint32_t>>& playlistTreeMap,
        QMap<uint32_t, QMap<uint32_t, uint32_t>>& playlistTrackMap,
        const QString& playlistPath,
        const QString& device);

// Runs on a worker thread: gets copies of the device name and path, and builds the playlist
// tree into deviceItem, a detached item that only this thread uses (see m_pParseTree).
QString parseDeviceDB(mixxx::DbConnectionPoolPtr dbConnectionPool,
        QString device,
        QString devicePath,
        TreeItem* deviceItem) {

    qDebug() << "parseDeviceDB device: " << device << " devicePath: " << devicePath;

    const QString dbPath = findRekordboxPdbPath(devicePath);

    if (dbPath.isEmpty()) {
        return devicePath;
    }

    // The pooler limits the lifetime all thread-local connections,
    // that should be closed immediately before exiting this function.
    const mixxx::DbConnectionPooler dbConnectionPooler(dbConnectionPool);
    QSqlDatabase database = mixxx::DbConnectionPooled(dbConnectionPool);

    //Open the database connection in this thread.
    VERIFY_OR_DEBUG_ASSERT(database.isOpen()) {
        qDebug() << "Failed to open database for Rekordbox parser."
                 << database.lastError();
        return QString();
    }

    //Give thread a low priority
    QThread* thisThread = QThread::currentThread();
    thisThread->setPriority(QThread::LowPriority);

    ScopedTransaction transaction(database);

    QSqlQuery query(database);
    query.prepare("INSERT INTO " + kRekordboxLibraryTable +
            " (rb_id, artist, title, album, year,"
            "genre,comment,tracknumber,bpm, bitrate,duration, location,"
            "rating,key,key_id,filetype,analyze_path,device,color) VALUES (:rb_id, :artist, "
            ":title, :album, :year,:genre,"
            ":comment, :tracknumber,:bpm, :bitrate,:duration, :location,"
            ":rating,:key,:key_id,:filetype,:analyze_path,:device,:color)");

    int audioFilesCount = 0;

    // Create a playlist for all the tracks on a device
    int playlistID = createDevicePlaylist(database, devicePath);

    QSqlQuery queryInsertIntoDevicePlaylistTracks(database);
    queryInsertIntoDevicePlaylistTracks.prepare(
            "INSERT INTO " + kRekordboxPlaylistTracksTable +
            " (playlist_id, track_id, position) "
            "VALUES (:playlist_id, :track_id, :position)");

    queryInsertIntoDevicePlaylistTracks.bindValue(":playlist_id", playlistID);

    mixxx::FileInfo fileInfo(dbPath);
    if (!Sandbox::askForAccess(&fileInfo)) {
        return QString();
    }
    std::ifstream ifs(dbPath.toStdString(), std::ifstream::binary);
    kaitai::kstream ks(&ifs);

    rekordbox_pdb_t rekordboxDB = rekordbox_pdb_t(&ks);

    // There are other types of tables (eg. COLOR), these are the only ones we are
    // interested at the moment. Perhaps when/if
    // https://github.com/mixxxdj/mixxx/issues/6852
    // is completed, this can be revisited.
    // Attempt was made to also recover HISTORY
    // playlists (which are found on removable Rekordbox devices), however
    // they didn't appear to contain valid row_ref_t structures.
    constexpr int totalTables = 8;

    rekordbox_pdb_t::page_type_t tableOrder[totalTables] = {
            rekordbox_pdb_t::PAGE_TYPE_KEYS,
            rekordbox_pdb_t::PAGE_TYPE_GENRES,
            rekordbox_pdb_t::PAGE_TYPE_ARTISTS,
            rekordbox_pdb_t::PAGE_TYPE_ALBUMS,
            rekordbox_pdb_t::PAGE_TYPE_PLAYLIST_ENTRIES,
            rekordbox_pdb_t::PAGE_TYPE_TRACKS,
            rekordbox_pdb_t::PAGE_TYPE_PLAYLIST_TREE,
            rekordbox_pdb_t::PAGE_TYPE_HISTORY};

    QMap<uint32_t, QString> keysMap;
    QMap<uint32_t, QString> genresMap;
    QMap<uint32_t, QString> artistsMap;
    QMap<uint32_t, QString> albumsMap;
    QMap<uint32_t, QString> playlistNameMap;
    QMap<uint32_t, bool> playlistIsFolderMap;
    QMap<uint32_t, QMap<uint32_t, uint32_t>> playlistTreeMap;
    QMap<uint32_t, QMap<uint32_t, uint32_t>> playlistTrackMap;

    bool folderOrPlaylistFound = false;

    for (int tableOrderIndex = 0; tableOrderIndex < totalTables; tableOrderIndex++) {
        for (const auto& table : *rekordboxDB.tables()) {
            if (table->type() == tableOrder[tableOrderIndex]) {
                uint16_t lastIndex = table->last_page()->index();
                rekordbox_pdb_t::page_ref_t* currentRef = table->first_page();

                while (true) {
                    rekordbox_pdb_t::page_t* page = currentRef->body();

                    if (page->is_data_page()) {
                        for (const auto& rowgroup : *page->row_groups()) {
                            for (const auto& rowRef : *rowgroup->rows()) {
                                if (rowRef->present()) {
                                    switch (tableOrder[tableOrderIndex]) {
                                    case rekordbox_pdb_t::PAGE_TYPE_KEYS: {
                                        auto* key =
                                                static_cast<rekordbox_pdb_t::key_row_t*>(
                                                        rowRef->body());
                                        keysMap[key->id()] = getText(key->name());
                                    } break;
                                    case rekordbox_pdb_t::PAGE_TYPE_GENRES: {
                                        auto* genre =
                                                static_cast<rekordbox_pdb_t::genre_row_t*>(
                                                        rowRef->body());
                                        genresMap[genre->id()] = getText(genre->name());
                                    } break;
                                    case rekordbox_pdb_t::PAGE_TYPE_ARTISTS: {
                                        auto* artist =
                                                static_cast<rekordbox_pdb_t::artist_row_t*>(
                                                        rowRef->body());
                                        artistsMap[artist->id()] = getText(artist->name());
                                    } break;
                                    case rekordbox_pdb_t::PAGE_TYPE_ALBUMS: {
                                        auto* album =
                                                static_cast<rekordbox_pdb_t::album_row_t*>(
                                                        rowRef->body());
                                        albumsMap[album->id()] = getText(album->name());
                                    } break;
                                    case rekordbox_pdb_t::PAGE_TYPE_PLAYLIST_ENTRIES: {
                                        auto* playlistEntry =
                                                static_cast<rekordbox_pdb_t::playlist_entry_row_t*>(
                                                        rowRef->body());
                                        playlistTrackMap
                                                [playlistEntry->playlist_id()]
                                                [playlistEntry->entry_index()] =
                                                        playlistEntry
                                                                ->track_id();
                                    } break;
                                    case rekordbox_pdb_t::PAGE_TYPE_TRACKS: {
                                        insertTrack(database,
                                                static_cast<rekordbox_pdb_t::track_row_t*>(
                                                        rowRef->body()),
                                                query,
                                                queryInsertIntoDevicePlaylistTracks,
                                                artistsMap,
                                                albumsMap,
                                                genresMap,
                                                keysMap,
                                                devicePath,
                                                device,
                                                audioFilesCount);

                                        audioFilesCount++;
                                    } break;
                                    case rekordbox_pdb_t::PAGE_TYPE_PLAYLIST_TREE: {
                                        auto* playlistTree =
                                                static_cast<rekordbox_pdb_t::playlist_tree_row_t*>(
                                                        rowRef->body());

                                        playlistNameMap[playlistTree->id()] =
                                                getText(playlistTree->name());
                                        playlistIsFolderMap[playlistTree
                                                                    ->id()] =
                                                playlistTree->is_folder();
                                        playlistTreeMap
                                                [playlistTree->parent_id()]
                                                [playlistTree->sort_order()] =
                                                        playlistTree->id();

                                        folderOrPlaylistFound = true;
                                    } break;
                                    default:
                                        // we currently don't handle any other
                                        // data, even though there is more.
                                        break;
                                    }
                                }
                            }
                        }
                    }

                    if (currentRef->index() == lastIndex) {
                        break;
                    } else {
                        currentRef = page->next_page();
                    }
                }
            }
        }
    }

    if (audioFilesCount > 0 || folderOrPlaylistFound) {
        // If we have found anything, recursively build playlist/folder TreeItem children
        // for the original device TreeItem
        buildPlaylistTree(database,
                deviceItem,
                0,
                playlistNameMap,
                playlistIsFolderMap,
                playlistTreeMap,
                playlistTrackMap,
                devicePath,
                device);
    }

    qDebug() << "Found: " << audioFilesCount << " audio files in Rekordbox device " << device;

    transaction.commit();

    return devicePath;
}

void buildPlaylistTree(
        QSqlDatabase& database,
        TreeItem* parent,
        uint32_t parentID,
        QMap<uint32_t, QString>& playlistNameMap,
        QMap<uint32_t, bool>& playlistIsFolderMap,
        QMap<uint32_t, QMap<uint32_t, uint32_t>>& playlistTreeMap,
        QMap<uint32_t, QMap<uint32_t, uint32_t>>& playlistTrackMap,
        const QString& playlistPath,
        const QString& device) {
    for (uint32_t childIndex = 0;
            childIndex < (uint32_t)playlistTreeMap[parentID].size();
            childIndex++) {
        uint32_t childID = playlistTreeMap[parentID][childIndex];
        if (childID == 0) {
            continue;
        }
        QString playlistItemName = playlistNameMap[childID];

        QString currentPath = playlistPath + kPLaylistPathDelimiter + playlistItemName;

        TreeItem* child = parent->appendChild(playlistItemName,
                QVariant(QList<QString>{currentPath, IS_NOT_RECORDBOX_DEVICE}));

        // Create a playlist for this child
        QSqlQuery queryInsertIntoPlaylist(database);
        queryInsertIntoPlaylist.prepare(
                "INSERT INTO " + kRekordboxPlaylistsTable +
                " (name) "
                "VALUES (:name)");

        queryInsertIntoPlaylist.bindValue(":name", currentPath);

        if (!queryInsertIntoPlaylist.exec()) {
            LOG_FAILED_QUERY(queryInsertIntoPlaylist)
                    << "currentPath" << currentPath;
            return;
        }

        QSqlQuery idQuery(database);
        idQuery.prepare("select id from " + kRekordboxPlaylistsTable + " where name=:path");
        idQuery.bindValue(":path", currentPath);

        if (!idQuery.exec()) {
            LOG_FAILED_QUERY(idQuery)
                    << "currentPath" << currentPath;
            return;
        }

        int playlistID = kInvalidPlaylistId;
        while (idQuery.next()) {
            playlistID = idQuery.value(idQuery.record().indexOf("id")).toInt();
        }

        QSqlQuery queryInsertIntoPlaylistTracks(database);
        queryInsertIntoPlaylistTracks.prepare(
                "INSERT INTO " + kRekordboxPlaylistTracksTable +
                " (playlist_id, track_id, position) "
                "VALUES (:playlist_id, :track_id, :position)");

        if (playlistTrackMap.contains(childID)) {
            // Add playlist tracks for children
            for (uint32_t trackIndex = 1; trackIndex <=
                    static_cast<uint32_t>(playlistTrackMap[childID].size());
                    trackIndex++) {
                uint32_t rbTrackID = playlistTrackMap[childID][trackIndex];

                int trackID = -1;
                QSqlQuery finderQuery(database);
                finderQuery.prepare("select id from " + kRekordboxLibraryTable +
                        " where rb_id=:rb_id and device=:device");
                finderQuery.bindValue(":rb_id", rbTrackID);
                finderQuery.bindValue(":device", device);

                if (!finderQuery.exec()) {
                    LOG_FAILED_QUERY(finderQuery)
                            << "rbTrackID:" << rbTrackID
                            << "device:" << device;
                    return;
                }

                if (finderQuery.next()) {
                    trackID = finderQuery.value(finderQuery.record().indexOf("id")).toInt();
                } else {
                    qWarning() << "Rekordbox: entry" << trackIndex << "of the playlist"
                               << currentPath << "is missing, track" << rbTrackID;
                }

                queryInsertIntoPlaylistTracks.bindValue(":playlist_id", playlistID);
                queryInsertIntoPlaylistTracks.bindValue(":track_id", trackID);
                queryInsertIntoPlaylistTracks.bindValue(":position", static_cast<int>(trackIndex));

                if (!queryInsertIntoPlaylistTracks.exec()) {
                    LOG_FAILED_QUERY(queryInsertIntoPlaylistTracks)
                            << "playlistID:" << playlistID
                            << "trackID:" << trackID
                            << "trackIndex:" << trackIndex;

                    return;
                }
            }
        }

        if (playlistIsFolderMap[childID]) {
            // If this child is a folder (playlists are only leaf nodes), build playlist tree for it
            buildPlaylistTree(database,
                    child,
                    childID,
                    playlistNameMap,
                    playlistIsFolderMap,
                    playlistTreeMap,
                    playlistTrackMap,
                    currentPath,
                    device);
        }
    }
}

void clearDeviceTables(QSqlDatabase& database, TreeItem* child) {
    ScopedTransaction transaction(database);

    const QString device = child->getLabel();
    const QString devicePath = child->getData().toList().value(0).toString();
    const QString playlistPrefix = devicePath + kPLaylistPathDelimiter;

    // The playlists of the device by their names, also the empty ones: a playlist that stays
    // behind makes reading the device again fail (the names are unique).
    const QString devicePlaylists = QStringLiteral(
            "(name = :path OR substr(name, 1, length(:prefix)) = :prefix)");
    QSqlQuery playlistTracksQuery(database);
    playlistTracksQuery.prepare("delete from " + kRekordboxPlaylistTracksTable +
            " where playlist_id in (select id from " + kRekordboxPlaylistsTable + " where " +
            devicePlaylists + ") or track_id in (select id from " + kRekordboxLibraryTable +
            " where device = :device)");
    playlistTracksQuery.bindValue(":path", devicePath);
    playlistTracksQuery.bindValue(":prefix", playlistPrefix);
    playlistTracksQuery.bindValue(":device", device);
    if (!playlistTracksQuery.exec()) {
        LOG_FAILED_QUERY(playlistTracksQuery) << "device:" << device;
    }

    QSqlQuery playlistsQuery(database);
    playlistsQuery.prepare("delete from " + kRekordboxPlaylistsTable + " where " + devicePlaylists);
    playlistsQuery.bindValue(":path", devicePath);
    playlistsQuery.bindValue(":prefix", playlistPrefix);
    if (!playlistsQuery.exec()) {
        LOG_FAILED_QUERY(playlistsQuery) << "device:" << device;
    }

    QSqlQuery deleteTracksQuery(database);
    deleteTracksQuery.prepare("delete from " + kRekordboxLibraryTable + " where device=:device");
    deleteTracksQuery.bindValue(":device", device);
    if (!deleteTracksQuery.exec()) {
        LOG_FAILED_QUERY(deleteTracksQuery) << "device:" << device;
    }

    transaction.commit();
}

#ifdef FLXXX3
// FLXXX3: the colours of the hotcues from Rekordbox are the 16 colours of the
// Rekordbox palette (the exported values are only close to them): use the nearest one.
mixxx::RgbColor snapToRekordboxHotcuePalette(int red, int green, int blue) {
    static const unsigned int kPalette[16] = {0xDE44CF, 0xB432FF, 0xAA72FF, 0x6473FF,
            0x305AFF, 0x50B4FF, 0x00E0FF, 0x1FA392, 0x10B176, 0x28E214, 0xA5E116,
            0xB4BE04, 0xC3AF04, 0xE0641B, 0xE62828, 0xFF127B};
    unsigned int best = kPalette[0];
    int bestDistance = std::numeric_limits<int>::max();
    for (const unsigned int color : kPalette) {
        const int dr = red - static_cast<int>((color >> 16) & 0xFF);
        const int dg = green - static_cast<int>((color >> 8) & 0xFF);
        const int db = blue - static_cast<int>(color & 0xFF);
        const int distance = dr * dr + dg * dg + db * db;
        if (distance < bestDistance) {
            bestDistance = distance;
            best = color;
        }
    }
    return mixxx::RgbColor(best);
}

// FLXXX3: the hotcue colour from its Rekordbox colour code. The RGB values of the export
// are the colours of the pad lights of the players (0000FF for blue, 0070FF for light
// blue ...), too coarse to tell the colours apart; the code names the colour of the
// Rekordbox palette. Code 0 (no colour chosen): fall back to the RGB values.
namespace {
const struct {
    int code;
    unsigned int color;
} kHotCueColorCodes[16] = {{0x01, 0x305AFF}, {0x05, 0x50B4FF}, {0x09, 0x00E0FF},
        {0x0E, 0x1FA392}, {0x12, 0x10B176}, {0x16, 0x28E214}, {0x1A, 0xA5E116},
        {0x1E, 0xB4BE04}, {0x20, 0xC3AF04}, {0x26, 0xE0641B}, {0x2A, 0xE62828},
        {0x2D, 0xFF127B}, {0x31, 0xDE44CF}, {0x34, 0xB432FF}, {0x38, 0xAA72FF},
        {0x3C, 0x6473FF}};

// The colour of the nearest code (rekordbox has more codes than colours).
unsigned int colorOfNearestCode(int code) {
    unsigned int best = kHotCueColorCodes[0].color;
    int bestDistance = std::numeric_limits<int>::max();
    for (const auto& entry : kHotCueColorCodes) {
        const int distance = std::abs(entry.code - code);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = entry.color;
        }
    }
    return best;
}
} // namespace

QVariant hotCueColorOfCodeImpl(int code) {
    if (code <= 0 || code > 0x3F) {
        return QVariant();
    }
    return static_cast<int>(colorOfNearestCode(code));
}

int hotCueColorCodeImpl(int rgb) {
    for (const auto& entry : kHotCueColorCodes) {
        if (static_cast<int>(entry.color) == (rgb & 0xFFFFFF)) {
            return entry.code;
        }
    }
    return 0;
}

mixxx::RgbColor rekordboxHotcueColor(int code, int red, int green, int blue) {
    if (code <= 0 || code > 0x3F) {
        return snapToRekordboxHotcuePalette(red, green, blue);
    }
    return mixxx::RgbColor(colorOfNearestCode(code));
}
#endif

void setHotCue(TrackPointer track,
        mixxx::audio::FramePos startPosition,
        mixxx::audio::FramePos endPosition,
        int id,
        const QString& label,
        mixxx::RgbColor::optional_t color) {
    CuePointer pCue;
    const QList<CuePointer> cuePoints = track->getCuePoints();
    for (const CuePointer& trackCue : cuePoints) {
        if (trackCue->getHotCue() == id) {
            pCue = trackCue;
            break;
        }
    }

    mixxx::CueType type = mixxx::CueType::HotCue;
#ifdef FLXXX3
    // A loop without a length (start and end moved to the start of the file) would not
    // survive the database.
    if (endPosition.isValid() && endPosition <= startPosition) {
        endPosition = mixxx::audio::kInvalidFramePos;
    }
#endif
    if (endPosition.isValid()) {
        type = mixxx::CueType::Loop;
    }

    if (pCue) {
        pCue->setStartAndEndPosition(startPosition, endPosition);
    } else {
        pCue = track->createAndAddCue(
                type,
                id,
                startPosition,
                endPosition);
    }
    pCue->setLabel(label);
    if (color) {
        pCue->setColor(*color);
    }
}

// Waveform columns of the Rekordbox ANLZ detail waveform (tags PWV5 colour /
// PWV3 mono). The columns run on a fixed clock of 150 columns per second.
// Band values are scaled to 0..255; "all" is the column height.
struct RekordboxWaveformColumns {
    QVector<quint8> low;
    QVector<quint8> mid;
    QVector<quint8> high;
    QVector<quint8> all;

    int size() const {
        return static_cast<int>(all.size());
    }
};

constexpr double kRekordboxWaveformColumnsPerSecond = 150.0;

// FLXXX3: scaleToByte and the little endian reading of PWV5 below (bit layout, the order of
// the two fine bits, height = coarse * 4 + fine of 127) follow NauticMixxx
// (https://github.com/nauticsoftware/NauticMixxx, patches/0010-rekordbox-usb-only-runtime.patch),
// GNU GPL v3.0. These parts of this file are under GPL-3.0; see NOTICE.md.
quint8 scaleToByte(quint32 value, quint32 maximum) {
    return maximum == 0 ? 0 : static_cast<quint8>(qMin<quint32>(255, (value * 255 + maximum / 2) / maximum));
}

// PWV5: 2 bytes per column, little endian: red bits 0-2, green 3-5, blue 6-8,
// height bits 9-13 (5 bit) plus two fine bits 14-15. Red/green/blue carry the
// low/mid/high frequency share (same convention as Mixxx's RGB waveform).
RekordboxWaveformColumns decodeColorScrollWaveform(const std::string& entries, uint32_t entryBytes) {
    RekordboxWaveformColumns columns;
    if (entryBytes != 2 || entries.size() < 2) {
        return columns;
    }
    const int count = static_cast<int>(entries.size() / 2);

    // Two readings of the 16 bit entries are known: the one used so far
    // (little endian, height in bits 9-13) and the big endian one that the
    // format documentation describes (red 15-13, green 12-10, blue 9-7,
    // height 6-2). The waveform of a track changes smoothly from column to
    // column, a wrong bit position makes the height jump (a loud part wraps
    // around to small values). Take the reading with the smaller jumps.
    const auto heightLittle = [&](int i) {
        const quint16 packed = static_cast<quint16>(static_cast<quint8>(entries[2 * i])) |
                (static_cast<quint16>(static_cast<quint8>(entries[2 * i + 1])) << 8);
        const quint32 coarse = (packed >> 9) & 0x1f;
        const quint32 fineBits = (packed >> 14) & 0x3;
        const quint32 fine = ((fineBits & 1) << 1) | ((fineBits >> 1) & 1);
        return static_cast<int>(coarse * 4 + fine) * 255 / 127;
    };
    const auto bigEndianValue = [&](int i) {
        return static_cast<quint16>((static_cast<quint16>(static_cast<quint8>(entries[2 * i])) << 8) |
                static_cast<quint8>(entries[2 * i + 1]));
    };
    const auto heightBig = [&](int i) {
        return static_cast<int>((bigEndianValue(i) >> 2) & 0x1f) * 255 / 31;
    };
    double jumpsLittle = 0;
    double jumpsBig = 0;
    for (int i = 1; i < count; ++i) {
        jumpsLittle += std::abs(heightLittle(i) - heightLittle(i - 1));
        jumpsBig += std::abs(heightBig(i) - heightBig(i - 1));
    }
    const bool useBig = jumpsBig < jumpsLittle;

    columns.low.reserve(count);
    columns.mid.reserve(count);
    columns.high.reserve(count);
    columns.all.reserve(count);
    for (int i = 0; i < count; ++i) {
        if (useBig) {
            const quint16 value = bigEndianValue(i);
            columns.low.push_back(scaleToByte((value >> 13) & 0x7, 7));
            columns.mid.push_back(scaleToByte((value >> 10) & 0x7, 7));
            columns.high.push_back(scaleToByte((value >> 7) & 0x7, 7));
            columns.all.push_back(scaleToByte((value >> 2) & 0x1f, 31));
        } else {
            const quint16 packed = static_cast<quint16>(static_cast<quint8>(entries[2 * i])) |
                    (static_cast<quint16>(static_cast<quint8>(entries[2 * i + 1])) << 8);
            const quint32 coarse = (packed >> 9) & 0x1f;
            const quint32 fineBits = (packed >> 14) & 0x3;
            const quint32 fine = ((fineBits & 1) << 1) | ((fineBits >> 1) & 1);
            columns.low.push_back(scaleToByte(packed & 0x7, 7));
            columns.mid.push_back(scaleToByte((packed >> 3) & 0x7, 7));
            columns.high.push_back(scaleToByte((packed >> 6) & 0x7, 7));
            columns.all.push_back(scaleToByte(coarse * 4 + fine, 127));
        }
    }
    return columns;
}

// PWV3: 1 byte per column, height in the low 5 bits.
RekordboxWaveformColumns decodeMonoScrollWaveform(const std::string& entries) {
    RekordboxWaveformColumns columns;
    const int count = static_cast<int>(entries.size());
    for (int i = 0; i < count; ++i) {
        const quint8 height = scaleToByte(static_cast<quint8>(entries[i]) & 0x1f, 31);
        columns.low.push_back(height);
        columns.mid.push_back(height);
        columns.high.push_back(height);
        columns.all.push_back(height);
    }
    return columns;
}

#ifdef FLXXX3
// PWV7 (in the .2EX file): 3 bytes per column, the levels (0..255) of the three
// bands in the order low, mid, high.
RekordboxWaveformColumns decodeThreeBandWaveform(const std::string& entries, uint32_t entryBytes) {
    RekordboxWaveformColumns columns;
    if (entryBytes != 3 || entries.size() < 3) {
        return columns;
    }
    const int count = static_cast<int>(entries.size() / 3);
    columns.low.reserve(count);
    columns.mid.reserve(count);
    columns.high.reserve(count);
    columns.all.reserve(count);
    for (int i = 0; i < count; ++i) {
        const auto byteAt = [&](int k) {
            return static_cast<quint8>(entries[3 * i + k]);
        };
        columns.low.push_back(byteAt(0));
        columns.mid.push_back(byteAt(1));
        columns.high.push_back(byteAt(2));
        // "all" is only used for the automatic height (loudest columns of the track).
        columns.all.push_back(qMax(byteAt(0), qMax(byteAt(1), byteAt(2))));
    }
    RB_LOG("mixxx-wf", "3-band waveform: %d columns", count);
    return columns;
}

// Reads only the 3-band detail waveform of an ANLZ file (.2EX).
RekordboxWaveformColumns readThreeBandColumns(const QString& anlzPath2ex) {
    RekordboxWaveformColumns columns;
    if (!QFile(anlzPath2ex).exists()) {
        RB_LOG("mixxx-wf", "no .2EX file: %s", anlzPath2ex.toUtf8().constData());
        return columns;
    }
    std::ifstream ifs(anlzPath2ex.toStdString(), std::ifstream::binary);
    kaitai::kstream ks(&ifs);
    rekordbox_anlz_t anlz = rekordbox_anlz_t(&ks);
    for (const auto& section : *anlz.sections()) {
        if (section->fourcc() == rekordbox_anlz_t::SECTION_TAGS_WAVE_3BAND_SCROLL) {
            auto* tag = static_cast<rekordbox_anlz_t::wave_3band_scroll_tag_t*>(section->body());
            columns = decodeThreeBandWaveform(tag->entries(), tag->len_entry_bytes());
        }
    }
    if (columns.size() == 0) {
        RB_LOG("mixxx-wf", "no PWV7 in %s", anlzPath2ex.toUtf8().constData());
    }
    return columns;
}
#endif

// Builds Mixxx's waveform and overview waveform from the Rekordbox columns and
// puts them on the track. AnalyzerWaveform::shouldAnalyze() then skips the
// (slow, CPU-heavy) audio analysis for this track.
#ifdef FLXXX3
namespace {
// Set by the worker thread that makes the waveform previews of the list rows: only the small
// summary waveform is built then (the full waveform of a track is 1 to 2 MB; 300 preloaded rows
// made the app grow by several hundred MB and the system swapped).
thread_local bool t_summaryOnly = false;
// Set while only the detail waveform of rekordbox is read (track taken over before: its cues
// and beat grid stay as they are in FLXXX3).
thread_local bool t_waveformOnly = false;
} // namespace
#endif

void applyRekordboxWaveform(const TrackPointer& track,
        mixxx::audio::SampleRate sampleRate,
        double timingOffsetMs,
        const RekordboxWaveformColumns& columns,
        const RekordboxWaveformColumns& threeBand) {
    constexpr int kMainVisualSampleRate = 441; // same as AnalyzerWaveform
    constexpr int kSummaryVisualSamples = 2 * 1920;

#ifdef FLXXX3
    if (t_summaryOnly && track->getWaveformSummary()) {
        return;
    }
#endif
    if (track->getWaveform() && track->getWaveformSummary()) {
        // getTrack() is called several times per track (e.g. once per table
        // cell); build the waveform only once.
        return;
    }
    const double durationSeconds = track->getDuration();
    if (columns.size() < 2 || !sampleRate.isValid() || durationSeconds <= 0.0) {
        return;
    }
    const SINT frameLength =
            static_cast<SINT>(std::round(durationSeconds * sampleRate.value()));
    if (frameLength <= 0) {
        return;
    }

    // Mixxx time = ANLZ time - offset (see readAnalyze), so ANLZ time =
    // Mixxx time + offset.
    const double offsetSeconds = timingOffsetMs / 1000.0;
    const int columnCount = columns.size();
#ifdef FLXXX3
    // The Rekordbox columns are coarse (5 bit height, 3 bit per band), which
    // makes the waveform restless. A light [1 2 1] smoothing over neighbouring
    // columns keeps the hits but removes the quantisation noise.
    const auto smoothed = [](const QVector<quint8>& in) {
        QVector<quint8> out(in.size());
        for (int i = 0; i < in.size(); ++i) {
            const int a = in[qMax(0, i - 1)];
            const int b = in[i];
            const int c = in[qMin(in.size() - 1, i + 1)];
            out[i] = static_cast<quint8>((a + 2 * b + c + 2) / 4);
        }
        return out;
    };
    const auto smoothAll = [&smoothed](const RekordboxWaveformColumns& in) {
        RekordboxWaveformColumns out;
        out.low = smoothed(in.low);
        out.mid = smoothed(in.mid);
        out.high = smoothed(in.high);
        out.all = smoothed(in.all);
        return out;
    };
    const RekordboxWaveformColumns summaryColumns = smoothAll(columns);
    const bool useThreeBand = threeBand.size() > 1;
    // The 3-band columns have 8 bit levels: no smoothing, the hits stay sharp.
    const RekordboxWaveformColumns& mainColumns = useThreeBand ? threeBand : summaryColumns;
#else
    const RekordboxWaveformColumns& summaryColumns = columns;
    const RekordboxWaveformColumns& mainColumns = columns;
#endif

    const auto fill = [&](Waveform* pWaveform, const RekordboxWaveformColumns& columnsUsed) {
        WaveformData* pData = pWaveform->data();
        const int dataSize = pWaveform->getDataSize();
        const double visualRate = sampleRate.value() / pWaveform->getAudioVisualRatio();
        for (int visual = 0; visual * 2 + 1 < dataSize; ++visual) {
            const double t0 = visual / visualRate + offsetSeconds;
            const double t1 = (visual + 1) / visualRate + offsetSeconds;
            const int first = qBound(0,
                    static_cast<int>(std::floor(t0 * kRekordboxWaveformColumnsPerSecond)),
                    columnCount - 1);
            const int last = qBound(first,
                    static_cast<int>(std::ceil(t1 * kRekordboxWaveformColumnsPerSecond)) - 1,
                    columnCount - 1);
            quint8 low = 0;
            quint8 mid = 0;
            quint8 high = 0;
            quint8 all = 0;
#ifdef FLXXX3
            if (t1 <= 0.0 || t0 * kRekordboxWaveformColumnsPerSecond >= columnCount) {
                // Before the music starts (encoder silence of an MP3) or after its end: nothing.
                // (The first column was repeated there, a bar in front of the waveform.)
            } else
#endif
                    if (visualRate > kRekordboxWaveformColumnsPerSecond) {
                // The Rekordbox columns are coarser than the Mixxx waveform:
                // interpolate between neighbouring columns instead of
                // repeating each one (smoother, same information).
                const double centre = (t0 + t1) / 2 * kRekordboxWaveformColumnsPerSecond - 0.5;
                const int c0 = qBound(0, static_cast<int>(std::floor(centre)), columnCount - 1);
                const int c1 = qMin(c0 + 1, columnCount - 1);
                const double frac = qBound(0.0, centre - c0, 1.0);
                const auto lerp = [&](const QVector<quint8>& band) {
                    return static_cast<quint8>(std::lround(band[c0] * (1.0 - frac) + band[c1] * frac));
                };
                low = lerp(columnsUsed.low);
                mid = lerp(columnsUsed.mid);
                high = lerp(columnsUsed.high);
                all = lerp(columnsUsed.all);
            } else {
                for (int column = first; column <= last; ++column) {
                    low = qMax(low, columnsUsed.low[column]);
                    mid = qMax(mid, columnsUsed.mid[column]);
                    high = qMax(high, columnsUsed.high[column]);
                    all = qMax(all, columnsUsed.all[column]);
                }
            }
            for (int channel = 0; channel < ChannelCount; ++channel) {
                WaveformData& datum = pData[visual * ChannelCount + channel];
                datum.filtered.low = low;
                datum.filtered.mid = mid;
                datum.filtered.high = high;
                datum.filtered.all = all;
            }
        }
        pWaveform->setCompletion(dataSize);
        pWaveform->setVersion(WaveformFactory::currentWaveformVersion());
        pWaveform->setDescription(WaveformFactory::currentWaveformDescription());
    };

    auto pSummary = WaveformPointer(new Waveform(
            sampleRate, frameLength, kMainVisualSampleRate, kSummaryVisualSamples, 0));
    fill(pSummary.data(), summaryColumns);
#ifdef FLXXX3
    if (t_summaryOnly) {
        track->setWaveformSummary(pSummary);
        return;
    }
#endif
    auto pWaveform = WaveformPointer(new Waveform(
            sampleRate, frameLength, kMainVisualSampleRate, -1, 0));
    fill(pWaveform.data(), mainColumns);
#ifdef FLXXX3
    if (useThreeBand) {
        rekordbox3band::mark(pWaveform.data());
    }
#endif
    track->setWaveform(pWaveform);
    track->setWaveformSummary(pSummary);
}

void readAnalyze(TrackPointer track,
        mixxx::audio::SampleRate sampleRate,
        double timingOffset,
        bool ignoreCues,
        const QString& anlzPath,
        const RekordboxWaveformColumns& threeBand = RekordboxWaveformColumns()) {
    // (A track that was not analysed has only the path of the stick here.)
    if (!QFileInfo(anlzPath).isFile()) {
        return;
    }

    qDebug() << "Rekordbox ANLZ path:" << anlzPath << " for: " << track->getTitle();

    std::ifstream ifs(anlzPath.toStdString(), std::ifstream::binary);
    kaitai::kstream ks(&ifs);

    rekordbox_anlz_t anlz = rekordbox_anlz_t(&ks);

    const double sampleRateKhz = sampleRate / 1000.0;
    const int offsetMs = static_cast<int>(std::lround(timingOffset));
    // FLXXX3: a hot loop of Rekordbox (hot cue with a loop end) becomes a hot cue of
    // type loop, so that its pad starts the loop like on the players; before, the end
    // was dropped and the pad only jumped to the start.
    const auto hotLoopEnd = [&](bool isLoop, uint32_t loopTimeMs) {
        if (!isLoop) {
            return mixxx::audio::kInvalidFramePos;
        }
        int endTime = static_cast<int>(loopTimeMs) - offsetMs;
        if (endTime < 1) {
            endTime = 1;
        }
        return mixxx::audio::FramePos(sampleRateKhz * static_cast<double>(endTime));
    };

    QList<memory_cue_loop_t> memoryCuesAndLoops;
    int lastHotCueIndex = 0;
    RekordboxWaveformColumns colorColumns;
    RekordboxWaveformColumns monoColumns;

    for (const auto& section : *anlz.sections()) {
#ifdef FLXXX3
        if (t_waveformOnly &&
                section->fourcc() != rekordbox_anlz_t::SECTION_TAGS_WAVE_COLOR_SCROLL &&
                section->fourcc() != rekordbox_anlz_t::SECTION_TAGS_WAVE_SCROLL) {
            continue;
        }
#endif
        switch (section->fourcc()) {
        case rekordbox_anlz_t::SECTION_TAGS_WAVE_COLOR_SCROLL: {
            if (ignoreCues || (track->getWaveform() && track->getWaveformSummary())) {
                break; // beat grid call, or the waveform is already there
            }
            auto* tag = static_cast<rekordbox_anlz_t::wave_color_scroll_tag_t*>(section->body());
            colorColumns = decodeColorScrollWaveform(tag->entries(), tag->len_entry_bytes());
        } break;
        case rekordbox_anlz_t::SECTION_TAGS_WAVE_SCROLL: {
            if (ignoreCues || (track->getWaveform() && track->getWaveformSummary())) {
                break;
            }
            auto* tag = static_cast<rekordbox_anlz_t::wave_scroll_tag_t*>(section->body());
            monoColumns = decodeMonoScrollWaveform(tag->entries());
        } break;
        case rekordbox_anlz_t::SECTION_TAGS_BEAT_GRID: {
            if (!ignoreCues) {
                break;
            }

            auto* beatGridTag =
                    static_cast<rekordbox_anlz_t::beat_grid_tag_t*>(
                            section->body());

            QVector<mixxx::audio::FramePos> beats;
            QVector<double> beatTimesMs;
            // The first beat of the grid is not always the first beat of a bar (rekordbox
            // numbers the beats 1-4). The grid starts at the first "1": the bar lines
            // (orange) are drawn from there.
            int firstDownbeat = 0;
            for (const auto& beat : *beatGridTag->beats()) {
                if (beat->beat_number() == 1 || firstDownbeat >= 3) {
                    break;
                }
                ++firstDownbeat;
            }
            if (firstDownbeat >= static_cast<int>(beatGridTag->beats()->size())) {
                firstDownbeat = 0;
            }

            for (const auto& beat : *beatGridTag->beats()) {
                const double time = static_cast<double>(beat->time()) - timingOffset;
                beatTimesMs << time;
                // Ensure no offset times are less than 1
                beats << mixxx::audio::FramePos(sampleRateKhz * std::max(1.0, time));
            }

            // Rekordbox stores the beat times in whole milliseconds and the tempo with two
            // decimals. A grid of the stated tempo drifts away from the beats (159.99 instead
            // of 160: up to 7 ms at the end of a track), so the line through all beat times
            // counts. The stated tempo stays if it fits within the rounding.
            mixxx::BeatsPointer pBeats;
            if (beatTimesMs.size() >= 2) {
                const double statedBpm = beatGridTag->beats()->front()->tempo() / 100.0;
                const int count = static_cast<int>(beatTimesMs.size());
                double startMs = 0.0;
                // Largest distance of a beat from the grid with this beat length (centred).
                const auto deviation = [&](double beatLengthMs) {
                    double minOffset = 1e18;
                    double maxOffset = -1e18;
                    for (int i = 0; i < count; ++i) {
                        const double offset = beatTimesMs.at(i) - i * beatLengthMs;
                        minOffset = std::min(minOffset, offset);
                        maxOffset = std::max(maxOffset, offset);
                    }
                    startMs = (minOffset + maxOffset) / 2.0;
                    return (maxOffset - minOffset) / 2.0;
                };
                constexpr double kRoundingMs = 0.6;
                // Real tempo changes deviate by far more than this.
                constexpr double kMaxFittedDeviationMs = 2.5;
                double bpm = 0.0;
                double deviationMs = 1e18;
                if (statedBpm > 0.0) {
                    deviationMs = deviation(60000.0 / statedBpm);
                    if (deviationMs <= kRoundingMs || count < 16) {
                        bpm = deviationMs <= 10.0 ? statedBpm : 0.0;
                    }
                }
                if (bpm <= 0.0 && count >= 16) {
                    const double meanIndex = (count - 1) / 2.0;
                    double meanTime = 0.0;
                    for (double time : std::as_const(beatTimesMs)) {
                        meanTime += time / count;
                    }
                    double numerator = 0.0;
                    double denominator = 0.0;
                    for (int i = 0; i < count; ++i) {
                        numerator += (i - meanIndex) * (beatTimesMs.at(i) - meanTime);
                        denominator += (i - meanIndex) * (i - meanIndex);
                    }
                    const double beatLengthMs = numerator / denominator;
                    if (beatLengthMs > 0.0) {
                        deviationMs = deviation(beatLengthMs);
                        startMs = meanTime - meanIndex * beatLengthMs;
                        if (deviationMs <= kMaxFittedDeviationMs) {
                            bpm = 60000.0 / beatLengthMs;
                        }
                    }
                }
                RB_LOG("mixxx-rekordbox",
                        "beat grid: %d beats, tempo %.2f, max deviation %.2f ms -> %.4f (0: variable), "
                        "offset %.1f ms",
                        count,
                        statedBpm,
                        deviationMs,
                        bpm,
                        timingOffset);
                if (bpm > 0.0) {
                    pBeats = mixxx::Beats::fromConstTempo(
                            sampleRate,
                            mixxx::audio::FramePos(sampleRateKhz *
                                    (startMs + firstDownbeat * 60000.0 / bpm)),
                            mixxx::Bpm(bpm),
                            mixxx::rekordboxconstants::beatsSubversion);
                }
            }
            if (!pBeats) {
                // The beats before the first "1" come from the tempo of the grid.
                beats.remove(0, std::max(0, std::min(firstDownbeat, static_cast<int>(beats.size()) - 2)));
                pBeats = mixxx::Beats::fromBeatPositions(
                        sampleRate,
                        beats,
                        mixxx::rekordboxconstants::beatsSubversion);
            }
            track->trySetBeats(pBeats);
        } break;
        case rekordbox_anlz_t::SECTION_TAGS_CUES: {
            if (ignoreCues) {
                break;
            }

            auto* cuesTag =
                    static_cast<rekordbox_anlz_t::cue_tag_t*>(
                            section->body());

            for (const auto& cueEntry : *cuesTag->cues()) {
                int time = static_cast<int>(cueEntry->time()) - offsetMs;
                // Ensure no offset times are less than 1
                if (time < 1) {
                    time = 1;
                }
                const auto position = mixxx::audio::FramePos(
                        sampleRateKhz * static_cast<double>(time));

                switch (cuesTag->type()) {
                case rekordbox_anlz_t::CUE_LIST_TYPE_MEMORY_CUES: {
                    switch (cueEntry->type()) {
                    case rekordbox_anlz_t::CUE_ENTRY_TYPE_MEMORY_CUE: {
                        memory_cue_loop_t memoryCue;
                        memoryCue.startPosition = position;
                        memoryCue.endPosition = mixxx::audio::kInvalidFramePos;
                        memoryCue.color = mixxx::RgbColor::nullopt();
                        memoryCuesAndLoops << memoryCue;
                    } break;
                    case rekordbox_anlz_t::CUE_ENTRY_TYPE_LOOP: {
                        int endTime = static_cast<int>(cueEntry->loop_time()) - offsetMs;
                        // Ensure no offset times are less than 1
                        if (endTime < 1) {
                            endTime = 1;
                        }

                        memory_cue_loop_t loop;
                        loop.startPosition = position;
                        loop.endPosition = mixxx::audio::FramePos(
                                sampleRateKhz * static_cast<double>(endTime));
                        loop.color = mixxx::RgbColor::nullopt();
                        memoryCuesAndLoops << loop;
                    } break;
                    }
                } break;
                case rekordbox_anlz_t::CUE_LIST_TYPE_HOT_CUES: {
                    int hotCueIndex = static_cast<int>(cueEntry->hot_cue() - 1);
                    if (hotCueIndex > lastHotCueIndex) {
                        lastHotCueIndex = hotCueIndex;
                    }
                    setHotCue(
                            track,
                            position,
                            hotLoopEnd(cueEntry->type() == rekordbox_anlz_t::CUE_ENTRY_TYPE_LOOP,
                                    cueEntry->loop_time()),
                            hotCueIndex,
                            QString(),
                            mixxx::RgbColor::nullopt());
                } break;
                }
            }
        } break;
        case rekordbox_anlz_t::SECTION_TAGS_CUES_2: {
            if (ignoreCues) {
                break;
            }

            auto* cuesExtendedTag =
                    static_cast<rekordbox_anlz_t::cue_extended_tag_t*>(
                            section->body());

            for (const auto& cueExtendedEntry : *cuesExtendedTag->cues()) {
                int time = static_cast<int>(cueExtendedEntry->time()) - offsetMs;
                // Ensure no offset times are less than 1
                if (time < 1) {
                    time = 1;
                }
                const auto position = mixxx::audio::FramePos(
                        sampleRateKhz * static_cast<double>(time));

                switch (cuesExtendedTag->type()) {
                case rekordbox_anlz_t::CUE_LIST_TYPE_MEMORY_CUES: {
                    switch (cueExtendedEntry->type()) {
                    case rekordbox_anlz_t::CUE_ENTRY_TYPE_MEMORY_CUE: {
                        memory_cue_loop_t memoryCue;
                        memoryCue.startPosition = position;
                        memoryCue.endPosition = mixxx::audio::kInvalidFramePos;
                        memoryCue.comment = fromUtf16BeString(cueExtendedEntry->comment());
                        memoryCue.color = colorFromID(static_cast<int>(
                                cueExtendedEntry->color_id()));
                        memoryCuesAndLoops << memoryCue;
                    } break;
                    case rekordbox_anlz_t::CUE_ENTRY_TYPE_LOOP: {
                        int endTime =
                                static_cast<int>(
                                        cueExtendedEntry->loop_time()) -
                                offsetMs;
                        // Ensure no offset times are less than 1
                        if (endTime < 1) {
                            endTime = 1;
                        }

                        memory_cue_loop_t loop;
                        loop.startPosition = position;
                        loop.endPosition = mixxx::audio::FramePos(
                                sampleRateKhz * static_cast<double>(endTime));
                        loop.comment = fromUtf16BeString(cueExtendedEntry->comment());
                        loop.color = colorFromID(static_cast<int>(cueExtendedEntry->color_id()));
                        memoryCuesAndLoops << loop;
                    } break;
                    }
                } break;
                case rekordbox_anlz_t::CUE_LIST_TYPE_HOT_CUES: {
                    int hotCueIndex = static_cast<int>(cueExtendedEntry->hot_cue() - 1);
                    if (hotCueIndex > lastHotCueIndex) {
                        lastHotCueIndex = hotCueIndex;
                    }
                    setHotCue(track,
                            position,
                            hotLoopEnd(cueExtendedEntry->type() ==
                                            rekordbox_anlz_t::CUE_ENTRY_TYPE_LOOP,
                                    cueExtendedEntry->loop_time()),
                            hotCueIndex,
                            fromUtf16BeString(cueExtendedEntry->comment()),
#ifdef FLXXX3
                            rekordboxHotcueColor(
                                    static_cast<int>(cueExtendedEntry->color_code()),
                                    static_cast<int>(cueExtendedEntry->color_red()),
                                    static_cast<int>(cueExtendedEntry->color_green()),
                                    static_cast<int>(cueExtendedEntry->color_blue())));
#else
                            mixxx::RgbColor(qRgb(
                                    static_cast<int>(
                                            cueExtendedEntry->color_red()),
                                    static_cast<int>(
                                            cueExtendedEntry->color_green()),
                                    static_cast<int>(cueExtendedEntry
                                                    ->color_blue()))));
#endif
                } break;
                }
            }
        } break;
        default:
            break;
        }
    }

    if (!ignoreCues) {
        // Prefer the colour waveform, fall back to the mono one. Without any
        // detail waveform (old exports) Mixxx analyzes the audio as before.
        const RekordboxWaveformColumns& columns =
                colorColumns.size() > 0 ? colorColumns : monoColumns;
        if (columns.size() > 0) {
            applyRekordboxWaveform(track, sampleRate, timingOffset, columns, threeBand);
        }
    }

    if (memoryCuesAndLoops.size() > 0) {
        std::sort(memoryCuesAndLoops.begin(),
                memoryCuesAndLoops.end(),
                [](const memory_cue_loop_t& a, const memory_cue_loop_t& b)
                        -> bool { return a.startPosition < b.startPosition; });

        // FLXXX3: memory cues are not hotcues and not the main cue.
        // The hotcues A..H (index 0..7) stay the ones set in Rekordbox; memory
        // cues and memory loops are stored behind them (index 16 and up, red)
        // so that they never show up on the pads and can be drawn on their own.
        constexpr int kFirstMemoryCueIndex = 16;
        constexpr int kLastMemoryCueIndex = 35;
        int memoryCueIndex = kFirstMemoryCueIndex;
        for (const memory_cue_loop_t& memoryCueOrLoop : std::as_const(memoryCuesAndLoops)) {
            if (memoryCueIndex > kLastMemoryCueIndex) {
                break;
            }
            setHotCue(
                    track,
                    memoryCueOrLoop.startPosition,
                    memoryCueOrLoop.endPosition,
                    memoryCueIndex++,
                    memoryCueOrLoop.comment,
                    mixxx::RgbColor::optional_t(mixxx::RgbColor(0xe03030)));
        }
    }
}

} // anonymous namespace

RekordboxPlaylistModel::RekordboxPlaylistModel(QObject* parent,
        TrackCollectionManager* trackCollectionManager,
        QSharedPointer<BaseTrackCache> trackSource)
        : BaseExternalPlaylistModel(parent,
                  trackCollectionManager,
                  "mixxx.db.model.rekordbox.playlistmodel",
                  kRekordboxPlaylistsTable,
                  kRekordboxPlaylistTracksTable,
                  trackSource) {
}

void RekordboxPlaylistModel::initSortColumnMapping() {
    // Add a bijective mapping between the SortColumnIds and column indices
    for (int i = 0; i < static_cast<int>(TrackModel::SortColumnId::IdMax); ++i) {
        m_columnIndexBySortColumnId[i] = -1;
    }

    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Artist)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ARTIST);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Title)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TITLE);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Album)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ALBUM);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::AlbumArtist)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_ALBUMARTIST);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Year)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_YEAR);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Genre)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_GENRE);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Composer)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COMPOSER);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Grouping)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_GROUPING);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::TrackNumber)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TRACKNUMBER);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::FileType)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_FILETYPE);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::NativeLocation)] =
            fieldIndex(ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Comment)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COMMENT);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Duration)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_DURATION);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::BitRate)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BITRATE);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Bpm)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BPM);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::ReplayGain)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_REPLAYGAIN);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::DateTimeAdded)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_DATETIMEADDED);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::TimesPlayed)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_TIMESPLAYED);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::LastPlayedAt)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_LAST_PLAYED_AT);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Rating)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_RATING);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Key)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_KEY);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Preview)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_PREVIEW);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Color)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COLOR);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::CoverArt)] =
            fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_COVERART);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::Position)] =
            fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    m_columnIndexBySortColumnId[static_cast<int>(
            TrackModel::SortColumnId::PlaylistDateTimeAdded)] =
            fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_DATETIMEADDED);

    m_sortColumnIdByColumnIndex.clear();
    for (int i = static_cast<int>(TrackModel::SortColumnId::IdMin);
            i < static_cast<int>(TrackModel::SortColumnId::IdMax);
            ++i) {
        TrackModel::SortColumnId sortColumn = static_cast<TrackModel::SortColumnId>(i);
        m_sortColumnIdByColumnIndex.insert(
                m_columnIndexBySortColumnId[static_cast<int>(sortColumn)],
                sortColumn);
    }
}

// Reads the analysis files of a track: anlzPath is its .DAT file, the .EXT (cues with
// colors and comments) and .2EX (3-band waveform) files next to it are read when they exist.
static void readAnalyzeFiles(const TrackPointer& track,
        mixxx::audio::SampleRate sampleRate,
        double timingOffset,
        const QString& anlzPath) {
    QString anlzPathExt = anlzPath.left(anlzPath.length() - 3) + "EXT";

    RekordboxWaveformColumns threeBand;
#ifdef FLXXX3
    if (!t_summaryOnly && !(track->getWaveform() && track->getWaveformSummary())) {
        threeBand = readThreeBandColumns(anlzPath.left(anlzPath.length() - 3) + "2EX");
    }
#endif
    if (QFile(anlzPathExt).exists()) {
        // Beatgrids appear to be only correct in legacy ANLZ file
        readAnalyze(track, sampleRate, timingOffset, true, anlzPath);
        readAnalyze(track, sampleRate, timingOffset, false, anlzPathExt, threeBand);
    } else {
        readAnalyze(track, sampleRate, timingOffset, false, anlzPath, threeBand);
    }
}

// Reads the Rekordbox analysis files of a track (waveform, beat grid, cues) and
// puts the data on the track object. The track object is the one that the
// library hands out; location is its file.
#ifdef FLXXX3
namespace {
// What the start of an MP3 file says about its timing.
struct Mp3Start {
    int sampleRate = 0;
    // Info / Xing frame
    bool hasTag = false;
    // written by FFmpeg
    bool lavc = false;
    // encoder delay in samples (0: not known)
    int delay = 0;
};

Mp3Start readMp3Start(const QString& location) {
    Mp3Start result;
    QFile file(location);
    if (!file.open(QIODevice::ReadOnly)) {
        return result;
    }
    qint64 start = 0;
    // ID3v2 tags (with the cover) in front of the audio.
    for (int i = 0; i < 4; ++i) {
        if (!file.seek(start)) {
            return result;
        }
        const QByteArray id3 = file.read(10);
        if (id3.size() < 10 || !id3.startsWith("ID3")) {
            break;
        }
        const auto part = [&id3](int k) { return static_cast<qint64>(id3.at(k) & 0x7f); };
        start += 10 + (part(6) << 21) + (part(7) << 14) + (part(8) << 7) + part(9) +
                ((id3.at(5) & 0x10) ? 10 : 0);
    }
    if (!file.seek(start)) {
        return result;
    }
    const QByteArray data = file.read(64 * 1024);
    const auto at = [&data](qsizetype k) { return static_cast<quint8>(data.at(k)); };
    constexpr int kRates[3] = {44100, 48000, 32000};
    constexpr int kBitrates1[15] = {
            0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    constexpr int kBitrates2[15] = {
            0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    for (qsizetype i = 0; i + 200 < data.size(); ++i) {
        if (at(i) != 0xff || (at(i + 1) & 0xe6) != 0xe2) { // layer III
            continue;
        }
        const int version = (at(i + 1) >> 3) & 3; // 3: MPEG 1, 2: MPEG 2, 0: MPEG 2.5
        const int bitrate = at(i + 2) >> 4;
        const int rate = (at(i + 2) >> 2) & 3;
        if (version == 1 || bitrate == 0 || bitrate == 15 || rate == 3) {
            continue;
        }
        const bool mpeg1 = version == 3;
        const int sampleRate = kRates[rate] / (mpeg1 ? 1 : version == 2 ? 2 : 4);
        const int length = (mpeg1 ? 144 : 72) * 1000 *
                        (mpeg1 ? kBitrates1[bitrate] : kBitrates2[bitrate]) / sampleRate +
                ((at(i + 2) >> 1) & 1);
        // The next frame has to follow.
        const qsizetype next = i + length;
        if (next + 2 < data.size() && (at(next) != 0xff || (at(next + 1) & 0xfe) != (at(i + 1) & 0xfe))) {
            continue;
        }
        result.sampleRate = sampleRate;
        const bool mono = (at(i + 3) >> 6) == 3;
        qsizetype tag = i + 4 + (mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17));
        const QByteArray name = data.mid(tag, 4);
        if (name != "Info" && name != "Xing") {
            return result;
        }
        result.hasTag = true;
        const int flags = at(tag + 7);
        tag += 8 + ((flags & 1) ? 4 : 0) + ((flags & 2) ? 4 : 0) + ((flags & 4) ? 100 : 0) +
                ((flags & 8) ? 4 : 0);
        if (tag + 24 < data.size()) {
            result.lavc = data.mid(tag, 4).toLower() == "lavc" ||
                    data.mid(tag, 4).toLower() == "lavf";
            if (at(tag) != 0) {
                result.delay = (at(tag + 21) << 4) | (at(tag + 22) >> 4);
            }
        }
        return result;
    }
    return result;
}

// Time of a file in FLXXX3 minus the time in the music itself, in ms. MP3: the silence of
// encoder and decoder (MAD plays it), and the first frame that FLXXX3 always skips. Other
// files have none.
double decoderDelayMs(const QString& location) {
    if (!location.endsWith(QLatin1String(".mp3"), Qt::CaseInsensitive)) {
        return 0.0;
    }
    const Mp3Start start = readMp3Start(location);
    if (start.sampleRate <= 0) {
        return 0.0;
    }
    constexpr int kDecoderDelay = 529;
    constexpr int kFrame = 1152;
    const int samples = !start.hasTag ? -kFrame
            : start.delay > 0         ? start.delay + kDecoderDelay
                                      : 0;
    return samples * 1000.0 / start.sampleRate;
}
} // namespace
#endif

static int rekordboxTimingOffset(const QString& location) {
    int timingOffset = 0;

    if (location.endsWith(".mp3", Qt::CaseInsensitive)) {
        int timingShiftCase = mp3guessenc_timing_shift_case(location.toStdString().c_str());

        qDebug() << "Timing shift case:" << timingShiftCase << "for MP3 file:" << location;

        switch (timingShiftCase) {
#ifdef __COREAUDIO__
        case EXIT_CODE_CASE_A:
            timingOffset = 12;
            break;
        case EXIT_CODE_CASE_B:
            timingOffset = 13;
            break;
        case EXIT_CODE_CASE_C:
            timingOffset = 26;
            break;
        case EXIT_CODE_CASE_D:
            timingOffset = 50;
            break;
#elif defined(__MAD__)
        case EXIT_CODE_CASE_A:
        case EXIT_CODE_CASE_D:
#ifdef FLXXX3
        {
            // One MP3 frame: 26 ms with 44.1 kHz, 24 ms with 48 kHz (measured with the
            // waveforms of rekordbox, 2026-12-13). Files of FFmpeg have no offset.
            const Mp3Start start = readMp3Start(location);
            timingOffset = start.lavc ? 0
                    : start.sampleRate > 0
                    ? static_cast<int>(std::lround(1152000.0 / start.sampleRate))
                    : 26;
        } break;
#else
            timingOffset = 26;
            break;
#endif
#elif defined(__FFMPEG__)
        case EXIT_CODE_CASE_D:
            timingOffset = 26;
            break;
#endif
        }
    }

#ifdef __COREAUDIO__
    if (location.toLower().endsWith(".m4a")) {
        timingOffset = 48;
    }
#endif

    return timingOffset;
}

static void applyRekordboxTrackData(const TrackPointer& track,
        const QString& location,
        const QString& anlzPath,
        const QString& keyText,
        const QVariant& colorValue) {
#ifdef __ANDROID__
    mixxx::AndroidTrackCache::instance().noteAccess(location);
#endif
    // The following code accounts for timing offsets required to
    // correctly align timing information (cue points, loops, beatgrids)
    // exported from Rekordbox. This is caused by different MP3
    // decoders treating MP3s encoded in a variety of different cases
    // differently. The mp3guessenc library is used to determine which
    // case the MP3 is classified in. See the following PR for more
    // detailed information:
    // https://github.com/mixxxdj/mixxx/pull/2119

    const int timingOffset = rekordboxTimingOffset(location);

    readAnalyzeFiles(track, track->getSampleRate(), timingOffset, anlzPath);

    // Assume that the key of the file the has been analyzed in Recordbox is correct
    // and prevent the AnalyzerKey from re-analyzing.
    // Form 5.4.3 Key format depends on the preferences option:
    // Classic: Abm,B,Ebm,F#,Bbm,Db,Fm,Ab,…,F#m,A,Dbm,E
    // Alphanumeric (Camelot): 1A,1B,2A,2B,3A,3B,4A,4B,…,11A,11B,12A,12B
    // Not reckognized: 1m, 01A
    // Earlier versions allow any format
    // Decision: We normalize the KeyText here to not write garbage to the
    // file metadata and it is unlikely to loose extra info.
#ifdef FLXXX3
    // FLXXX3: Rekordbox writes some keys with two names ("D#m/Ebm"), which Mixxx
    // does not recognise: the deck had no key (MATCHING KEYS showed nothing for it).
    // The first name counts.
    track->setKeys(KeyFactory::makeBasicKeysNormalized(
            keyText.section(QLatin1Char('/'), 0, 0).trimmed(),
            mixxx::track::io::key::USER));
#else
    track->setKeys(KeyFactory::makeBasicKeysNormalized(
            keyText,
            mixxx::track::io::key::USER));
#endif

    track->setColor(mixxx::RgbColor::fromQVariant(colorValue));
}

#ifdef FLXXX3
namespace {
// FLXXX3: the Rekordbox data of a track (MP3 scan, ANLZ files, waveform) is read
// from the stick only once. The list asks for the track of every visible row again after
// each sort or filter; without this every row would read from the stick again.
QMutex s_trackCacheMutex;
QHash<QString, TrackPointer> s_trackCache;
// One reader at a time: the worker thread of prefetchTrack() and the GUI thread must not
// read the same track twice.
QMutex s_applyMutex;
QSet<QString> s_prefetchRunning;

// The single worker thread of prefetchTrack() (waveform previews of the list rows).
QThreadPool* prefetchPool() {
    static QThreadPool* const pPool = [] {
        auto* pool = new QThreadPool();
        pool->setMaxThreadCount(1);
        // Before the end: what waits is dropped, the running one is waited for and the
        // thread ends. Its connection to flxxx3.db (thread_local below) is then closed while
        // the database driver is still there: closed at the very end, after the driver,
        // FLXXX3 crashed in Qt6Sql.dll when it was closed (Windows, 2026-12-18 and -19).
        if (QCoreApplication::instance()) {
            QObject::connect(QCoreApplication::instance(),
                    &QCoreApplication::aboutToQuit,
                    QCoreApplication::instance(),
                    [pool] {
                        pool->clear();
                        pool->waitForDone();
                    });
        }
        return pool;
    }();
    return pPool;
}

// A track is about to be loaded: the previews that are still waiting (fast scrolling
// queues many) are dropped, so the load only waits for the one that is running.
// The rows ask for their previews again when they are shown.
void dropWaitingPreviews() {
    prefetchPool()->clear();
    QMutexLocker locker(&s_trackCacheMutex);
    s_prefetchRunning.clear();
}

TrackPointer cachedTrack(const QString& location) {
    QMutexLocker locker(&s_trackCacheMutex);
    return s_trackCache.value(location);
}

void rememberTrack(const QString& location, const TrackPointer& track) {
    QMutexLocker locker(&s_trackCacheMutex);
    if (s_trackCache.size() >= 500) {
        s_trackCache.erase(s_trackCache.begin());
    }
    s_trackCache.insert(location, track);
}
} // namespace
#endif

TrackPointer RekordboxPlaylistModel::getTrack(const QModelIndex& index) const {
    qDebug() << "RekordboxTrackModel::getTrack";

    QString location = getFieldVariant(
            index, ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION)
                               .toString();
#ifdef FLXXX3
    if (isFolderTrack(index)) {
        return BaseExternalPlaylistModel::getTrack(index);
    }
    if (const TrackPointer pCached = cachedTrack(location)) {
        return pCached;
    }
#endif
    TrackPointer track = BaseExternalPlaylistModel::getTrack(index);

    if (!QFile(location).exists()) {
        return track;
    }

#ifdef FLXXX3
    dropWaitingPreviews();
    {
        QMutexLocker applyLocker(&s_applyMutex);
        // The worker thread may have finished this track while we waited.
        if (const TrackPointer pCached = cachedTrack(location)) {
            return pCached;
        }
#endif
        applyRekordboxTrackData(track,
                location,
                getFieldVariant(index, ColumnCache::COLUMN_REKORDBOX_ANALYZE_PATH).toString(),
                getFieldVariant(index, ColumnCache::COLUMN_LIBRARYTABLE_KEY).toString(),
                getFieldVariant(index, ColumnCache::COLUMN_LIBRARYTABLE_COLOR));
#ifdef FLXXX3
        if (track) {
            rememberTrack(location, track);
        }
    }
#endif
    return track;
}

#ifdef FLXXX3
namespace {
// The waveform previews of the list rows: temporary tracks, kept for the rows that were shown.
QHash<QString, TrackPointer> s_previewCache;
} // namespace

bool RekordboxPlaylistModel::isFolderTrack(const QModelIndex& index) const {
    return getFieldVariant(index, ColumnCache::COLUMN_REKORDBOX_ANALYZE_PATH).toString().isEmpty();
}

TrackId RekordboxPlaylistModel::folderTrackId(const QModelIndex& index) const {
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("SELECT rb_id FROM ") + kRekordboxLibraryTable +
            QStringLiteral(" WHERE analyze_path IS NULL AND location = :location"));
    query.bindValue(QStringLiteral(":location"), getTrackLocation(index));
    return query.exec() && query.next() ? TrackId(query.value(0)) : TrackId();
}

TrackPointer RekordboxPlaylistModel::previewTrack(const QModelIndex& index) const {
    const QString location = getFieldVariant(
            index, ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION)
                                     .toString();
    QMutexLocker locker(&s_trackCacheMutex);
    return s_previewCache.value(location);
}

bool RekordboxPlaylistModel::hasPreview(const QModelIndex& index) const {
    const QString location = getFieldVariant(
            index, ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION)
                                     .toString();
    QMutexLocker locker(&s_trackCacheMutex);
    return s_previewCache.contains(location);
}

bool RekordboxPlaylistModel::prefetchTrack(const QModelIndex& index) const {
    const QString location = getFieldVariant(
            index, ColumnCache::COLUMN_TRACKLOCATIONSTABLE_LOCATION)
                                     .toString();
    {
        QMutexLocker locker(&s_trackCacheMutex);
        if (s_previewCache.contains(location)) {
            return true;
        }
        if (s_prefetchRunning.contains(location)) {
            return false;
        }
        s_prefetchRunning.insert(location);
    }
    // Everything the worker thread needs is taken from the model here; the worker thread
    // touches neither the model nor the library database (the tags of the file are not read,
    // the duration comes from the Rekordbox export).
    const QString anlzPath = getFieldVariant(index, ColumnCache::COLUMN_REKORDBOX_ANALYZE_PATH).toString();
    const QString keyText = getFieldVariant(index, ColumnCache::COLUMN_LIBRARYTABLE_KEY).toString();
    const QVariant color = getFieldVariant(index, ColumnCache::COLUMN_LIBRARYTABLE_COLOR);
    // The model may deliver the duration as seconds or as text like "3:45" / "1:02:03".
    double durationSeconds = 0.0;
    {
        const QVariant v = getFieldVariant(index, ColumnCache::COLUMN_LIBRARYTABLE_DURATION);
        bool ok = false;
        durationSeconds = v.toDouble(&ok);
        if (!ok) {
            durationSeconds = 0.0;
            const QStringList parts = v.toString().split(QLatin1Char(':'));
            for (const QString& part : parts) {
                durationSeconds = durationSeconds * 60.0 + part.toDouble();
            }
        }
    }

    QThreadPool* const pPool = prefetchPool();
    QPointer<const RekordboxPlaylistModel> pModel(this);
    QtConcurrent::run(pPool, [pModel, location, anlzPath, keyText, color, durationSeconds]() {
        if (QFile(location).exists() && durationSeconds > 0.0) {
            TrackPointer track = Track::newTemporary(location);
            track->setAudioProperties(
                    mixxx::audio::ChannelCount(2),
                    mixxx::audio::SampleRate(44100),
                    mixxx::audio::Bitrate(),
                    mixxx::Duration::fromSeconds(durationSeconds));
            {
                QMutexLocker applyLocker(&s_applyMutex);
                t_summaryOnly = true;
                applyRekordboxTrackData(track, location, anlzPath, keyText, color);
                t_summaryOnly = false;
            }
            // The track lives on the GUI thread from now on (QML uses it there).
            track->moveToThread(QCoreApplication::instance()->thread());
            QMutexLocker locker(&s_trackCacheMutex);
            if (s_previewCache.size() >= 500) {
                s_previewCache.erase(s_previewCache.begin());
            }
            s_previewCache.insert(location, track);
        } else {
            // Nothing to show (file missing, no duration): remember it as done, otherwise the
            // rows ask again after every signal and that never ends.
            QMutexLocker locker(&s_trackCacheMutex);
            s_previewCache.insert(location, TrackPointer());
        }
        {
            QMutexLocker locker(&s_trackCacheMutex);
            s_prefetchRunning.remove(location);
        }
        if (RekordboxPlaylistModel* pM = const_cast<RekordboxPlaylistModel*>(pModel.data())) {
            QMetaObject::invokeMethod(
                    pM,
                    [pM, location]() { emit pM->trackPrefetched(location); },
                    Qt::QueuedConnection);
        }
    });
    return false;
}
#endif

bool RekordboxPlaylistModel::isColumnHiddenByDefault(int column) {
    if (column == fieldIndex(ColumnCache::COLUMN_LIBRARYTABLE_BITRATE)) {
        return true;
    }
    return BaseSqlTableModel::isColumnHiddenByDefault(column);
}

bool RekordboxPlaylistModel::isColumnInternal(int column) {
    return column == fieldIndex(ColumnCache::COLUMN_REKORDBOX_ANALYZE_PATH) ||
            BaseExternalPlaylistModel::isColumnInternal(column);
}

#ifdef FLXXX3
namespace {
TrackCollection* g_pRekordboxCollection = nullptr;
} // namespace

// ---- FLXXX3 on the computer: rekordbox itself (master.db) ----
namespace {
QMutex s_localMutex;
QHash<QString, RekordboxFeature::LocalTrack> s_localTracks;
// Phone: where the waveforms of rekordbox from the computer lie (see setSyncedWaveformLookup).
std::function<QString(const QString&)> s_syncedWaveformLookup;
// Phone: tracks that got the waveform of rekordbox from the computer in this run.
QSet<QString> s_syncedWaveformApplied;

// The sections of an analysis file of rekordbox named in `keep` (with the file header), as an
// analysis file again. Empty: none of them in it.
QByteArray anlzSections(const QString& path, const QList<QByteArray>& keep) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    const QByteArray data = file.readAll();
    auto be32 = [&data](qsizetype at) {
        return qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(data.constData() + at));
    };
    if (data.size() < 12 || !data.startsWith("PMAI")) {
        return QByteArray();
    }
    const qsizetype head = be32(4);
    if (head < 12 || head > data.size()) {
        return QByteArray();
    }
    for (const QByteArray& fourcc : keep) {
        QByteArray out = data.left(head);
        qsizetype at = head;
        while (at + 12 <= data.size()) {
            const qsizetype length = be32(at + 8);
            if (length < 12 || at + length > data.size()) {
                break;
            }
            if (data.mid(at, 4) == fourcc) {
                out += data.mid(at, length);
            }
            at += length;
        }
        if (out.size() > head) {
            qToBigEndian<quint32>(static_cast<quint32>(out.size()),
                    reinterpret_cast<uchar*>(out.data() + 8));
            return out;
        }
    }
    return QByteArray();
}
QString s_localStampFile;
// What was taken over last per track (localKey -> stamp); read once from s_localStampFile.
QHash<QString, QString> s_localStamps;
bool s_localStampsLoaded = false;

void loadLocalStamps() {
    if (s_localStampsLoaded || s_localStampFile.isEmpty()) {
        return;
    }
    s_localStampsLoaded = true;
    QFile file(s_localStampFile);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = object.begin(); it != object.end(); ++it) {
        s_localStamps.insert(it.key(), it.value().toString());
    }
}

void saveLocalStamps() {
    if (s_localStampFile.isEmpty()) {
        return;
    }
    QJsonObject object;
    for (auto it = s_localStamps.cbegin(); it != s_localStamps.cend(); ++it) {
        object.insert(it.key(), it.value());
    }
    QSaveFile file(s_localStampFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

// Tracks analysed again in FLXXX3 (id in rekordbox), under s_localMutex; kept next to the stamps.
QHash<QString, RekordboxFeature::Reanalysed> s_reanalysed;

QString reanalysedFile() {
    return s_localStampFile.isEmpty()
            ? QString()
            : QFileInfo(s_localStampFile).dir().filePath(QStringLiteral("flxxx3_reanalysed.json"));
}

void loadReanalysed() {
    s_reanalysed.clear();
    QFile file(reanalysedFile());
    if (s_localStampFile.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QJsonObject entry = it.value().toObject();
        s_reanalysed.insert(it.key(),
                {entry.value(QStringLiteral("bpm")).toDouble(),
                        entry.value(QStringLiteral("key")).toString()});
    }
}

void saveReanalysed() {
    if (s_localStampFile.isEmpty()) {
        return;
    }
    QJsonObject object;
    for (auto it = s_reanalysed.cbegin(); it != s_reanalysed.cend(); ++it) {
        object.insert(it.key(),
                QJsonObject{{QStringLiteral("bpm"), it->bpm},
                        {QStringLiteral("key"), it->keyText}});
    }
    QSaveFile file(reanalysedFile());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

// Under s_localMutex.
void useStampFile(const QString& stampFile) {
    if (stampFile == s_localStampFile) {
        return;
    }
    s_localStampFile = stampFile;
    s_localStampsLoaded = false;
    s_localStamps.clear();
    loadReanalysed();
}

// Hot cue index of a rekordbox cue kind (1-3 = A-C, 5-11 = D-J; 4 is not used).
int hotCueIndexOfKind(int kind) {
    if (kind >= 1 && kind <= 3) {
        return kind - 1;
    }
    if (kind >= 5 && kind <= 11) {
        return kind - 2;
    }
    return -1;
}

// flxxx3.db (under s_localMutex), and who hears of cues changed on a deck (GUI thread).
QString s_ownDbPath;
std::function<void(const QString&, const QList<RekordboxFeature::LocalCue>&)> s_cuesChanged;
constexpr int kFirstMemoryCueIndex = 16;
constexpr int kLastMemoryCueIndex = 35;

QString ownDbPath() {
    QMutexLocker locker(&s_localMutex);
    return s_ownDbPath;
}

// The id of the track in flxxx3.db (0: none). `db` is opened here.
qint64 ownTrackId(mixxx::flxxx3db::Database* pDb, const QString& contentId) {
    const QString path = ownDbPath();
    if (path.isEmpty() || contentId.isEmpty() || !QFileInfo::exists(path) || !pDb->open(path)) {
        return 0;
    }
    return pDb->trackIdForSource(QStringLiteral("rekordbox"), contentId);
}

// A stored beat grid for a file with another sample rate (computer: AIFF, phone: an MP3 of it;
// the positions are frames). `fromRate` 0: not known, taken as it is. `shiftMs`: the beats are
// this much later in the other file.
mixxx::BeatsPointer gridForRate(const QString& version,
        const QByteArray& data,
        int fromRate,
        mixxx::audio::SampleRate toRate,
        double shiftMs) {
    if (version.isEmpty() || data.isEmpty() || !toRate.isValid()) {
        return nullptr;
    }
    if (fromRate <= 0) {
        fromRate = static_cast<int>(toRate.value());
    }
    if (fromRate == static_cast<int>(toRate.value()) && std::abs(shiftMs) < 0.5) {
        return mixxx::Beats::fromByteArray(toRate, version, QString(), data);
    }
    const mixxx::BeatsPointer pBeats = mixxx::Beats::fromByteArray(
            mixxx::audio::SampleRate(fromRate), version, QString(), data);
    if (!pBeats) {
        return nullptr;
    }
    const double ratio = toRate.toDouble() / fromRate;
    const double shift = shiftMs / 1000.0 * toRate.toDouble();
    const auto scaled = [ratio, shift](mixxx::audio::FramePos position) {
        return mixxx::audio::FramePos(std::round(position.value() * ratio + shift));
    };
    std::vector<mixxx::BeatMarker> markers;
    for (const mixxx::BeatMarker& marker : pBeats->getMarkers()) {
        markers.emplace_back(scaled(marker.position()), marker.beatsTillNextMarker());
    }
    return mixxx::Beats::fromBeatMarkers(toRate,
            markers,
            scaled(pBeats->getLastMarkerPosition()),
            pBeats->getLastMarkerBpm(),
            QString());
}

// A beat grid changed in FLXXX3 (stored in flxxx3.db) is put on the track; one of rekordbox
// comes from its analysis file as before.
bool applyOwnGrid(const TrackPointer& pTrack, const QString& contentId) {
    mixxx::flxxx3db::Database db;
    const qint64 id = ownTrackId(&db, contentId);
    if (id <= 0) {
        return false;
    }
    QString version;
    QString origin;
    const QByteArray data = db.beatgrid(id, &version, &origin);
    if (origin != QLatin1String("flxxx3") || data.isEmpty() || version.isEmpty()) {
        return false;
    }
    const mixxx::BeatsPointer pBeats =
            mixxx::Beats::fromByteArray(pTrack->getSampleRate(), version, QString(), data);
    return pBeats && pTrack->trySetBeats(pBeats);
}

// rekordbox cue kind of a hot cue index of FLXXX3 (memory cues are 16 and up: 0; -1: none).
int kindOfHotCueIndex(int index) {
    if (index >= 0 && index <= 2) {
        return index + 1;
    }
    if (index >= 3 && index <= 9) {
        return index + 2;
    }
    if (index >= kFirstMemoryCueIndex && index <= kLastMemoryCueIndex) {
        return 0;
    }
    return -1;
}

// The cues of the track as rekordbox keeps them (its milliseconds).
QList<RekordboxFeature::LocalCue> localCuesOf(const TrackPointer& pTrack, double timingOffset) {
    QList<RekordboxFeature::LocalCue> cues;
    const double sampleRateKhz = pTrack->getSampleRate().value() / 1000.0;
    if (sampleRateKhz <= 0) {
        return cues;
    }
    for (const CuePointer& pCue : pTrack->getCuePoints()) {
        const mixxx::CueType type = pCue->getType();
        if (type != mixxx::CueType::HotCue && type != mixxx::CueType::Loop) {
            continue;
        }
        const int kind = kindOfHotCueIndex(pCue->getHotCue());
        const mixxx::audio::FramePos start = pCue->getPosition();
        if (kind < 0 || !start.isValid()) {
            continue;
        }
        RekordboxFeature::LocalCue cue;
        cue.kind = kind;
        cue.inMs = static_cast<int>(std::lround(start.value() / sampleRateKhz + timingOffset));
        const mixxx::audio::FramePos end = pCue->getEndPosition();
        if (type == mixxx::CueType::Loop && end.isValid() && end > start) {
            cue.outMs = static_cast<int>(std::lround(end.value() / sampleRateKhz + timingOffset));
        }
        cue.comment = pCue->getLabel();
        if (kind != 0) {
            cue.colorCode = RekordboxFeature::hotCueColorCode(
                    static_cast<int>(static_cast<QRgb>(pCue->getColor())));
        }
        cues.append(cue);
    }
    return cues;
}

// Same cues (a few milliseconds of rounding do not count).
bool sameLocalCues(QList<RekordboxFeature::LocalCue> a, QList<RekordboxFeature::LocalCue> b) {
    if (a.size() != b.size()) {
        return false;
    }
    const auto order = [](const RekordboxFeature::LocalCue& x, const RekordboxFeature::LocalCue& y) {
        return std::tie(x.kind, x.inMs) < std::tie(y.kind, y.inMs);
    };
    std::sort(a.begin(), a.end(), order);
    std::sort(b.begin(), b.end(), order);
    for (int i = 0; i < a.size(); ++i) {
        const auto& x = a.at(i);
        const auto& y = b.at(i);
        const bool loopX = x.isLoop();
        const bool loopY = y.isLoop();
        if (x.kind != y.kind || std::abs(x.inMs - y.inMs) > 2 || loopX != loopY ||
                (loopX && std::abs(x.outMs - y.outMs) > 2) || x.comment != y.comment ||
                (x.kind != 0 && x.colorCode != y.colorCode)) {
            return false;
        }
    }
    return true;
}

// The hot cues and memory cues of the track become `cues`: hot cues A.. on their pads, memory
// cues behind them (index 16 and up, red), like the import from a stick.
bool putLocalCues(const TrackPointer& pTrack,
        const QList<RekordboxFeature::LocalCue>& cues,
        double timingOffset) {
    const double sampleRateKhz = pTrack->getSampleRate().value() / 1000.0;
    if (sampleRateKhz <= 0) {
        return false;
    }
    pTrack->removeCuesOfType(mixxx::CueType::HotCue);
    pTrack->removeCuesOfType(mixxx::CueType::Loop);
    auto positionOf = [&](int ms) {
        return mixxx::audio::FramePos(sampleRateKhz * std::max(1.0, ms - timingOffset));
    };
    QList<RekordboxFeature::LocalCue> memory;
    for (const RekordboxFeature::LocalCue& cue : cues) {
        if (cue.kind == 0) {
            memory.append(cue);
            continue;
        }
        const int index = hotCueIndexOfKind(cue.kind);
        if (index < 0) {
            continue;
        }
        setHotCue(pTrack,
                positionOf(cue.inMs),
                cue.isLoop() ? positionOf(cue.outMs) : mixxx::audio::kInvalidFramePos,
                index,
                cue.comment,
                cue.colorCode > 0 ? mixxx::RgbColor::optional_t(mixxx::RgbColor(
                                            static_cast<mixxx::RgbColor::code_t>(
                                                    RekordboxFeature::hotCueColorOfCode(cue.colorCode).toInt())))
                                  : mixxx::RgbColor::nullopt());
    }
    std::sort(memory.begin(), memory.end(), [](const auto& a, const auto& b) {
        return a.inMs < b.inMs;
    });
    int memoryIndex = kFirstMemoryCueIndex;
    for (const RekordboxFeature::LocalCue& cue : std::as_const(memory)) {
        if (memoryIndex > kLastMemoryCueIndex) {
            break;
        }
        setHotCue(pTrack,
                positionOf(cue.inMs),
                cue.isLoop() ? positionOf(cue.outMs) : mixxx::audio::kInvalidFramePos,
                memoryIndex++,
                cue.comment,
                mixxx::RgbColor::optional_t(mixxx::RgbColor(0xe03030)));
    }
    return true;
}

// GUI thread, a moment after the cues of a deck track changed: what differs from rekordbox
// goes to the handler (flxxx3.db and rekordbox).
void checkLocalCues(const TrackPointer& pTrack) {
    const QString location = pTrack->getLocation();
    const QString key = RekordboxFeature::localKey(location);
    QList<RekordboxFeature::LocalCue> known;
    {
        QMutexLocker locker(&s_localMutex);
        known = s_localTracks.value(key).cues;
    }
    // (With the exact times of the cues that did not move.)
    const QList<RekordboxFeature::LocalCue> cues =
            RekordboxFeature::trackCues(pTrack, std::nullopt, known);
    {
        QMutexLocker locker(&s_localMutex);
        const auto it = s_localTracks.find(key);
        if (it == s_localTracks.end() || sameLocalCues(cues, it->cues)) {
            return;
        }
        it->cues = cues;
    }
    if (s_cuesChanged) {
        s_cuesChanged(location, cues);
    }
}

// GUI thread: a beat grid changed on a deck goes into flxxx3.db.
void storeOwnGrid(const TrackPointer& pTrack, const QString& contentId) {
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    if (!pBeats) {
        return;
    }
    mixxx::flxxx3db::Database db;
    const qint64 id = ownTrackId(&db, contentId);
    if (id <= 0) {
        return;
    }
    const QByteArray data = pBeats->toByteArray();
    QString version;
    if (db.beatgrid(id, &version) == data && version == pBeats->getVersion()) {
        return;
    }
    if (db.setBeatgrid(id, data, pBeats->getVersion(), QStringLiteral("flxxx3"))) {
        qInfo() << "beat grid changed in FLXXX3, kept in flxxx3.db:" << pTrack->getLocation();
    }
}

// From now on, changes of cues and beat grid of this track (on a deck) are kept.
void watchLocalTrack(const TrackPointer& pTrack, const QString& contentId, int timingOffset) {
    Track* p = pTrack.get();
    if (!p || p->property("flxxx3Watched").toBool()) {
        return;
    }
    p->setProperty("flxxx3Watched", true);
    const std::weak_ptr<Track> weak = pTrack;
    // Several signals in a row (dragging a cue, one per hot cue): one look a moment later.
    auto later = [weak](const char* what, std::function<void(const TrackPointer&)> check) {
        const TrackPointer track = weak.lock();
        if (!track) {
            return;
        }
        const QByteArray flag = QByteArray("flxxx3Pending") + what;
        if (track->property(flag.constData()).toBool()) {
            return;
        }
        track->setProperty(flag.constData(), true);
        QTimer::singleShot(1500, QCoreApplication::instance(), [weak, flag, check]() {
            if (const TrackPointer track = weak.lock()) {
                track->setProperty(flag.constData(), false);
                check(track);
            }
        });
    };
    QObject::connect(p, &Track::cuesUpdated, QCoreApplication::instance(), [later, timingOffset]() {
        later("Cues", [timingOffset](const TrackPointer& track) {
            checkLocalCues(track);
        });
    });
    QObject::connect(p, &Track::beatsUpdated, QCoreApplication::instance(), [later, contentId]() {
        later("Grid", [contentId](const TrackPointer& track) {
            storeOwnGrid(track, contentId);
        });
    });
}

// True: the track is one of rekordbox on this computer (then nothing else is looked at).
bool importLocalData(const TrackPointer& pTrack) {
    const QString location = pTrack->getLocation();
    const QString key = RekordboxFeature::localKey(location);
    RekordboxFeature::LocalTrack entry;
    QString stamp;
    bool takenBefore = false;
    {
        QMutexLocker locker(&s_localMutex);
        const auto it = s_localTracks.constFind(key);
        if (it == s_localTracks.cend()) {
            return false;
        }
        entry = it.value();
        loadLocalStamps();
        // "c1": since the hot cues have the colours of rekordbox, "c2": since the beat grid
        // starts at the first beat of a bar (both: taken over once more).
        stamp = entry.stamp + QStringLiteral("|c2");
        if (!entry.anlzPath.isEmpty()) {
            stamp += QLatin1Char('|') +
                    QString::number(QFileInfo(entry.anlzPath).lastModified().toMSecsSinceEpoch());
        }
        takenBefore = s_localStamps.value(key) == stamp;
    }
    const int timingOffset = rekordboxTimingOffset(location);
    // Taken over before and rekordbox did not change it since: what FLXXX3 has stays
    // (also changes made in FLXXX3).
    // More memory cues than FLXXX3 shows: its cues are not written back (would drop the rest).
    const bool watch = !RekordboxFeature::tooManyMemoryCues(entry.cues);
    if (takenBefore && pTrack->getBeats()) {
        // The key is taken again when the track has none: the stamp can be saved while the
        // track itself is not (Android ends the app before), then the deck showed no key for
        // good, the library did (user report 2026-12-19, phone log 2026-12-22).
        if (!entry.keyText.isEmpty() &&
                pTrack->getKeys().getGlobalKey() == mixxx::track::io::key::INVALID) {
            pTrack->setKeys(KeyFactory::makeBasicKeysNormalized(
                    entry.keyText.section(QLatin1Char('/'), 0, 0).trimmed(),
                    mixxx::track::io::key::USER));
            qInfo() << "key of rekordbox taken again:" << location << entry.keyText;
        }
        // A grid of rekordbox that an older FLXXX3 calculated (a little beside the beats):
        // once more, only the grid.
        if (pTrack->getBeats()->getSubVersion() == mixxx::rekordboxconstants::oldBeatsSubversion &&
                !entry.anlzPath.isEmpty() && QFileInfo::exists(entry.anlzPath)) {
            readAnalyze(pTrack, pTrack->getSampleRate(), timingOffset, true, entry.anlzPath);
            applyOwnGrid(pTrack, entry.contentId);
        }
        // The waveform of rekordbox as for every other track (else an old analysis of
        // FLXXX3 itself could show up, which looks different).
        if (!(pTrack->getWaveform() && pTrack->getWaveformSummary()) &&
                !entry.anlzPath.isEmpty() && QFileInfo::exists(entry.anlzPath)) {
            t_waveformOnly = true;
            readAnalyzeFiles(pTrack, pTrack->getSampleRate(), timingOffset, entry.anlzPath);
            t_waveformOnly = false;
        }
        if (watch) {
            watchLocalTrack(pTrack, entry.contentId, timingOffset);
        }
        return true;
    }
    if (!entry.anlzPath.isEmpty() && QFileInfo::exists(entry.anlzPath)) {
        readAnalyzeFiles(pTrack, pTrack->getSampleRate(), timingOffset, entry.anlzPath);
    }
    // A beat grid changed in FLXXX3 stays, also when rekordbox changed the track since.
    if (applyOwnGrid(pTrack, entry.contentId)) {
        qInfo() << "beat grid of FLXXX3 (flxxx3.db):" << location;
        // Analysed again in FLXXX3: its key goes with the grid.
        QMutexLocker locker(&s_localMutex);
        const auto again = s_reanalysed.constFind(entry.contentId);
        if (again != s_reanalysed.constEnd() && !again->keyText.isEmpty()) {
            entry.keyText = again->keyText;
        }
    }
    if (!entry.keyText.isEmpty()) {
        pTrack->setKeys(KeyFactory::makeBasicKeysNormalized(
                entry.keyText.section(QLatin1Char('/'), 0, 0).trimmed(),
                mixxx::track::io::key::USER));
    }
    if (entry.color.isValid()) {
        pTrack->setColor(mixxx::RgbColor::fromQVariant(entry.color));
    }
    putLocalCues(pTrack, entry.cues, timingOffset);
    {
        QMutexLocker locker(&s_localMutex);
        s_localStamps.insert(key, stamp);
        saveLocalStamps();
    }
    qInfo() << "rekordbox data taken over:" << location << entry.cues.size() << "cues";
    if (watch) {
        watchLocalTrack(pTrack, entry.contentId, timingOffset);
    }
    return true;
}
} // namespace

bool RekordboxFeature::tooManyMemoryCues(const QList<LocalCue>& cues) {
    return std::count_if(cues.cbegin(), cues.cend(), [](const LocalCue& cue) {
        return cue.kind == 0;
    }) > kLastMemoryCueIndex - kFirstMemoryCueIndex + 1;
}

QString RekordboxFeature::cuesToText(QList<LocalCue> cues) {
    if (cues.isEmpty()) {
        return QString();
    }
    std::sort(cues.begin(), cues.end(), [](const LocalCue& a, const LocalCue& b) {
        return std::tie(a.kind, a.inMs, a.outMs, a.comment) <
                std::tie(b.kind, b.inMs, b.outMs, b.comment);
    });
    QJsonArray list;
    for (const LocalCue& cue : std::as_const(cues)) {
        list.append(QJsonArray{cue.kind,
                cue.inMs,
                cue.isLoop() ? cue.outMs : -1,
                cue.comment,
                cue.kind == 0 ? 0 : cue.colorCode});
    }
    return QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact));
}

QList<RekordboxFeature::LocalCue> RekordboxFeature::cuesFromText(const QString& text) {
    QList<LocalCue> cues;
    for (const QJsonValue& value : QJsonDocument::fromJson(text.toUtf8()).array()) {
        const QJsonArray cue = value.toArray();
        if (cue.size() < 5) {
            continue;
        }
        cues.append(LocalCue{cue.at(0).toInt(),
                cue.at(1).toInt(),
                cue.at(2).toInt(-1),
                cue.at(3).toString(),
                cue.at(4).toInt()});
    }
    return cues;
}

bool RekordboxFeature::sameCues(const QList<LocalCue>& a, const QList<LocalCue>& b) {
    return sameLocalCues(a, b);
}

std::optional<QList<RekordboxFeature::LocalCue>> RekordboxFeature::localCues(
        const QString& contentId) {
    QMutexLocker locker(&s_localMutex);
    for (auto it = s_localTracks.cbegin(); it != s_localTracks.cend(); ++it) {
        if (it->contentId == contentId) {
            return it->cues;
        }
    }
    return std::nullopt;
}

QHash<QString, RekordboxFeature::LocalTrack> RekordboxFeature::localTracks() {
    QMutexLocker locker(&s_localMutex);
    return s_localTracks;
}

void RekordboxFeature::setLocalCues(const QString& contentId, const QList<LocalCue>& cues) {
    QMutexLocker locker(&s_localMutex);
    for (auto it = s_localTracks.begin(); it != s_localTracks.end(); ++it) {
        if (it->contentId == contentId) {
            it->cues = cues;
            return;
        }
    }
}

QVariant RekordboxFeature::hotCueColorOfCode(int code) {
    return hotCueColorOfCodeImpl(code);
}

int RekordboxFeature::hotCueColorCode(int rgb) {
    return hotCueColorCodeImpl(rgb);
}

void RekordboxFeature::setOwnDatabase(const QString& path) {
    QMutexLocker locker(&s_localMutex);
    s_ownDbPath = path;
}

void RekordboxFeature::setLocalCuesChangedHandler(
        std::function<void(const QString& location, const QList<LocalCue>& cues)> handler) {
    s_cuesChanged = std::move(handler);
}

QString RekordboxFeature::localKey(const QString& location) {
    QString key = QDir::fromNativeSeparators(location);
#ifdef Q_OS_WIN
    key = key.toLower();
#endif
    return key;
}

void RekordboxFeature::moveLocalStamps(const QList<QPair<QString, QString>>& moves) {
    QMutexLocker locker(&s_localMutex);
    loadLocalStamps();
    for (const auto& move : moves) {
        const QString from = localKey(move.first);
        const QString to = localKey(move.second);
        if (s_localStamps.contains(from)) {
            s_localStamps.insert(to, s_localStamps.take(from));
        }
        const auto track = s_localTracks.find(from);
        if (track != s_localTracks.end()) {
            const LocalTrack entry = track.value();
            s_localTracks.erase(track);
            s_localTracks.insert(to, entry);
        }
    }
    saveLocalStamps();
}

void RekordboxFeature::setLocalTracks(QHash<QString, LocalTrack> tracks, const QString& stampFile) {
    QMutexLocker locker(&s_localMutex);
    s_localTracks = std::move(tracks);
    useStampFile(stampFile);
}

QHash<QString, RekordboxFeature::Reanalysed> RekordboxFeature::reanalysedTracks(
        const QString& stampFile, const std::optional<QSet<QString>>& ownGrids) {
    QMutexLocker locker(&s_localMutex);
    useStampFile(stampFile);
    if (ownGrids &&
            s_reanalysed.removeIf([&ownGrids](const auto& it) {
                return !ownGrids->contains(it.key());
            }) > 0) {
        saveReanalysed();
    }
    return s_reanalysed;
}

std::optional<QSet<QString>> RekordboxFeature::tracksWithOwnGrid() {
    const QString path = ownDbPath();
    mixxx::flxxx3db::Database db;
    if (path.isEmpty() || !QFileInfo::exists(path) || !db.open(path)) {
        return std::nullopt;
    }
    QSqlQuery query(db.database());
    if (!query.exec(QStringLiteral(
                "SELECT track_sources.source_id FROM beatgrids JOIN track_sources "
                "ON track_sources.track_id = beatgrids.track_id "
                "WHERE track_sources.source = 'rekordbox' AND beatgrids.origin = 'flxxx3'"))) {
        return std::nullopt;
    }
    QSet<QString> ids;
    while (query.next()) {
        ids.insert(query.value(0).toString());
    }
    return ids;
}

bool RekordboxFeature::hasLocalAnalysis(const QString& location) {
    QMutexLocker locker(&s_localMutex);
    const auto it = s_localTracks.constFind(localKey(location));
    return it != s_localTracks.constEnd() && !it->anlzPath.isEmpty() &&
            QFileInfo::exists(it->anlzPath);
}

void RekordboxFeature::keepReanalysed(const TrackPointer& pTrack) {
    const mixxx::BeatsPointer pBeats = pTrack ? pTrack->getBeats() : mixxx::BeatsPointer();
    // No beats found: the grid of rekordbox is still there.
    if (!pBeats || mixxx::rekordboxconstants::isRekordboxGrid(pBeats->getSubVersion())) {
        return;
    }
    QString contentId;
    {
        QMutexLocker locker(&s_localMutex);
        const auto it = s_localTracks.constFind(localKey(pTrack->getLocation()));
        if (it == s_localTracks.constEnd() || it->contentId.isEmpty()) {
            return;
        }
        contentId = it->contentId;
    }
    mixxx::flxxx3db::Database db;
    const qint64 id = ownTrackId(&db, contentId);
    if (id <= 0 ||
            !db.setBeatgrid(
                    id, pBeats->toByteArray(), pBeats->getVersion(), QStringLiteral("flxxx3"))) {
        return;
    }
    const auto key = pTrack->getKeys().getGlobalKey();
    QMutexLocker locker(&s_localMutex);
    // The key as rekordbox writes it ("8A").
    s_reanalysed.insert(contentId,
            {pTrack->getBpm(),
                    key == mixxx::track::io::key::INVALID
                            ? QString()
                            : KeyUtils::keyToString(key, KeyUtils::KeyNotation::Lancelot)});
    saveReanalysed();
}

bool RekordboxFeature::restoreLocalAnalysis(const TrackPointer& pTrack) {
    if (!pTrack || !hasLocalAnalysis(pTrack->getLocation())) {
        return false;
    }
    const QString key = localKey(pTrack->getLocation());
    QString contentId;
    {
        QMutexLocker locker(&s_localMutex);
        contentId = s_localTracks.value(key).contentId;
    }
    mixxx::flxxx3db::Database db;
    const qint64 id = ownTrackId(&db, contentId);
    if (id > 0) {
        // Empty: applyOwnGrid() leaves it alone.
        db.setBeatgrid(id, QByteArray(""), QString(), QStringLiteral("rekordbox"));
    }
    {
        QMutexLocker locker(&s_localMutex);
        if (s_reanalysed.remove(contentId) > 0) {
            saveReanalysed();
        }
        loadLocalStamps();
        s_localStamps.remove(key);
    }
    if (!importLocalData(pTrack)) {
        return false;
    }
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    if (id > 0 && pBeats) {
        // The same grid as on the track, so that the watched track does not count as changed.
        db.setBeatgrid(
                id, pBeats->toByteArray(), pBeats->getVersion(), QStringLiteral("rekordbox"));
    }
    return pBeats && pBeats->getSubVersion() == mixxx::rekordboxconstants::beatsSubversion;
}

namespace {
// The same for the same data, also after a restart (qHash() is not: it has a random part).
QString contentStamp(const QList<QByteArray>& parts) {
    QCryptographicHash hash(QCryptographicHash::Md5);
    for (const QByteArray& part : parts) {
        hash.addData(QByteArray(QByteArray::number(part.size()) + ':'));
        hash.addData(part);
    }
    return QString::fromLatin1(hash.result().toHex().left(16));
}

// Starts the waveform of a track that FLXXX3 on the computer analysed itself (sent in the
// place of the analysis file of rekordbox).
constexpr char kOwnWaveformMark[] = "FLXXX3-WAVEFORM-1";

// Phone: such a waveform on the track. False: the file is one of rekordbox.
bool applyOwnSyncedWaveform(const TrackPointer& pTrack, const QString& path, double offsetMs) {
    QFile file(path);
    const qint64 markSize = static_cast<qint64>(qstrlen(kOwnWaveformMark));
    if (!file.open(QIODevice::ReadOnly) || file.read(markSize) != kOwnWaveformMark) {
        return false;
    }
    QList<QByteArray> bands;
    QDataStream stream(&file);
    stream >> bands;
    if (stream.status() != QDataStream::Ok || bands.size() != 7) {
        return true;
    }
    const auto values = [&bands](int band) {
        const QByteArray& data = bands.at(band);
        return QVector<quint8>(data.cbegin(), data.cend());
    };
    RekordboxWaveformColumns main;
    main.low = values(0);
    main.mid = values(1);
    main.high = values(2);
    main.all = main.low;
    RekordboxWaveformColumns overview;
    overview.low = values(3);
    overview.mid = values(4);
    overview.high = values(5);
    overview.all = values(6);
    const auto size = main.low.size();
    for (const auto* pBand : {&main.mid, &main.high, &overview.low, &overview.mid, &overview.high,
                 &overview.all}) {
        if (pBand->size() != size) {
            return true;
        }
    }
    for (qsizetype i = 0; i < size; ++i) {
        main.all[i] = std::max({main.low.at(i), main.mid.at(i), main.high.at(i)});
    }
    applyRekordboxWaveform(pTrack, pTrack->getSampleRate(), offsetMs, overview, main);
    return true;
}

// Computer: how much later the times of rekordbox are than the music itself, and than the
// times of FLXXX3 for this file (ms; only MP3 files have such offsets). Read once per file.
std::pair<double, double> rekordboxTimes(const QString& location) {
    if (!location.endsWith(QLatin1String(".mp3"), Qt::CaseInsensitive)) {
        return {0.0, 0.0};
    }
    static QMutex s_mutex;
    static QHash<QString, std::pair<qint64, std::pair<double, double>>> s_known;
    const qint64 modified = QFileInfo(location).lastModified().toMSecsSinceEpoch();
    {
        QMutexLocker locker(&s_mutex);
        const auto it = s_known.constFind(location);
        if (it != s_known.constEnd() && it->first == modified) {
            return it->second;
        }
    }
    const double offset = rekordboxTimingOffset(location);
    // (Rounding of the offset: nothing that is meant.)
    const double lead = std::max(0.0, offset + decoderDelayMs(location));
    const std::pair<double, double> times{lead < 0.5 ? 0.0 : lead, offset};
    QMutexLocker locker(&s_mutex);
    s_known.insert(location, {modified, times});
    return times;
}

// Phone: how much later the times of rekordbox (from the computer, `base`: its files there)
// are than the times of FLXXX3 for this file, in ms.
double syncedOffsetMs(const QString& location, const QString& base) {
    double lead = 0.0;
    QFile file(base + QStringLiteral(".LEAD"));
    if (file.open(QIODevice::ReadOnly)) {
        lead = file.readAll().trimmed().toDouble();
    }
    return lead - decoderDelayMs(location);
}
} // namespace

// FLXXX3: tracks are loaded by file location (FLX4 browse knob), from
// whichever list is shown. Make sure that their Rekordbox data (waveform, beat
// grid, cues) is read in any case.
QByteArray RekordboxFeature::waveformForSync(
        const QString& contentId, const QString& known, QString* pStamp) {
    *pStamp = QStringLiteral("none");
    QString anlzPath;
    QString location;
    {
        QMutexLocker locker(&s_localMutex);
        for (auto it = s_localTracks.cbegin(); it != s_localTracks.cend(); ++it) {
            if (it.value().contentId == contentId) {
                anlzPath = it.value().anlzPath;
                location = it.key();
                break;
            }
        }
    }
    if (anlzPath.isEmpty()) {
        return QByteArray();
    }
    const QString base = anlzPath.left(anlzPath.length() - 3);
    const QFileInfo ext(base + QStringLiteral("EXT"));
    const QFileInfo twoEx(base + QStringLiteral("2EX"));
    if (!ext.exists()) {
        return QByteArray();
    }
    *pStamp = QString::number(ext.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|') +
            QString::number(twoEx.lastModified().toMSecsSinceEpoch());
    // A beat grid moved in FLXXX3 (flxxx3.db) goes along and wins on the phone.
    QString ownVersion;
    QByteArray ownGrid;
    qint32 ownRate = 0;
    {
        mixxx::flxxx3db::Database db;
        const qint64 id = ownTrackId(&db, contentId);
        QString origin;
        if (id > 0) {
            ownGrid = db.beatgrid(id, &ownVersion, &origin);
            if (const auto info = db.track(id)) {
                ownRate = info->sampleRate;
            }
        }
        if (origin != QLatin1String("flxxx3") || ownVersion.isEmpty()) {
            ownGrid.clear();
            ownVersion.clear();
        }
    }
    // Where the times of rekordbox lie against the music, and against FLXXX3 here.
    const auto [leadMs, offsetMs] = rekordboxTimes(location);
    if (leadMs >= 0.5) {
        *pStamp += QStringLiteral("|l") + QString::number(qRound(leadMs));
    }
    if (!ownGrid.isEmpty()) {
        // "h": since the sample rate goes along, "i": since the offsets do, "j": since the
        // stamp stays the same after a restart.
        *pStamp += QStringLiteral("|j") + contentStamp({ownGrid, ownVersion.toUtf8()});
    }
    if (*pStamp == known) {
        return QByteArray();
    }
    // Colour waveform (else the plain one) and the 3-band waveform.
    const QByteArray extData = anlzSections(ext.filePath(), {"PWV5", "PWV3"});
    if (extData.isEmpty()) {
        *pStamp = QStringLiteral("none");
        return QByteArray();
    }
    QByteArray result;
    QDataStream stream(&result, QIODevice::WriteOnly);
    // The beat grid too (the phone would else analyse its own one).
    stream << extData << anlzSections(twoEx.filePath(), {"PWV7"})
           << anlzSections(base + QStringLiteral("DAT"), {"PQTZ"}) << ownVersion << ownGrid << ownRate
           << leadMs << offsetMs;
    return result;
}

QByteArray RekordboxFeature::ownWaveformForSync(const QString& location,
        const QString& known,
        const QSqlDatabase& database,
        const UserSettingsPointer& pConfig,
        QString* pStamp) {
    *pStamp = QStringLiteral("none");
    if (location.isEmpty() || !pConfig) {
        return QByteArray();
    }
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
            "SELECT library.id, library.samplerate, library.beats, library.beats_version, "
            "(SELECT group_concat(id || ':' || data_checksum || ':' || version) "
            "FROM track_analysis WHERE track_id = library.id) "
            "FROM library JOIN track_locations ON library.location = track_locations.id "
            "WHERE track_locations.location = :location COLLATE NOCASE"));
    query.bindValue(QStringLiteral(":location"), location);
    if (!query.exec() || !query.next()) {
        return QByteArray();
    }
    const TrackId trackId(query.value(0));
    const int sampleRate = query.value(1).toInt();
    const QByteArray grid = query.value(2).toByteArray();
    const QString gridVersion = query.value(3).toString();
    const QString analyses = query.value(4).toString();
    if (analyses.isEmpty() || sampleRate <= 0) {
        return QByteArray(); // not analysed yet
    }
    const double delayMs = decoderDelayMs(location);
    const QString stamp = QStringLiteral("own1|") +
            contentStamp({analyses.toUtf8(), grid, gridVersion.toUtf8()}) +
            QStringLiteral("|l") + QString::number(qRound(delayMs));
    if (stamp == known) {
        *pStamp = stamp;
        return QByteArray();
    }
    AnalysisDao analysisDao(pConfig);
    analysisDao.initialize(database);
    std::unique_ptr<Waveform> pMain;
    std::unique_ptr<Waveform> pSummary;
    const QList<AnalysisDao::AnalysisInfo> found = analysisDao.getAnalysesForTrack(trackId);
    for (const AnalysisDao::AnalysisInfo& analysis : found) {
        auto& pTarget = analysis.type == AnalysisDao::TYPE_WAVEFORM ? pMain : pSummary;
        pTarget.reset(WaveformFactory::loadWaveformFromAnalysis(analysis));
    }
    if (!pMain || !pSummary || pMain->getDataSize() < 4 || pSummary->getDataSize() < 4 ||
            pMain->getAudioVisualRatio() <= 0 || pSummary->getAudioVisualRatio() <= 0) {
        return QByteArray();
    }
    // As columns of rekordbox (150 per second), in the time of this file.
    const double mainPerColumn =
            sampleRate / pMain->getAudioVisualRatio() / kRekordboxWaveformColumnsPerSecond;
    const double summaryPerColumn =
            sampleRate / pSummary->getAudioVisualRatio() / kRekordboxWaveformColumnsPerSecond;
    const int mainFrames = pMain->getDataSize() / ChannelCount;
    const int summaryFrames = pSummary->getDataSize() / ChannelCount;
    const int count = static_cast<int>(mainFrames / mainPerColumn);
    // low, mid, high of the main waveform, then low, mid, high, all of the overview
    QList<QByteArray> bands(7, QByteArray(count, 0));
    const bool threeBand = rekordbox3band::isMarked(pMain.get());
    for (int column = 0; column < count; ++column) {
        unsigned char low = 0;
        unsigned char mid = 0;
        unsigned char high = 0;
        if (threeBand) {
            const double centre = (column + 0.5) * mainPerColumn - 0.5;
            const int a = std::clamp(static_cast<int>(std::floor(centre)), 0, mainFrames - 1);
            const int b = std::min(a + 1, mainFrames - 1);
            const double part = std::clamp(centre - a, 0.0, 1.0);
            const auto& one = pMain->get(a * ChannelCount).filtered;
            const auto& two = pMain->get(b * ChannelCount).filtered;
            const auto between = [part](unsigned char x, unsigned char y) {
                return static_cast<unsigned char>(std::lround(x * (1.0 - part) + y * part));
            };
            low = between(one.low, two.low);
            mid = between(one.mid, two.mid);
            high = between(one.high, two.high);
        } else {
            // Analysed by an older FLXXX3: its peaks on the scale of rekordbox.
            const int first = static_cast<int>(column * mainPerColumn) * ChannelCount;
            const int last = std::min(pMain->getDataSize(),
                    static_cast<int>((column + 1) * mainPerColumn + 1) * ChannelCount);
            for (int i = first; i < last; ++i) {
                low = std::max(low, pMain->getLow(i));
                mid = std::max(mid, pMain->getMid(i));
                high = std::max(high, pMain->getHigh(i));
            }
            rekordbox3band::ownToRekordbox(&low, &mid, &high);
        }
        bands[0][column] = static_cast<char>(low);
        bands[1][column] = static_cast<char>(mid);
        bands[2][column] = static_cast<char>(high);
        const int s = std::clamp(static_cast<int>((column + 0.5) * summaryPerColumn),
                              0,
                              summaryFrames - 1) *
                ChannelCount;
        // (left and right are drawn as one)
        const auto mean = [](unsigned char x, unsigned char y) {
            return static_cast<char>((x + y + 1) / 2);
        };
        bands[3][column] = mean(pSummary->getLow(s), pSummary->getLow(s + 1));
        bands[4][column] = mean(pSummary->getMid(s), pSummary->getMid(s + 1));
        bands[5][column] = mean(pSummary->getHigh(s), pSummary->getHigh(s + 1));
        bands[6][column] = mean(pSummary->getAll(s), pSummary->getAll(s + 1));
    }
    QByteArray waveform(kOwnWaveformMark);
    {
        QDataStream stream(&waveform, QIODevice::Append);
        stream << bands;
    }
    *pStamp = stamp;
    QByteArray result;
    QDataStream stream(&result, QIODevice::WriteOnly);
    // The fields of waveformForSync(). The times are those of FLXXX3 here (offset 0).
    stream << waveform << QByteArray() << QByteArray() << (grid.isEmpty() ? QString() : gridVersion)
           << grid << static_cast<qint32>(sampleRate) << delayMs << 0.0;
    return result;
}

void RekordboxFeature::setSyncedWaveformLookup(std::function<QString(const QString&)> lookup) {
    QMutexLocker locker(&s_localMutex);
    s_syncedWaveformLookup = std::move(lookup);
    s_syncedWaveformApplied.clear();
}

QString RekordboxFeature::takePhoneGrid(const QString& contentId,
        const QString& phoneVersion,
        const QByteArray& phoneGrid,
        int sampleRate,
        std::optional<double> offsetMs,
        const QDateTime& modified,
        const TrackPointer& pTrack) {
    if (sampleRate <= 0) {
        return QStringLiteral("format");
    }
    mixxx::flxxx3db::Database db;
    const qint64 id = ownTrackId(&db, contentId);
    if (id <= 0) {
        return QStringLiteral("unknown");
    }
    // The file here may have another sample rate (AIFF) than the one on the phone (MP3).
    mixxx::audio::SampleRate rateHere;
    if (pTrack) {
        rateHere = pTrack->getSampleRate();
    }
    if (!rateHere.isValid()) {
        const auto info = db.track(id);
        rateHere = mixxx::audio::SampleRate(
                info && info->sampleRate > 0 ? info->sampleRate : sampleRate);
    }
    // The music may start later in one of the two files (MP3).
    double shiftMs = 0.0;
    if (offsetMs) {
        QString location;
        {
            QMutexLocker locker(&s_localMutex);
            for (auto it = s_localTracks.cbegin(); it != s_localTracks.cend(); ++it) {
                if (it.value().contentId == contentId) {
                    location = it.key();
                    break;
                }
            }
        }
        shiftMs = *offsetMs - rekordboxTimes(location).second;
    }
    const mixxx::BeatsPointer pBeats =
            gridForRate(phoneVersion, phoneGrid, sampleRate, rateHere, shiftMs);
    if (!pBeats) {
        return QStringLiteral("format");
    }
    const QString version = pBeats->getVersion();
    const QByteArray grid = pBeats->toByteArray();
    QString nowVersion;
    QString origin;
    const QByteArray now = db.beatgrid(id, &nowVersion, &origin);
    if (now != grid || nowVersion != version || origin != QLatin1String("flxxx3")) {
        if (origin == QLatin1String("flxxx3")) {
            // Changed on both: the newer one counts.
            QSqlQuery query(db.database());
            query.prepare(QStringLiteral("SELECT modified FROM beatgrids WHERE track_id=:id"));
            query.bindValue(QStringLiteral(":id"), id);
            if (query.exec() && query.next()) {
                const QDateTime here =
                        QDateTime::fromString(query.value(0).toString(), Qt::ISODateWithMs);
                if (here.isValid() && modified.isValid() && here > modified) {
                    return QStringLiteral("older");
                }
            }
        }
        if (!db.setBeatgrid(id, grid, version, QStringLiteral("flxxx3"))) {
            return QStringLiteral("unknown");
        }
        QMutexLocker locker(&s_localMutex);
        const auto again = s_reanalysed.find(contentId);
        if (again != s_reanalysed.end()) {
            again->bpm = pBeats->getLastMarkerBpm().valueOr(again->bpm);
            saveReanalysed();
        }
    }
    if (pTrack) {
        pTrack->trySetBeats(pBeats);
    }
    return QStringLiteral("taken");
}

namespace {
std::function<void(const QString&, const QString&, const QByteArray&, int)> s_gridEdited;

// Phone: changes of the beat grid by hand go to the computer with the sync.
void watchEditedGrid(const TrackPointer& pTrack) {
    {
        QMutexLocker locker(&s_localMutex);
        if (!s_gridEdited) {
            return;
        }
    }
    Track* p = pTrack.get();
    if (p->property("flxxx3GridWatched").toBool()) {
        return;
    }
    p->setProperty("flxxx3GridWatched", true);
    // At once, in the thread of the change: the track may be gone a moment later.
    QObject::connect(p, &Track::beatsEdited, p, [p]() {
                const mixxx::BeatsPointer pBeats = p->getBeats();
                std::function<void(const QString&, const QString&, const QByteArray&, int)> handler;
                {
                    QMutexLocker locker(&s_localMutex);
                    handler = s_gridEdited;
                }
                if (handler && pBeats) {
                    handler(p->getLocation(),
                            pBeats->getVersion(),
                            pBeats->toByteArray(),
                            static_cast<int>(pBeats->getSampleRate().value()));
                } }, Qt::DirectConnection);
}

// Whether two grids have their beats and bars at the same places (checked at three places of
// the track; the first bar line decides where the bars start).
bool sameGrid(const mixxx::BeatsPointer& pOne, const mixxx::BeatsPointer& pTwo) {
    const double rate = pOne->getSampleRate().toDouble();
    if (pOne->getSampleRate() != pTwo->getSampleRate()) {
        return false;
    }
    for (const double seconds : {1.0, 60.0, 180.0}) {
        const mixxx::audio::FramePos position(seconds * rate);
        auto one = pOne->iteratorFrom(position);
        auto two = pTwo->iteratorFrom(position);
        // (A beat right at the place may count as before it in one of them.)
        const double tolerance = 0.002 * rate;
        if (*one - *two > tolerance) {
            ++two;
        } else if (*two - *one > tolerance) {
            ++one;
        }
        if (std::abs(*one - *two) > tolerance ||
                ((one - pOne->cbegin()) - (two - pTwo->cbegin())) % 4 != 0) {
            return false;
        }
    }
    return true;
}

// Phone: the waveform and beat grid of rekordbox from the computer instead of an own analysis.
void applySyncedWaveform(const TrackPointer& pTrack) {
    const QString location = pTrack->getLocation();
    std::function<QString(const QString&)> lookup;
    bool waveformDone = false;
    {
        QMutexLocker locker(&s_localMutex);
        if (!s_syncedWaveformLookup) {
            return;
        }
        waveformDone = s_syncedWaveformApplied.contains(location) && pTrack->getWaveform() &&
                pTrack->getWaveformSummary();
        lookup = s_syncedWaveformLookup;
    }
    const QString base = lookup(location);
    if (base.isEmpty() || !QFileInfo::exists(base + QStringLiteral(".EXT"))) {
        return;
    }
    QMutexLocker applyLocker(&s_applyMutex);
    const double offsetMs = syncedOffsetMs(location, base);
    // The beat grid of rekordbox, unless the track has it already (also when it was moved on
    // the phone since: that stays).
    const auto pBeats = pTrack->getBeats();
    // A track without any grid takes it again in every case (it was lost: the app was ended
    // before the track was saved).
    if (pBeats && QFileInfo::exists(base + QStringLiteral(".PHONE"))) {
        // Moved on this phone and not on the computer yet: stays.
    } else if (QFileInfo::exists(base + QStringLiteral(".OWN"))) {
        // The grid of FLXXX3 on the computer counts, unless it was moved on the phone since it
        // came (.MOVED). Compared at every load: the track may have an older one again (the app
        // was ended before the track was saved).
        if (!pBeats || QFileInfo::exists(base + QStringLiteral(".ownnew")) ||
                !QFileInfo::exists(base + QStringLiteral(".MOVED"))) {
            QFile file(base + QStringLiteral(".OWN"));
            QString version;
            QByteArray data;
            qint32 sampleRate = 0;
            double pcOffsetMs = offsetMs; // (not sent by an older FLXXX3)
            if (file.open(QIODevice::ReadOnly)) {
                QDataStream stream(&file);
                stream >> version >> data >> sampleRate;
                if (!stream.atEnd()) {
                    stream >> pcOffsetMs;
                }
            }
            const mixxx::BeatsPointer pOwn = gridForRate(version,
                    data,
                    sampleRate,
                    pTrack->getSampleRate(),
                    pcOffsetMs - offsetMs);
            if (pOwn) {
                if (!pBeats || !sameGrid(pBeats, pOwn)) {
                    const bool done = pTrack->trySetBeats(pOwn);
                    qInfo() << "beat grid of the computer:" << location << done;
                }
                QFile::remove(base + QStringLiteral(".ownnew"));
            }
        }
    } else if (QFileInfo::exists(base + QStringLiteral(".DAT")) &&
            (!pBeats || pBeats->getSubVersion() != mixxx::rekordboxconstants::beatsSubversion ||
                    QFileInfo::exists(base + QStringLiteral(".rbnew")))) {
        readAnalyze(pTrack, pTrack->getSampleRate(), offsetMs, true, base + QStringLiteral(".DAT"));
        QFile::remove(base + QStringLiteral(".rbnew"));
    }
    if (waveformDone) {
        return;
    }
    // An own analysis (shown before) gives way.
    pTrack->setWaveform(ConstWaveformPointer());
    pTrack->setWaveformSummary(ConstWaveformPointer());
    t_waveformOnly = true;
    // A name without .DAT file: only the waveform (the beat grid is done above).
    if (!applyOwnSyncedWaveform(pTrack, base + QStringLiteral(".EXT"), offsetMs)) {
        readAnalyzeFiles(pTrack, pTrack->getSampleRate(), offsetMs, base + QStringLiteral(".NDT"));
    }
    t_waveformOnly = false;
    if (pTrack->getWaveform()) {
        QMutexLocker locker(&s_localMutex);
        s_syncedWaveformApplied.insert(location);
    }
}
} // namespace

namespace {
std::function<void(const TrackPointer&)> s_trackLoaded; // (GUI thread)

// How much later the times of the cues of the sync are than those of FLXXX3 for this file.
double cueOffsetMs(const QString& location, std::optional<double> leadMs) {
    return leadMs ? *leadMs - decoderDelayMs(location)
                  : static_cast<double>(rekordboxTimingOffset(location));
}
} // namespace

double RekordboxFeature::cueLeadMs(const QString& location) {
    return rekordboxTimes(location).first;
}

QList<RekordboxFeature::LocalCue> RekordboxFeature::trackCues(const TrackPointer& pTrack,
        std::optional<double> leadMs,
        const QList<LocalCue>& known) {
    const double offset = cueOffsetMs(pTrack->getLocation(), leadMs);
    QList<LocalCue> cues = localCuesOf(pTrack, offset);
    // Cues that did not move keep their exact time (also one before the start of this file).
    QList<LocalCue> left = known;
    const auto isNear = [offset](int knownMs, int ms) {
        return std::abs(std::max(1.0, knownMs - offset) + offset - ms) <= 2.0;
    };
    for (LocalCue& cue : cues) {
        for (qsizetype i = 0; i < left.size(); ++i) {
            const LocalCue& other = left.at(i);
            const bool loop = cue.isLoop();
            if (other.kind == cue.kind && loop == other.isLoop() &&
                    isNear(other.inMs, cue.inMs) && (!loop || isNear(other.outMs, cue.outMs))) {
                cue.inMs = other.inMs;
                cue.outMs = other.outMs;
                left.removeAt(i);
                break;
            }
        }
    }
    return cues;
}

bool RekordboxFeature::setTrackCues(const TrackPointer& pTrack,
        std::optional<double> leadMs,
        const QList<LocalCue>& cues) {
    return putLocalCues(pTrack, cues, cueOffsetMs(pTrack->getLocation(), leadMs));
}

void RekordboxFeature::setTrackLoadHandler(std::function<void(const TrackPointer&)> handler) {
    s_trackLoaded = std::move(handler);
}

double RekordboxFeature::syncedTimingOffsetMs(const QString& location) {
    std::function<QString(const QString&)> lookup;
    {
        QMutexLocker locker(&s_localMutex);
        lookup = s_syncedWaveformLookup;
    }
    const QString base = lookup ? lookup(location) : QString();
    return base.isEmpty() ? -decoderDelayMs(location) : syncedOffsetMs(location, base);
}

void RekordboxFeature::setGridEditedHandler(
        std::function<void(const QString&, const QString&, const QByteArray&, int)> handler) {
    QMutexLocker locker(&s_localMutex);
    s_gridEdited = std::move(handler);
}

void RekordboxFeature::importDataForTrack(const TrackPointer& pTrack) {
    if (pTrack && importLocalData(pTrack)) {
        return;
    }
    if (pTrack) {
        applySyncedWaveform(pTrack);
        watchEditedGrid(pTrack);
        if (s_trackLoaded) {
            s_trackLoaded(pTrack);
        }
    }
    if (!pTrack || !g_pRekordboxCollection) {
        return;
    }
    if (pTrack->getWaveform() && pTrack->getWaveformSummary()) {
        return; // already imported
    }
#ifdef __ANDROID__
    mixxx::AndroidTrackCache::instance().noteAccess(pTrack->getLocation());
#endif
    const QString location = pTrack->getLocation();
    // Only files on a stick ("/Contents/..." inside the volume, as in the Rekordbox database).
    const QString relative = mixxx::platform::removableVolumeRelativePath(location);
    if (relative.isEmpty()) {
        return;
    }
    QSqlQuery query(g_pRekordboxCollection->database());
    query.prepare(QStringLiteral("SELECT analyze_path, key, color FROM ") + kRekordboxLibraryTable +
            // Two sticks can hold the same file: the one of this stick counts.
            QStringLiteral(" WHERE analyze_path IS NOT NULL "
                           "AND substr(location, -length(:rel)) = :rel "
                           "ORDER BY instr(location, :volume) > 0 DESC LIMIT 1"));
    query.bindValue(QStringLiteral(":rel"), relative);
    const QString volume = mixxx::platform::removableVolumeIdOfPath(location);
    query.bindValue(QStringLiteral(":volume"), volume);
    if (!query.exec() || !query.next()) {
        return;
    }
    {
        QMutexLocker applyLocker(&s_applyMutex);
        if (pTrack->getWaveform() && pTrack->getWaveformSummary()) {
            return; // the worker thread of the list was faster
        }
        applyRekordboxTrackData(pTrack,
                location,
                query.value(0).toString(),
                query.value(1).toString(),
                query.value(2));
    }

    // "TRACK" number of the player display: the position of the track in the
    // list of the stick (the first playlist that contains it).
    QSqlQuery positionQuery(g_pRekordboxCollection->database());
    positionQuery.prepare(QStringLiteral("SELECT pt.position FROM ") +
            kRekordboxPlaylistTracksTable + QStringLiteral(" pt JOIN ") + kRekordboxLibraryTable +
            QStringLiteral(" l ON l.id = pt.track_id WHERE substr(l.location, -length(:rel)) = :rel "
                           "AND l.analyze_path IS NOT NULL "
                           "ORDER BY instr(l.location, :volume) > 0 DESC, "
                           // The combined list of all sources is no list of the stick.
                           "(SELECT name FROM rekordbox_playlists p WHERE p.id = pt.playlist_id) "
                           "= 'ALL STICKS', pt.playlist_id LIMIT 1"));
    positionQuery.bindValue(QStringLiteral(":rel"), relative);
    positionQuery.bindValue(QStringLiteral(":volume"), volume);
    if (positionQuery.exec() && positionQuery.next()) {
        const int position = positionQuery.value(0).toInt();
        if (position > 0) {
            pTrack->setTrackNumber(QStringLiteral("%1").arg(position, 2, 10, QLatin1Char('0')));
        }
    }
}
#endif

namespace {
// The sources of the DJ mode, see chooseSources().
struct SourceChoice {
    // False (PLAYER mode): every stick, no music folders.
    bool limited = false;
    QStringList off;
    bool folders = false;
    bool operator==(const SourceChoice& other) const {
        return limited == other.limited && off == other.off && folders == other.folders;
    }
};
SourceChoice s_sourceChoice;
// See setFolderTrackInfo() (GUI thread).
QHash<QString, RekordboxFeature::FolderTrackInfo> s_folderTrackInfo;
QPointer<RekordboxFeature> s_pSourceFeature;
} // namespace

RekordboxFeature::RekordboxFeature(
        Library* pLibrary,
        UserSettingsPointer pConfig)
        : BaseExternalLibraryFeature(pLibrary, pConfig, QStringLiteral("rekordbox")),
          m_pSidebarModel(make_parented<TreeItemModel>(this)) {
    QString tableName = kRekordboxLibraryTable;
    QString idColumn = LIBRARYTABLE_ID;
    QStringList columns = {
            LIBRARYTABLE_ID,
            LIBRARYTABLE_ARTIST,
            LIBRARYTABLE_TITLE,
            LIBRARYTABLE_ALBUM,
            LIBRARYTABLE_YEAR,
            LIBRARYTABLE_GENRE,
            LIBRARYTABLE_TRACKNUMBER,
            TRACKLOCATIONSTABLE_LOCATION,
            LIBRARYTABLE_COMMENT,
            LIBRARYTABLE_RATING,
            LIBRARYTABLE_DURATION,
            LIBRARYTABLE_BITRATE,
            LIBRARYTABLE_BPM,
            LIBRARYTABLE_KEY,
            LIBRARYTABLE_COLOR,
            LIBRARYTABLE_FILETYPE,
            REKORDBOX_ANALYZE_PATH};

    const QStringList searchColumns = {
            LIBRARYTABLE_ARTIST,
            LIBRARYTABLE_TITLE,
            LIBRARYTABLE_ALBUM,
            LIBRARYTABLE_GENRE,
            LIBRARYTABLE_TRACKNUMBER,
            TRACKLOCATIONSTABLE_LOCATION,
            LIBRARYTABLE_COMMENT};

    m_trackSource = QSharedPointer<BaseTrackCache>::create(
            m_pTrackCollection,
            tableName,
            std::move(idColumn),
            std::move(columns),
            std::move(searchColumns),
            false);
    m_pRekordboxPlaylistModel = make_parented<RekordboxPlaylistModel>(
            this, pLibrary->trackCollectionManager(), m_trackSource);

    m_title = tr("Rekordbox");
#ifdef FLXXX3
    g_pRekordboxCollection = m_pTrackCollection;
#endif

    QSqlDatabase database = m_pTrackCollection->database();
    ScopedTransaction transaction(database);
    // Drop any leftover temporary Rekordbox database tables if they exist
    dropTable(database, kRekordboxPlaylistTracksTable);
    dropTable(database, kRekordboxPlaylistsTable);
    dropTable(database, kRekordboxLibraryTable);

    // Create new temporary Rekordbox database tables
    createLibraryTable(database, kRekordboxLibraryTable);
    createPlaylistsTable(database, kRekordboxPlaylistsTable);
    createPlaylistTracksTable(database, kRekordboxPlaylistTracksTable);
    transaction.commit();

    connect(&m_devicesFutureWatcher,
            &QFutureWatcher<QList<TreeItem*>>::finished,
            this,
            &RekordboxFeature::onRekordboxDevicesFound);
    connect(&m_tracksFutureWatcher,
            &QFutureWatcher<QString>::finished,
            this,
            &RekordboxFeature::onTracksFound);
    // initialize the model
    m_pSidebarModel->setRootItem(TreeItem::newRoot(this));

#ifdef FLXXX3
    // FLXXX3: a stick is only read. As soon as it is pulled, its
    // tracks disappear from the library as if it had never been there, and
    // a newly inserted stick is picked up without opening the Rekordbox entry.
    auto* pVolumeTimer = new QTimer(this);
    connect(pVolumeTimer, &QTimer::timeout, this, &RekordboxFeature::checkRemovableVolumes);
    connect(&m_mountedFutureWatcher, &QFutureWatcher<QSet<QString>>::finished, this, &RekordboxFeature::onMountedVolumesRead);
    pVolumeTimer->start(2000);
    QTimer::singleShot(0, this, &RekordboxFeature::checkRemovableVolumes);

    // The music folders as a source of the DJ mode follow the library.
    s_pSourceFeature = this;
    m_folderTimer.setSingleShot(true);
    m_folderTimer.setInterval(700);
    connect(&m_folderTimer, &QTimer::timeout, this, [this]() {
        if (m_tracksFuture.isRunning()) {
            m_folderTimer.start();
        } else if (rebuildFolderTracks()) {
            applyFolderTrackInfo();
            rebuildAllSticksList();
            showCurrentList();
        }
    });
    connect(pLibrary->trackCollectionManager(),
            &TrackCollectionManager::libraryScanFinished,
            &m_folderTimer,
            qOverload<>(&QTimer::start));
    connect(m_pTrackCollection,
            &TrackCollection::tracksRemoved,
            &m_folderTimer,
            qOverload<>(&QTimer::start));
    connect(m_pTrackCollection,
            &TrackCollection::tracksChanged,
            this,
            &RekordboxFeature::onLibraryTracksChanged);
#endif
}

#ifdef FLXXX3
void RekordboxFeature::checkRemovableVolumes() {
    // ADVANCED SETTINGS > START > READ STICKS: with "ON REQUEST" a stick is only read after
    // the READ STICKS NOW button (it sets this key).
    const ConfigKey scanRequest(QStringLiteral("[AndroidDJ]"), QStringLiteral("stick_scan_request"));
    if (m_pConfig && m_pConfig->getValue(scanRequest, QStringLiteral("0")) == QStringLiteral("1")) {
        m_pConfig->setValue(scanRequest, QStringLiteral("0"));
        m_manualScan = true;
        parseNextDevice();
    }
    // Library folders added or removed (SOURCE > ADD FOLDER): look for Rekordbox exports in them.
    {
        QStringList folders;
        // The same paths as the SOURCE screen lists (QmlLibraryProxy::libraryDirectories()).
        const auto dirs = m_pTrackCollection->getDirectoryDAO().getRootDirectories();
        for (const auto& dir : dirs) {
            folders << dir.path;
        }
        folders.sort();
        if (folders != m_libraryFolders) {
            m_libraryFolders = folders;
            startDeviceSearch();
        }
    }
    if (m_mountedFutureWatcher.isRunning()) {
        return;
    }
    // The platform layer lists the removable volumes (Android: /proc/self/mountinfo, which is
    // much cheaper than QStorageInfo::mountedVolumes(); Windows: the drives). On a worker
    // thread: even that costs some ms.
    m_mountedFutureWatcher.setFuture(QtConcurrent::run([]() {
        const QStringList ids = mixxx::platform::removableVolumeIds();
        return QSet<QString>(ids.cbegin(), ids.cend());
    }));
}

void RekordboxFeature::onMountedVolumesRead() {
    const QSet<QString> mounted = m_mountedFutureWatcher.result();
    if (m_volumesChecked && mounted == m_mountedVolumes) {
        return;
    }
    m_mountedVolumes = mounted;
    m_volumesChecked = true;

    // A stick was plugged in or removed: the waveform previews and Rekordbox data that were read
    // from it are dropped, so that they are read again (the stick may have been exported anew).
    {
        QMutexLocker locker(&s_trackCacheMutex);
        s_trackCache.clear();
        s_previewCache.clear();
    }

    // Tracks of volumes that are not mounted (any more): delete them from the
    // library, including their cues, beats and waveforms.
    QSqlDatabase database = m_pTrackCollection->database();
    QSqlQuery query(database);
    if (!query.exec(QStringLiteral(
                "SELECT library.id, track_locations.location FROM library "
                "JOIN track_locations ON library.location = track_locations.id"))) {
        LOG_FAILED_QUERY(query);
        return;
    }
    QList<TrackRef> goneTracks;
    while (query.next()) {
        const QString volumeId =
                mixxx::platform::removableVolumeIdOfPath(query.value(1).toString());
        if (volumeId.isEmpty() || mounted.contains(volumeId)) {
            continue;
        }
        goneTracks.append(TrackRef::fromFilePath(query.value(1).toString(), TrackId(query.value(0))));
    }
    if (!goneTracks.isEmpty()) {
        static_cast<Library*>(parent())->trackCollectionManager()->purgeTracks(goneTracks);
    }
    // Update the Rekordbox sidebar (removed or new stick).
    startDeviceSearch();
}
#endif

#ifdef FLXXX3
void RekordboxFeature::parseNextDevice() {
    if (m_silentParse || m_tracksFuture.isRunning()) {
        return;
    }
    const bool autoRead = !m_pConfig ||
            m_pConfig->getValue(ConfigKey(QStringLiteral("[AndroidDJ]"),
                                        QStringLiteral("adv_stick_auto")),
                    QStringLiteral("1")) != QStringLiteral("0");
    if (!autoRead && !m_manualScan) {
        return;
    }
    TreeItem* root = m_pSidebarModel->getRootItem();
    for (int i = 0; i < root->childRows(); ++i) {
        TreeItem* pDevice = root->child(i);
        QList<QVariant> data = pDevice->getData().toList();
        if (data.size() > 1 && data[1].toString() == IS_RECORDBOX_DEVICE) {
            m_silentParse = true;
            startDeviceParse(pDevice);
            data[1] = QVariant(IS_NOT_RECORDBOX_DEVICE);
            pDevice->setData(QVariant(data));
            return;
        }
    }
    // Nothing left to read: the next request starts again.
    m_manualScan = false;
}

// ---- the sources of the DJ mode: sticks and music folders, each can be switched off ----

// static
void RekordboxFeature::chooseSources(bool limited, const QStringList& off, bool folders) {
    const SourceChoice choice{limited, off, folders};
    if (choice == s_sourceChoice) {
        return;
    }
    s_sourceChoice = choice;
    if (s_pSourceFeature) {
        s_pSourceFeature->refreshSources();
    }
}

void RekordboxFeature::refreshSources() {
    if (m_tracksFuture.isRunning()) {
        return; // a stick is being written into the tables: onTracksFound() does it
    }
    rebuildFolderTracks();
    applyFolderTrackInfo();
    rebuildAllSticksList();
    showCurrentList();
}

bool RekordboxFeature::isSourceActive(const QString& devicePath) const {
    if (!s_sourceChoice.limited) {
        return true;
    }
    if (m_libraryFolders.contains(devicePath)) {
        return s_sourceChoice.folders;
    }
    // "E:/" -> "E:", "/storage/<id>" -> "<id>": as QmlDeviceStatusProxy names the sticks.
    QString id = devicePath;
    while (id.endsWith(QLatin1Char('/'))) {
        id.chop(1);
    }
    id = id.mid(id.lastIndexOf(QLatin1Char('/')) + 1);
    return !s_sourceChoice.off.contains(id, Qt::CaseInsensitive);
}

// The tracks of the music folders next to those of the sticks, one playlist per folder, so that
// one list can hold both. Their rows have no analyze_path; rb_id is the id of the library.
// Returns true if tracks came or went.
bool RekordboxFeature::rebuildFolderTracks() {
    if (!s_sourceChoice.limited || !s_sourceChoice.folders) {
        return false;
    }
    QSqlDatabase database = m_pTrackCollection->database();
    const QString fromLibrary = QStringLiteral(
            " FROM library JOIN track_locations ON library.location = track_locations.id "
            "WHERE COALESCE(library.mixxx_deleted, 0) = 0 "
            "AND COALESCE(track_locations.fs_deleted, 0) = 0 "
            "AND substr(track_locations.location, 1, length(:prefix)) = :prefix ");
    const auto folderPrefix = [](const QString& folder) {
        return folder.endsWith(QLatin1Char('/')) ? folder : folder + QLatin1Char('/');
    };
    // Unchanged: the list on the screen stays as it is.
    QString stamp;
    for (const QString& folder : std::as_const(m_plainFolders)) {
        QSqlQuery query(database);
        query.prepare(QStringLiteral("SELECT COUNT(*), COALESCE(SUM(library.id), 0), "
                                     "COALESCE(MAX(library.id), 0)") +
                fromLibrary);
        query.bindValue(QStringLiteral(":prefix"), folderPrefix(folder));
        if (!query.exec() || !query.next()) {
            LOG_FAILED_QUERY(query);
            return false;
        }
        stamp += folder + QLatin1Char('|') + query.value(0).toString() + QLatin1Char('|') +
                query.value(1).toString() + QLatin1Char('|') + query.value(2).toString() +
                QLatin1Char('\n');
    }
    if (stamp == m_folderStamp) {
        return false;
    }
    ScopedTransaction transaction(database);
    for (const QString& statement : QStringList{
                 QStringLiteral("DELETE FROM ") + kRekordboxPlaylistTracksTable +
                         QStringLiteral(" WHERE track_id IN (SELECT id FROM ") +
                         kRekordboxLibraryTable + QStringLiteral(" WHERE analyze_path IS NULL)"),
                 QStringLiteral("DELETE FROM ") + kRekordboxLibraryTable +
                         QStringLiteral(" WHERE analyze_path IS NULL"),
         }) {
        QSqlQuery query(database);
        if (!query.exec(statement)) {
            LOG_FAILED_QUERY(query);
            return false;
        }
    }
    for (const QString& folder : std::as_const(m_plainFolders)) {
        QSqlQuery playlist(database);
        playlist.prepare(QStringLiteral("INSERT OR IGNORE INTO ") + kRekordboxPlaylistsTable +
                QStringLiteral(" (name) VALUES (:name)"));
        playlist.bindValue(QStringLiteral(":name"), folder);
        if (!playlist.exec()) {
            LOG_FAILED_QUERY(playlist);
            return false;
        }
        // A folder inside another one: its files are in the list once.
        QSqlQuery tracks(database);
        tracks.prepare(QStringLiteral("INSERT OR IGNORE INTO ") + kRekordboxLibraryTable +
                QStringLiteral(" (rb_id, artist, album_artist, title, album, year, genre, "
                               "tracknumber, location, comment, duration, bitrate, bpm, key, "
                               "key_id, filetype, rating, analyze_path, device, color) "
                               "SELECT library.id, artist, album_artist, title, album, year, "
                               "genre, tracknumber, track_locations.location, comment, "
                               "CAST(ROUND(duration) AS INTEGER), bitrate, bpm, key, key_id, "
                               "LOWER(filetype), rating, NULL, :device, color") +
                fromLibrary);
        tracks.bindValue(QStringLiteral(":device"), folder);
        tracks.bindValue(QStringLiteral(":prefix"), folderPrefix(folder));
        if (!tracks.exec()) {
            LOG_FAILED_QUERY(tracks);
            return false;
        }
    }
    // By location, not by device: the files of a folder inside another one are in both lists.
    for (const QString& folder : std::as_const(m_plainFolders)) {
        QSqlQuery list(database);
        list.prepare(QStringLiteral("INSERT INTO ") + kRekordboxPlaylistTracksTable +
                QStringLiteral(" (playlist_id, track_id, position) "
                               "SELECT (SELECT id FROM ") +
                kRekordboxPlaylistsTable +
                QStringLiteral(" WHERE name = :name), id, "
                               "ROW_NUMBER() OVER (ORDER BY artist COLLATE NOCASE, "
                               "title COLLATE NOCASE) FROM ") +
                kRekordboxLibraryTable +
                QStringLiteral(" WHERE analyze_path IS NULL "
                               "AND substr(location, 1, length(:prefix)) = :prefix"));
        list.bindValue(QStringLiteral(":name"), folder);
        list.bindValue(QStringLiteral(":prefix"), folderPrefix(folder));
        if (!list.exec()) {
            LOG_FAILED_QUERY(list);
            return false;
        }
    }
    transaction.commit();
    m_folderStamp = stamp;
    return true;
}

// Tags, BPM or key of library tracks changed (e.g. analysed): their rows follow.
void RekordboxFeature::onLibraryTracksChanged(const QSet<TrackId>& trackIds) {
    if (m_folderStamp.isEmpty() || trackIds.isEmpty() || m_tracksFuture.isRunning()) {
        return;
    }
    QStringList ids;
    ids.reserve(trackIds.size());
    for (const TrackId& trackId : trackIds) {
        ids << trackId.toString();
    }
    const QString rows = QStringLiteral(" WHERE analyze_path IS NULL AND rb_id IN (") +
            ids.join(QLatin1Char(',')) + QLatin1Char(')');
    QSqlDatabase database = m_pTrackCollection->database();
    QSqlQuery find(database);
    if (!find.exec(QStringLiteral("SELECT id FROM ") + kRekordboxLibraryTable + rows)) {
        LOG_FAILED_QUERY(find);
        return;
    }
    QSet<TrackId> changed;
    while (find.next()) {
        changed.insert(TrackId(find.value(0)));
    }
    if (changed.isEmpty()) {
        return;
    }
    QSqlQuery update(database);
    if (!update.exec(QStringLiteral("UPDATE ") + kRekordboxLibraryTable +
                QStringLiteral(" SET (artist, album_artist, title, album, year, genre, "
                               "tracknumber, comment, duration, bitrate, bpm, key, key_id, "
                               "rating, color) = (SELECT l.artist, l.album_artist, l.title, "
                               "l.album, l.year, l.genre, l.tracknumber, l.comment, "
                               "CAST(ROUND(l.duration) AS INTEGER), l.bitrate, l.bpm, l.key, "
                               "l.key_id, l.rating, l.color FROM library l WHERE l.id = ") +
                kRekordboxLibraryTable + QStringLiteral(".rb_id)") + rows)) {
        LOG_FAILED_QUERY(update);
        return;
    }
    applyFolderTrackInfo();
    m_trackSource->slotTracksAddedOrChanged(changed);
}

// static
void RekordboxFeature::setFolderTrackInfo(QHash<QString, FolderTrackInfo> info) {
    s_folderTrackInfo = std::move(info);
    if (s_pSourceFeature && !s_pSourceFeature->m_tracksFuture.isRunning()) {
        // (While a stick is being written into the tables: refreshSources() does it afterwards.)
        s_pSourceFeature->applyFolderTrackInfo();
    }
}

// Puts setFolderTrackInfo() on the rows of the music folders; only what differs is written.
// Returns the rows that changed (the list on the screen follows).
QSet<TrackId> RekordboxFeature::applyFolderTrackInfo() {
    QSet<TrackId> changed;
    if (s_folderTrackInfo.isEmpty() || !s_sourceChoice.limited || !s_sourceChoice.folders) {
        return changed;
    }
    QSqlDatabase database = m_pTrackCollection->database();
    QSqlQuery rows(database);
    rows.setForwardOnly(true);
    if (!rows.exec(QStringLiteral("SELECT id, location, title, artist, album, genre, comment, "
                                  "key, bpm, year, rating, key_id FROM ") +
                kRekordboxLibraryTable + QStringLiteral(" WHERE analyze_path IS NULL"))) {
        LOG_FAILED_QUERY(rows);
        return changed;
    }
    struct Row {
        int id;
        FolderTrackInfo info;
        int keyId;
    };
    QList<Row> updates;
    while (rows.next()) {
        const auto it = s_folderTrackInfo.constFind(localKey(rows.value(1).toString()));
        if (it == s_folderTrackInfo.cend()) {
            continue;
        }
        Row row{rows.value(0).toInt(), FolderTrackInfo{}, rows.value(11).toInt()};
        bool differs = false;
        const auto text = [&](int column, const QString& wanted) {
            const QString now = rows.value(column).toString();
            if (wanted.isEmpty() || wanted == now) {
                return now;
            }
            differs = true;
            return wanted;
        };
        row.info.title = text(2, it->title);
        row.info.artist = text(3, it->artist);
        row.info.album = text(4, it->album);
        row.info.genre = text(5, it->genre);
        row.info.comment = text(6, it->comment);
        const QString keyNow = rows.value(7).toString();
        row.info.key = text(7, it->key);
        if (row.info.key != keyNow) {
            row.keyId = static_cast<int>(KeyUtils::guessKeyFromText(row.info.key));
        }
        row.info.bpm = rows.value(8).toDouble();
        if (it->bpm > 0 && std::abs(it->bpm - row.info.bpm) >= 0.005) {
            row.info.bpm = it->bpm;
            differs = true;
        }
        row.info.year = rows.value(9).toInt();
        if (it->year > 0 && it->year != row.info.year) {
            row.info.year = it->year;
            differs = true;
        }
        // Stars taken away count as well.
        row.info.rating = it->rating;
        differs = differs || it->rating != rows.value(10).toInt();
        if (differs) {
            updates.append(row);
        }
    }
    rows.finish();
    if (updates.isEmpty()) {
        return changed;
    }
    ScopedTransaction transaction(database);
    QSqlQuery update(database);
    update.prepare(QStringLiteral("UPDATE ") + kRekordboxLibraryTable +
            QStringLiteral(" SET title = :title, artist = :artist, album = :album, "
                           "genre = :genre, comment = :comment, key = :key, key_id = :key_id, "
                           "bpm = :bpm, year = :year, rating = :rating WHERE id = :id"));
    for (const Row& row : std::as_const(updates)) {
        update.bindValue(QStringLiteral(":title"), row.info.title);
        update.bindValue(QStringLiteral(":artist"), row.info.artist);
        update.bindValue(QStringLiteral(":album"), row.info.album);
        update.bindValue(QStringLiteral(":genre"), row.info.genre);
        update.bindValue(QStringLiteral(":comment"), row.info.comment);
        update.bindValue(QStringLiteral(":key"), row.info.key);
        update.bindValue(QStringLiteral(":key_id"), row.keyId);
        update.bindValue(QStringLiteral(":bpm"), row.info.bpm);
        update.bindValue(QStringLiteral(":year"),
                row.info.year > 0 ? QVariant(row.info.year) : QVariant());
        update.bindValue(QStringLiteral(":rating"), row.info.rating);
        update.bindValue(QStringLiteral(":id"), row.id);
        if (!update.exec()) {
            LOG_FAILED_QUERY(update);
            return changed;
        }
        changed.insert(TrackId(QVariant(row.id)));
    }
    transaction.commit();
    m_trackSource->slotTracksAddedOrChanged(changed);
    return changed;
}

// One list with the tracks of all sources that are switched on.
void RekordboxFeature::rebuildAllSticksList() {
    const QString allName = QStringLiteral("ALL STICKS");
    QSqlDatabase database = m_pTrackCollection->database();
    ScopedTransaction transaction(database);
    const auto playlistId = [&database](const QString& name) {
        QSqlQuery find(database);
        find.prepare("SELECT id FROM " + kRekordboxPlaylistsTable + " WHERE name=:name");
        find.bindValue(":name", name);
        return find.exec() && find.next() ? find.value(0).toInt() : kInvalidPlaylistId;
    };
    int allId = playlistId(allName);
    if (allId == kInvalidPlaylistId) {
        QSqlQuery insert(database);
        insert.prepare("INSERT INTO " + kRekordboxPlaylistsTable + " (name) VALUES (:name)");
        insert.bindValue(":name", allName);
        if (!insert.exec()) {
            LOG_FAILED_QUERY(insert);
            return;
        }
        allId = insert.lastInsertId().toInt();
    }
    QSqlQuery clear(database);
    clear.prepare("DELETE FROM " + kRekordboxPlaylistTracksTable + " WHERE playlist_id=:id");
    clear.bindValue(":id", allId);
    if (!clear.exec()) {
        LOG_FAILED_QUERY(clear);
    }
    QStringList stillThere;
    QStringList shown;
    for (const QString& devicePlaylist : std::as_const(m_devicePlaylists)) {
        if (playlistId(devicePlaylist) == kInvalidPlaylistId) {
            continue; // stick pulled
        }
        stillThere.append(devicePlaylist);
        if (isSourceActive(devicePlaylist)) {
            shown.append(devicePlaylist);
        }
    }
    if (s_sourceChoice.limited && s_sourceChoice.folders) {
        shown += m_plainFolders;
    }
    for (const QString& source : std::as_const(shown)) {
        const int sourceId = playlistId(source);
        if (sourceId == kInvalidPlaylistId) {
            continue;
        }
        // One source after the other (not their first tracks, then their second ones ...).
        QSqlQuery copy(database);
        copy.prepare("INSERT INTO " + kRekordboxPlaylistTracksTable +
                " (playlist_id, track_id, position) "
                "SELECT :all, track_id, position + (SELECT COALESCE(MAX(position) + 1, 0) FROM " +
                kRekordboxPlaylistTracksTable + " WHERE playlist_id=:allAgain) FROM " +
                kRekordboxPlaylistTracksTable +
                " WHERE playlist_id=:device AND track_id NOT IN (SELECT track_id FROM " +
                kRekordboxPlaylistTracksTable + " WHERE playlist_id=:allOnce)");
        copy.bindValue(":all", allId);
        copy.bindValue(":allAgain", allId);
        copy.bindValue(":device", sourceId);
        copy.bindValue(":allOnce", allId);
        if (!copy.exec()) {
            LOG_FAILED_QUERY(copy);
        }
    }
    transaction.commit();
    m_devicePlaylists = stillThere;
    // DJ mode: with every source off (or pulled) the list is empty, not the last one.
    m_devicePlaylist = stillThere.isEmpty() && !s_sourceChoice.limited ? QString() : allName;
}
#endif

RekordboxFeature::~RekordboxFeature() {
    m_devicesFuture.waitForFinished();
    m_tracksFuture.waitForFinished();

    // Drop temporary Rekordbox database tables on shutdown
    QSqlDatabase database = m_pTrackCollection->database();
    ScopedTransaction transaction(database);
    dropTable(database, kRekordboxPlaylistTracksTable);
    dropTable(database, kRekordboxPlaylistsTable);
    dropTable(database, kRekordboxLibraryTable);
    transaction.commit();
}

void RekordboxFeature::bindLibraryWidget(WLibrary* pLibraryWidget,
        KeyboardEventFilter* keyboard) {
    Q_UNUSED(keyboard);
    parented_ptr<WLibraryTextBrowser> pEdit = make_parented<WLibraryTextBrowser>(pLibraryWidget);
    pEdit->setHtml(formatRootViewHtml());
    pEdit->setOpenLinks(false);
    connect(pEdit, &WLibraryTextBrowser::anchorClicked, this, &RekordboxFeature::htmlLinkClicked);
    pLibraryWidget->registerView("REKORDBOXHOME", pEdit);
}

void RekordboxFeature::htmlLinkClicked(const QUrl& link) {
    if (QString(link.path()) == "refresh") {
        activate();
    } else {
        qDebug() << "Unknown link clicked" << link;
    }
}

std::unique_ptr<BaseSqlTableModel>
RekordboxFeature::createPlaylistModelForPlaylist(const QVariant& data) {
    VERIFY_OR_DEBUG_ASSERT(data.canConvert<QVariantList>()) {
        return {};
    }
    QVariantList playlists = data.toList();
    VERIFY_OR_DEBUG_ASSERT(playlists.size() > 0) {
        return {};
    }
    auto pModel = std::make_unique<RekordboxPlaylistModel>(
            this, m_pLibrary->trackCollectionManager(), m_trackSource);
    pModel->setPlaylist(playlists.at(0).toString());
    return pModel;
}

QVariant RekordboxFeature::title() {
    return m_title;
}

bool RekordboxFeature::isSupported() {
    return true;
}

TreeItemModel* RekordboxFeature::sidebarModel() const {
    return m_pSidebarModel;
}

QString RekordboxFeature::formatRootViewHtml() const {
    QString title = tr("Rekordbox");
    QString summary = tr(
            "Reads databases exported for Pioneer CDJ / XDJ players using "
            "the Rekordbox Export mode.<br/>"
            "Rekordbox can only export to USB or SD devices with a FAT or "
            "HFS file system.<br/>"
            "Mixxx can read a database from any device that contains the "
            "database folders (<tt>PIONEER</tt> and <tt>Contents</tt>).<br/>"
            "Not supported are Rekordbox databases that have been moved to "
            "an external device via<br/>"
            "<i>Preferences > Advanced > Database management</i>.<br/>"
            "<br/>"
            "The following data is read:");

    QStringList items;

    items
            << tr("Folders")
            << tr("Playlists")
            << tr("Beatgrids")
            << tr("Hot cues")
            << tr("Memory cues")
            << tr("Loops (only the first loop is currently usable in Mixxx)");

    QString html;
    QString refreshLink = tr("Check for attached Rekordbox USB / SD devices (refresh)");
    html.append(QString("<h2>%1</h2>").arg(title));
    html.append(QString("<p>%1</p>").arg(summary));
    html.append(QString("<ul>"));
    for (const auto& item : std::as_const(items)) {
        html.append(QString("<li>%1</li>").arg(item));
    }
    html.append(QString("</ul>"));

    //Colorize links in lighter blue, instead of QT default dark blue.
    //Links are still different from regular text, but readable on dark/light backgrounds.
    //https://github.com/mixxxdj/mixxx/issues/9103
    html.append(QString("<a style=\"color:#0496FF;\" href=\"refresh\">%1</a>")
                        .arg(refreshLink));
    return html;
}

void RekordboxFeature::refreshLibraryModels() {
}

void RekordboxFeature::startDeviceSearch() {
    if (m_devicesFuture.isRunning()) {
        // A search is running (it was e.g. started by activate() and by the volume check at
        // the same time): one is enough.
        return;
    }
#ifdef FLXXX3
    const QStringList folders = m_libraryFolders;
#else
    const QStringList folders;
#endif
    m_devicesFuture = QtConcurrent::run(findRekordboxDevices, folders);
    m_devicesFutureWatcher.setFuture(m_devicesFuture);
}

#ifdef FLXXX3
bool RekordboxFeature::hasRekordboxExport(const QString& folderPath) {
    return !findRekordboxPdbPath(folderPath).isEmpty();
}
#endif

void RekordboxFeature::activate() {
    qDebug() << "RekordboxFeature::activate()";

    // Let a worker thread do the XML parsing
    startDeviceSearch();
    m_title = tr("(loading) Rekordbox");
    //calls a slot in the sidebar model such that 'Rekordbox (isLoading)' is displayed.
    emit featureIsLoading(this, true);

    emit enableCoverArtDisplay(true);
    emit switchToView("REKORDBOXHOME");
    emit disableSearch();
#ifdef FLXXX3
    // BROWSE screen (QML): show the tracks of the stick read so far.
    m_shown = true;
    m_userPlaylist.clear();
    showCurrentList();
#endif
}

void RekordboxFeature::activateChild(const QModelIndex& index) {
    if (!index.isValid()) {
        return;
    }

    //access underlying TreeItem object
    TreeItem* item = static_cast<TreeItem*>(index.internalPointer());
    if (!(item && item->getData().isValid())) {
        return;
    }

    // TreeItem list data holds 2 values in a QList and have different meanings.
    // If the 2nd QList element IS_RECORDBOX_DEVICE, the 1st element is the
    // filesystem device path, and the parseDeviceDB concurrent thread to parse
    // the Rekcordbox database is initiated. If the 2nd element is
    // IS_NOT_RECORDBOX_DEVICE, the 1st element is the playlist path and it is
    // activated.
    QList<QVariant> data = item->getData().toList();
    QString playlist = data[0].toString();
    bool doParseDeviceDB = data[1].toString() == IS_RECORDBOX_DEVICE;

    qDebug() << "RekordboxFeature::activateChild " << item->getLabel()
             << " playlist: " << playlist << " doParseDeviceDB: " << doParseDeviceDB;

    if (doParseDeviceDB) {
        qDebug() << "Parse Rekordbox Device DB: " << playlist;

        // One device at a time (the worker owns m_pParseTree until it is done); the device
        // stays unread and is read later (parseNextDevice).
        if (m_tracksFuture.isRunning()) {
            return;
        }
        // Let a worker thread do the XML parsing
#ifdef FLXXX3
        m_userPlaylist.clear();
#endif
        startDeviceParse(item);

        // This device is now a playlist element, future activations should treat is
        // as such
        data[1] = QVariant(IS_NOT_RECORDBOX_DEVICE);
        item->setData(QVariant(data));
    } else {
        qDebug() << "Activate Rekordbox Playlist: " << playlist;
#ifdef FLXXX3
        m_userPlaylist = playlist;
#endif
        m_pRekordboxPlaylistModel->setPlaylist(playlist);
        emit showTrackModel(m_pRekordboxPlaylistModel);
    }
}

#ifdef FLXXX3
// static
void RekordboxFeature::showOwnPlaylist(const QString& key, const QVariantList& tracks) {
    RekordboxFeature* const pFeature = s_pSourceFeature;
    if (!pFeature) {
        return;
    }
    const QString name = QStringLiteral("FLXXX3 ") + key;
    if (pFeature->m_userPlaylist == name && pFeature->m_ownPlaylist == name &&
            pFeature->m_ownTracks == tracks) {
        return;
    }
    pFeature->m_ownPlaylist = name;
    pFeature->m_ownTracks = tracks;
    pFeature->m_userPlaylist = name;
    pFeature->m_shown = true;
    if (pFeature->m_tracksFuture.isRunning()) {
        return; // a stick is being written into the tables: onTracksFound() shows it
    }
    pFeature->showCurrentList();
}

// Writes the opened playlist of the player into the tables. Its tracks are the rows of the music
// folders (or of a folder with a Rekordbox export); files elsewhere get a row of their own, which
// is only in this playlist.
bool RekordboxFeature::fillOwnPlaylist() {
    QSqlDatabase database = m_pTrackCollection->database();
    ScopedTransaction transaction(database);
    QSqlQuery add(database);
    add.prepare(QStringLiteral("INSERT OR IGNORE INTO ") + kRekordboxPlaylistsTable +
            QStringLiteral(" (name) VALUES (:name)"));
    add.bindValue(QStringLiteral(":name"), m_ownPlaylist);
    QSqlQuery find(database);
    find.prepare(QStringLiteral("SELECT id FROM ") + kRekordboxPlaylistsTable +
            QStringLiteral(" WHERE name = :name"));
    find.bindValue(QStringLiteral(":name"), m_ownPlaylist);
    if (!add.exec() || !find.exec() || !find.next()) {
        LOG_FAILED_QUERY(find);
        return false;
    }
    const int playlistId = find.value(0).toInt();
    find.finish();
    QSqlQuery clear(database);
    clear.prepare(QStringLiteral("DELETE FROM ") + kRekordboxPlaylistTracksTable +
            QStringLiteral(" WHERE playlist_id = :id"));
    clear.bindValue(QStringLiteral(":id"), playlistId);
    if (!clear.exec()) {
        LOG_FAILED_QUERY(clear);
        return false;
    }
    // By localKey(): rekordbox and the library may write the same path differently (Windows).
    QHash<QString, int> rowOfFile;
    QSqlQuery rows(database);
    if (!rows.exec(QStringLiteral("SELECT id, location FROM ") + kRekordboxLibraryTable)) {
        LOG_FAILED_QUERY(rows);
        return false;
    }
    while (rows.next()) {
        rowOfFile.insert(localKey(rows.value(1).toString()), rows.value(0).toInt());
    }
    QSqlQuery outside(database);
    outside.prepare(QStringLiteral("INSERT INTO ") + kRekordboxLibraryTable +
            QStringLiteral(" (rb_id, artist, title, album, year, genre, location, comment, "
                           "duration, bpm, key, filetype, rating, analyze_path, device) "
                           "VALUES ((SELECT library.id FROM library JOIN track_locations "
                           "ON library.location = track_locations.id "
                           "WHERE track_locations.location = :known), :artist, :title, :album, "
                           ":year, :genre, :location, :comment, :duration, :bpm, :key, "
                           ":filetype, :rating, NULL, '')"));
    QSqlQuery insert(database);
    insert.prepare(QStringLiteral("INSERT INTO ") + kRekordboxPlaylistTracksTable +
            QStringLiteral(" (playlist_id, track_id, position) VALUES (:id, :track, :position)"));
    int position = 0;
    for (const QVariant& value : std::as_const(m_ownTracks)) {
        const QVariantMap track = value.toMap();
        const QString location = track.value(QStringLiteral("location")).toString();
        const QString key = localKey(location);
        int row = rowOfFile.value(key, -1);
        if (row < 0) {
            outside.bindValue(QStringLiteral(":known"), location);
            outside.bindValue(QStringLiteral(":location"), location);
            outside.bindValue(QStringLiteral(":filetype"), QFileInfo(location).suffix().toLower());
            for (const char* pField : {"artist",
                         "title",
                         "album",
                         "year",
                         "genre",
                         "comment",
                         "duration",
                         "bpm",
                         "key",
                         "rating"}) {
                const QString field = QString::fromLatin1(pField);
                outside.bindValue(QLatin1Char(':') + field, track.value(field));
            }
            if (!outside.exec()) {
                LOG_FAILED_QUERY(outside);
                continue;
            }
            row = outside.lastInsertId().toInt();
            rowOfFile.insert(key, row);
        }
        insert.bindValue(QStringLiteral(":id"), playlistId);
        insert.bindValue(QStringLiteral(":track"), row);
        insert.bindValue(QStringLiteral(":position"), ++position);
        if (!insert.exec()) {
            LOG_FAILED_QUERY(insert);
        }
    }
    transaction.commit();
    return true;
}

// The list on the screen after a rescan: the playlist the user opened, as long as it exists
// (its stick may have been pulled), else all tracks of the sticks.
void RekordboxFeature::showCurrentList() {
    // Its rows may have gone with those of the music folders.
    if (!m_userPlaylist.isEmpty() && m_userPlaylist == m_ownPlaylist) {
        fillOwnPlaylist();
    }
    if (!m_userPlaylist.isEmpty()) {
        QSqlQuery query(m_pTrackCollection->database());
        query.prepare("SELECT id FROM " + kRekordboxPlaylistsTable + " WHERE name=:name");
        query.bindValue(":name", m_userPlaylist);
        if (!query.exec() || !query.next()) {
            m_userPlaylist.clear();
        }
    }
    const QString playlist = m_userPlaylist.isEmpty() ? m_devicePlaylist : m_userPlaylist;
    if (m_shown && !playlist.isEmpty()) {
        m_pRekordboxPlaylistModel->setPlaylist(playlist);
        emit showTrackModel(m_pRekordboxPlaylistModel);
    }
}
#endif

void RekordboxFeature::onRekordboxDevicesFound() {
    const QList<TreeItem*> result = m_devicesFuture.result();
    auto foundDevices = std::vector<std::unique_ptr<TreeItem>>(result.cbegin(), result.cend());

    clearLastRightClickedIndex();

    TreeItem* root = m_pSidebarModel->getRootItem();
    QSqlDatabase database = m_pTrackCollection->database();

    if (foundDevices.size() == 0) {
        // No Rekordbox devices found
        ScopedTransaction transaction(database);

        dropTable(database, kRekordboxPlaylistTracksTable);
        dropTable(database, kRekordboxPlaylistsTable);
        dropTable(database, kRekordboxLibraryTable);

        // Create new temporary Rekordbox database tables
        createLibraryTable(database, kRekordboxLibraryTable);
        createPlaylistsTable(database, kRekordboxPlaylistsTable);
        createPlaylistTracksTable(database, kRekordboxPlaylistTracksTable);

        transaction.commit();

        if (root->childRows() > 0) {
            // Devices have since been unmounted
            m_pSidebarModel->removeRows(0, root->childRows());
        }
    } else {
        // From the end: removing one moves those behind it.
        for (int deviceIndex = root->childRows() - 1; deviceIndex >= 0; deviceIndex--) {
            TreeItem* child = root->child(deviceIndex);
            bool removeChild = true;

            for (const auto& pDeviceFound : foundDevices) {
                if (pDeviceFound->getLabel() == child->getLabel()) {
                    removeChild = false;
                    break;
                }
            }

            if (removeChild) {
                // Device has since been unmounted, cleanup DB
                clearDeviceTables(database, child);

                m_pSidebarModel->removeRows(deviceIndex, 1);
            }
        }

        std::vector<std::unique_ptr<TreeItem>> childrenToAdd;

        for (auto&& pDeviceFound : foundDevices) {
            bool addNewChild = true;
            for (int deviceIndex = 0; deviceIndex < root->childRows(); deviceIndex++) {
                TreeItem* child = root->child(deviceIndex);

                if (pDeviceFound->getLabel() == child->getLabel()) {
                    // This device already exists in the TreeModel, don't add or parse is again
                    addNewChild = false;
                }
            }

            if (addNewChild) {
                childrenToAdd.push_back(std::move(pDeviceFound));
            }
        }

        if (!childrenToAdd.empty()) {
            m_pSidebarModel->insertTreeItemRows(std::move(childrenToAdd), 0);
        }
    }

    // calls a slot in the sidebarmodel such that 'isLoading' is removed from the feature title.
    m_title = tr("Rekordbox");
    emit featureLoadingFinished(this);
#ifdef FLXXX3
    // A stick may have been pulled or a music folder removed: refresh the combined list.
    m_plainFolders.clear();
    for (int i = 0; i < root->childRows(); ++i) {
        const QString path = root->child(i)->getLabel();
        if (m_libraryFolders.contains(path) && findRekordboxPdbPath(path).isEmpty()) {
            m_plainFolders << path;
        }
    }
    m_plainFolders.sort(Qt::CaseInsensitive);
    // The rows of the folders may have gone with the tables or with a removed folder.
    m_folderStamp.clear();
    refreshSources();
    // Read the database of every new stick right away (in the background, one after the other),
    // so that the tracks are there without opening anything. After the lists: the worker
    // writes into the same tables.
    parseNextDevice();
#endif
}

void RekordboxFeature::startDeviceParse(TreeItem* pDevice) {
    // Copies of name and path: the worker must not read the sidebar item (the GUI thread
    // changes its data right after this call).
    m_parseDevicePath = pDevice->getData().toList().value(0).toString();
    m_pParseTree = std::make_unique<TreeItem>();
    m_tracksFuture = QtConcurrent::run(parseDeviceDB,
            static_cast<Library*>(parent())->dbConnectionPool(),
            pDevice->getLabel(),
            m_parseDevicePath,
            m_pParseTree.get());
    m_tracksFutureWatcher.setFuture(m_tracksFuture);
}

namespace {
std::unique_ptr<TreeItem> cloneTreeItem(const TreeItem* pItem) {
    auto pCopy = std::make_unique<TreeItem>(pItem->getLabel(), pItem->getData());
    for (const TreeItem* pChild : pItem->children()) {
        pCopy->insertChild(pCopy->childRows(), cloneTreeItem(pChild));
    }
    return pCopy;
}
} // namespace

// GUI thread, after the worker is done: the playlists of the device into the sidebar.
void RekordboxFeature::attachParsedTree() {
    const std::unique_ptr<TreeItem> pTree = std::move(m_pParseTree);
    if (!pTree || pTree->childRows() == 0) {
        return;
    }
    const TreeItem* pRoot = m_pSidebarModel->getRootItem();
    for (int i = 0; i < pRoot->childRows(); ++i) {
        const TreeItem* pDevice = pRoot->child(i);
        if (pDevice->getData().toList().value(0).toString() != m_parseDevicePath) {
            continue;
        }
        std::vector<std::unique_ptr<TreeItem>> rows;
        for (const TreeItem* pChild : pTree->children()) {
            rows.push_back(cloneTreeItem(pChild));
        }
        m_pSidebarModel->insertTreeItemRows(std::move(rows),
                pDevice->childRows(),
                m_pSidebarModel->index(i, 0));
        return;
    }
    // The device was removed in the meantime: its playlists are dropped.
}

void RekordboxFeature::onTracksFound() {
    qDebug() << "onTracksFound";
    attachParsedTree();
    m_pSidebarModel->triggerRepaint();

    QString devicePlaylist;
    try {
        devicePlaylist = m_tracksFuture.result();
    } catch (const std::exception& e) {
        qWarning() << "Failed to load Rekordbox database:" << e.what();
        return;
    }

#ifdef FLXXX3
    // Read in the background after a stick was found, or on request: the list stays the one
    // of all sources (or the open playlist).
    m_silentParse = false;
    if (!devicePlaylist.isEmpty() && !m_devicePlaylists.contains(devicePlaylist)) {
        m_devicePlaylists.append(devicePlaylist);
    }
    refreshSources();
    parseNextDevice();
    return;
#endif
    qDebug() << "Show Rekordbox Device Playlist: " << devicePlaylist;

    m_pRekordboxPlaylistModel->setPlaylist(devicePlaylist);
    emit showTrackModel(m_pRekordboxPlaylistModel);
}

#ifdef FLXXX3
// ---- Waveform previews of the list rows for files of the computer ----
bool RekordboxFeature::hasFolderPreview(const QString& location) {
    QMutexLocker locker(&s_trackCacheMutex);
    return s_previewCache.contains(location);
}

TrackPointer RekordboxFeature::folderPreviewTrack(const QString& location) {
    QMutexLocker locker(&s_trackCacheMutex);
    return s_previewCache.value(location);
}

void RekordboxFeature::forgetOwnPreviews() {
    QSet<QString> fromRekordbox;
    {
        QMutexLocker locker(&s_localMutex);
        for (auto it = s_localTracks.cbegin(); it != s_localTracks.cend(); ++it) {
            if (!it->anlzPath.isEmpty()) {
                fromRekordbox.insert(it.key());
            }
        }
    }
    QMutexLocker locker(&s_trackCacheMutex);
    s_previewCache.removeIf([&fromRekordbox](const auto& entry) {
        return !entry.value() || !fromRekordbox.contains(localKey(entry.key()));
    });
}

void RekordboxFeature::readAnalysisForImport(
        const TrackPointer& pTrack, const QString& anlzPath) {
    if (!pTrack || anlzPath.isEmpty() || !QFileInfo::exists(anlzPath)) {
        return;
    }
    const int timingOffset = rekordboxTimingOffset(pTrack->getLocation());
    QMutexLocker applyLocker(&s_applyMutex);
    t_summaryOnly = true;
    readAnalyzeFiles(pTrack, pTrack->getSampleRate(), timingOffset, anlzPath);
    t_summaryOnly = false;
}

bool RekordboxFeature::prefetchFolderPreview(const QString& location,
        TrackId trackId,
        double durationSeconds,
        UserSettingsPointer pConfig,
        mixxx::DbConnectionPoolPtr pDbConnectionPool,
        std::function<void()> done) {
    if (location.isEmpty()) {
        return true;
    }
    {
        QMutexLocker locker(&s_trackCacheMutex);
        if (s_previewCache.contains(location)) {
            return true;
        }
        if (s_prefetchRunning.contains(location)) {
            return false;
        }
        s_prefetchRunning.insert(location);
    }
    // What rekordbox on this computer knows about the file (taken here, on the GUI thread).
    LocalTrack local;
    bool hasLocal = false;
    {
        QMutexLocker locker(&s_localMutex);
        const auto it = s_localTracks.constFind(localKey(location));
        if (it != s_localTracks.cend() && !it->anlzPath.isEmpty()) {
            local = it.value();
            hasLocal = true;
        }
    }
    const QString ownDb = hasLocal ? ownDbPath() : QString();
    // Phone: the waveform that came from the computer with the sync.
    std::function<QString(const QString&)> lookup;
    {
        QMutexLocker locker(&s_localMutex);
        lookup = s_syncedWaveformLookup;
    }
    const QString synced = lookup ? lookup(location) : QString();
    QtConcurrent::run(prefetchPool(),
            [location, trackId, durationSeconds, pConfig, pDbConnectionPool, local, hasLocal, ownDb, synced, done]() {
                TrackPointer track;
                if (durationSeconds > 0.0) {
                    track = Track::newTemporary(location);
                    track->setAudioProperties(mixxx::audio::ChannelCount(2),
                            mixxx::audio::SampleRate(44100),
                            mixxx::audio::Bitrate(),
                            mixxx::Duration::fromSeconds(durationSeconds));
                    if (!ownDb.isEmpty() && !local.contentId.isEmpty()) {
                        // flxxx3.db keeps the preview of each track of rekordbox (one
                        // connection per worker thread).
                        thread_local std::unique_ptr<mixxx::flxxx3db::Database> t_pDb;
                        thread_local QString t_dbPath;
                        if (!t_pDb || t_dbPath != ownDb) {
                            t_pDb = std::make_unique<mixxx::flxxx3db::Database>();
                            t_dbPath = ownDb;
                            if (!QFileInfo::exists(ownDb) || !t_pDb->open(ownDb)) {
                                t_pDb.reset();
                            }
                        }
                        const qint64 id = t_pDb ? t_pDb->trackIdForSource(
                                                          QStringLiteral("rekordbox"),
                                                          local.contentId)
                                                : 0;
                        const QByteArray data = id > 0
                                ? t_pDb->waveform(id, QStringLiteral("summary"))
                                : QByteArray();
                        if (!data.isEmpty()) {
                            track->setWaveformSummary(WaveformPointer(new Waveform(data)));
                        }
                    }
                    if (hasLocal && !track->getWaveformSummary() &&
                            QFileInfo::exists(local.anlzPath)) {
                        QMutexLocker applyLocker(&s_applyMutex);
                        t_summaryOnly = true;
                        applyRekordboxTrackData(
                                track, location, local.anlzPath, local.keyText, local.color);
                        t_summaryOnly = false;
                    }
                    if (!synced.isEmpty() && QFileInfo::exists(synced + QStringLiteral(".EXT"))) {
                        QMutexLocker applyLocker(&s_applyMutex);
                        t_summaryOnly = true;
                        t_waveformOnly = true;
                        if (!applyOwnSyncedWaveform(track, synced + QStringLiteral(".EXT"), 0.0)) {
                            readAnalyzeFiles(track,
                                    track->getSampleRate(),
                                    0.0,
                                    synced + QStringLiteral(".NDT"));
                        }
                        t_summaryOnly = false;
                        t_waveformOnly = false;
                    }
                    if (!track->getWaveformSummary() && trackId.isValid() && pConfig &&
                            pDbConnectionPool) {
                        // The own analysis of FLXXX3 (stored with the library).
                        mixxx::DbConnectionPooler pooler(pDbConnectionPool);
                        AnalysisDao analysisDao(pConfig);
                        analysisDao.initialize(mixxx::DbConnectionPooled(pDbConnectionPool));
                        const QList<AnalysisDao::AnalysisInfo> analyses =
                                analysisDao.getAnalysesForTrackByType(
                                        trackId, AnalysisDao::AnalysisType::TYPE_WAVESUMMARY);
                        if (!analyses.isEmpty()) {
                            WaveformPointer pSummary(
                                    WaveformFactory::loadWaveformFromAnalysis(analyses.first()));
                            if (pSummary) {
                                track->setWaveformSummary(pSummary);
                            }
                        }
                    }
                    if (track->getWaveformSummary()) {
                        // The track lives on the GUI thread from now on (QML uses it there).
                        track->moveToThread(QCoreApplication::instance()->thread());
                    } else {
                        track.reset();
                    }
                }
                {
                    // Also without a preview: remembered as done, otherwise the rows ask again
                    // after every signal.
                    QMutexLocker locker(&s_trackCacheMutex);
                    if (s_previewCache.size() >= 500) {
                        s_previewCache.erase(s_previewCache.begin());
                    }
                    s_previewCache.insert(location, track);
                    s_prefetchRunning.remove(location);
                }
                if (done) {
                    QMetaObject::invokeMethod(QCoreApplication::instance(), done, Qt::QueuedConnection);
                }
            });
    return false;
}
#endif
#ifdef BUILD_TESTING
// FLXXX3 (AI disclaimer: written by an AI agent, Claude): entry points for
// src/test/rekordboxfeature_test.cpp into the functions of this file.
namespace mixxx::rekordboxtest {

QString findPdbPath(const QString& devicePath) {
    return findRekordboxPdbPath(devicePath);
}

void createTables(QSqlDatabase& database) {
    createLibraryTable(database, kRekordboxLibraryTable);
    createPlaylistsTable(database, kRekordboxPlaylistsTable);
    createPlaylistTracksTable(database, kRekordboxPlaylistTracksTable);
}

QString parseDevice(mixxx::DbConnectionPoolPtr dbConnectionPool,
        const QString& device,
        const QString& devicePath,
        TreeItem* pDeviceItem) {
    return parseDeviceDB(std::move(dbConnectionPool), device, devicePath, pDeviceItem);
}

void readAnalysis(const TrackPointer& track,
        mixxx::audio::SampleRate sampleRate,
        const QString& anlzPath) {
    readAnalyzeFiles(track, sampleRate, 0, anlzPath);
}

} // namespace mixxx::rekordboxtest
#endif
