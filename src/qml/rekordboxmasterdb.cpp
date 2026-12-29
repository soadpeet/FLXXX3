#include "qml/rekordboxmasterdb.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <algorithm>
#include <functional>
#include <tuple>

// SQLite3 Multiple Ciphers (lib/sqlite3mc) behind its dispatch table: sqlite3_* here are
// calls into that SQLite, not into the one of Mixxx.
#include "sqlite3mc_amalgamation.h"
#include "util/logger.h"

#ifdef _WIN32
// clang-format off
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
// clang-format on
#endif

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace mixxx {
namespace qml {

namespace {
const Logger kLogger("RekordboxMasterDb");

// The key of master.db is the same in every rekordbox 6/7 installation (publicly known, see
// the pyrekordbox project). SQLCipher 4 with its default settings.
const char kKeyPragma[] =
        "PRAGMA cipher='sqlcipher'; PRAGMA legacy=4; PRAGMA key='402fd482c38817c35ffa8ffb8c7d93143b749e7d315df7a81732a1ff43608497';";

constexpr int kKeepBackups = 20;

QString nowText() {
    return QDateTime::currentDateTimeUtc().toString(
            QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz +00:00"));
}

class Statement;

class Database {
  public:
    ~Database() {
        if (m_pDb) {
            sqlite3_close(m_pDb);
        }
    }
    bool open(const QString& path, QString* pError) {
        const QByteArray file = QDir::toNativeSeparators(path).toUtf8();
        if (sqlite3_open_v2(file.constData(), &m_pDb, SQLITE_OPEN_READWRITE, nullptr) !=
                SQLITE_OK) {
            *pError = QStringLiteral("master.db cannot be opened: ") + error();
            return false;
        }
        sqlite3_busy_timeout(m_pDb, 5000);
        if (!exec(kKeyPragma, pError)) {
            return false;
        }
        // The key is checked by the first read.
        if (!exec("SELECT count(*) FROM sqlite_master;", pError)) {
            *pError = QStringLiteral("master.db cannot be read (key or format): ") + *pError;
            return false;
        }
        return true;
    }
    bool exec(const char* sql, QString* pError) {
        char* pMessage = nullptr;
        if (sqlite3_exec(m_pDb, sql, nullptr, nullptr, &pMessage) != SQLITE_OK) {
            *pError = pMessage ? QString::fromUtf8(pMessage) : error();
            sqlite3_free(pMessage);
            return false;
        }
        return true;
    }
    QString error() const {
        return m_pDb ? QString::fromUtf8(sqlite3_errmsg(m_pDb)) : QStringLiteral("no database");
    }
    sqlite3* handle() const {
        return m_pDb;
    }

  private:
    sqlite3* m_pDb = nullptr;
};

class Statement {
  public:
    Statement(Database& db, const char* sql)
            : m_db(db) {
        if (sqlite3_prepare_v2(db.handle(), sql, -1, &m_pStmt, nullptr) != SQLITE_OK) {
            m_error = db.error();
            kLogger.warning() << "SQL error" << m_error << sql;
        }
    }
    ~Statement() {
        sqlite3_finalize(m_pStmt);
    }
    bool ok() const {
        return m_pStmt != nullptr;
    }
    QString error() const {
        return m_error.isEmpty() ? m_db.error() : m_error;
    }
    Statement& text(int index, const QString& value) {
        const QByteArray utf8 = value.toUtf8();
        sqlite3_bind_text(m_pStmt, index, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
        return *this;
    }
    Statement& integer(int index, qint64 value) {
        sqlite3_bind_int64(m_pStmt, index, value);
        return *this;
    }
    Statement& null(int index) {
        sqlite3_bind_null(m_pStmt, index);
        return *this;
    }
    /// The next row (false: no more rows or an error).
    bool next() {
        return m_pStmt && sqlite3_step(m_pStmt) == SQLITE_ROW;
    }
    /// Runs a statement without rows; then it can be bound again.
    bool run() {
        if (!m_pStmt) {
            return false;
        }
        const int rc = sqlite3_step(m_pStmt);
        if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
            m_error = m_db.error();
            sqlite3_reset(m_pStmt);
            return false;
        }
        sqlite3_reset(m_pStmt);
        sqlite3_clear_bindings(m_pStmt);
        return true;
    }
    void reset() {
        sqlite3_reset(m_pStmt);
        sqlite3_clear_bindings(m_pStmt);
    }
    QString textAt(int column) const {
        const auto* pText = sqlite3_column_text(m_pStmt, column);
        return pText ? QString::fromUtf8(reinterpret_cast<const char*>(pText),
                               sqlite3_column_bytes(m_pStmt, column))
                     : QString();
    }
    qint64 integerAt(int column) const {
        return sqlite3_column_int64(m_pStmt, column);
    }
    bool isNull(int column) const {
        return sqlite3_column_type(m_pStmt, column) == SQLITE_NULL;
    }
    /// The current row as an object (column names as keys, numbers stay numbers).
    QJsonObject rowObject() const {
        QJsonObject row;
        const int count = sqlite3_column_count(m_pStmt);
        for (int i = 0; i < count; ++i) {
            const QString name = QString::fromUtf8(sqlite3_column_name(m_pStmt, i));
            switch (sqlite3_column_type(m_pStmt, i)) {
            case SQLITE_INTEGER:
                row.insert(name, static_cast<double>(sqlite3_column_int64(m_pStmt, i)));
                break;
            case SQLITE_FLOAT:
                row.insert(name, sqlite3_column_double(m_pStmt, i));
                break;
            case SQLITE_NULL:
                break;
            default:
                row.insert(name, textAt(i));
                break;
            }
        }
        return row;
    }

  private:
    Database& m_db;
    sqlite3_stmt* m_pStmt = nullptr;
    QString m_error;
};

// Copies master.db (with -wal and -shm) into `dir`; false if a file could not be copied.
bool copyDatabase(const QString& dbPath, const QString& dir, QString* pError) {
    QDir().mkpath(dir);
    const QString name = QFileInfo(dbPath).fileName();
    for (const QString& suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
        const QString from = dbPath + suffix;
        const QString to = QDir(dir).filePath(name + suffix);
        QFile::remove(to);
        if (!QFileInfo::exists(from)) {
            continue;
        }
        if (!QFile::copy(from, to) || QFileInfo(to).size() != QFileInfo(from).size()) {
            *pError = QStringLiteral("Cannot copy ") + from + QStringLiteral(" to ") + to;
            return false;
        }
    }
    return true;
}

bool backupDatabase(const QString& dbPath, QString* pError) {
    QDir root(RekordboxMasterDb::backupRoot());
    const QString name = QStringLiteral("auto-") +
            QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    const QString dir = root.filePath(name);
    if (!copyDatabase(dbPath, dir, pError)) {
        return false;
    }
    const QString playlistsXml =
            QFileInfo(dbPath).dir().filePath(QStringLiteral("masterPlaylists6.xml"));
    if (QFileInfo::exists(playlistsXml)) {
        QFile::copy(playlistsXml, QDir(dir).filePath(QStringLiteral("masterPlaylists6.xml")));
    }
    // Only the automatic backups are cleaned up (the newest stay).
    QStringList autos = root.entryList({QStringLiteral("auto-*")}, QDir::Dirs, QDir::Name);
    while (autos.size() > kKeepBackups) {
        QDir(root.filePath(autos.takeFirst())).removeRecursively();
    }
    kLogger.info() << "rekordbox library backed up to" << dir;
    return true;
}

// rekordbox keeps a list of its playlists in masterPlaylists6.xml next to master.db (ids in
// hex, the top level is "0"). It is kept in step: new playlists in, deleted ones out, the time
// of changed ones.
struct PlaylistXmlNode {
    QXmlStreamAttributes attributes;
};

void updatePlaylistsXml(const QString& dbPath,
        const QHash<QString, QPair<QString, int>>& created, // id -> (parent, attribute)
        const QSet<QString>& deleted,
        const QSet<QString>& touched,
        const QHash<QString, QString>& moved) { // id -> new parent
    const QString path = QFileInfo(dbPath).dir().filePath(QStringLiteral("masterPlaylists6.xml"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return; // rekordbox works without it
    }
    const QByteArray original = file.readAll();
    file.close();
    auto hex = [](const QString& id) {
        if (id.isEmpty() || id == QLatin1String("root")) {
            return QStringLiteral("0");
        }
        return QString::number(id.toULongLong(), 16).toUpper();
    };
    QSet<QString> deletedHex;
    for (const QString& id : deleted) {
        deletedHex.insert(hex(id));
    }
    QSet<QString> touchedHex;
    for (const QString& id : touched) {
        touchedHex.insert(hex(id));
    }
    QHash<QString, QString> movedHex;
    for (auto it = moved.constBegin(); it != moved.constEnd(); ++it) {
        movedHex.insert(hex(it.key()), hex(it.value()));
        touchedHex.insert(hex(it.key()));
    }
    const QString now = QString::number(QDateTime::currentMSecsSinceEpoch());

    QXmlStreamReader reader(original);
    QByteArray out;
    QXmlStreamWriter writer(&out);
    writer.setAutoFormatting(true);
    writer.setAutoFormattingIndent(4);
    writer.writeStartDocument();
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QXmlStreamAttributes a = reader.attributes();
            if (reader.name() == QLatin1String("NODE")) {
                const QString id = a.value(QLatin1String("Id")).toString();
                if (deletedHex.contains(id)) {
                    reader.skipCurrentElement();
                    continue;
                }
                writer.writeStartElement(QStringLiteral("NODE"));
                for (const QXmlStreamAttribute& attribute : a) {
                    if (attribute.name() == QLatin1String("Timestamp") &&
                            touchedHex.contains(id)) {
                        writer.writeAttribute(QStringLiteral("Timestamp"), now);
                    } else if (attribute.name() == QLatin1String("ParentId") &&
                            movedHex.contains(id)) {
                        writer.writeAttribute(QStringLiteral("ParentId"), movedHex.value(id));
                    } else {
                        writer.writeAttribute(attribute.name().toString(),
                                attribute.value().toString());
                    }
                }
                continue;
            }
            writer.writeStartElement(reader.name().toString());
            writer.writeAttributes(a);
        } else if (token == QXmlStreamReader::EndElement) {
            if (reader.name() == QLatin1String("PLAYLISTS")) {
                for (auto it = created.constBegin(); it != created.constEnd(); ++it) {
                    writer.writeStartElement(QStringLiteral("NODE"));
                    writer.writeAttribute(QStringLiteral("Id"), hex(it.key()));
                    writer.writeAttribute(QStringLiteral("ParentId"), hex(it.value().first));
                    writer.writeAttribute(
                            QStringLiteral("Attribute"), QString::number(it.value().second));
                    writer.writeAttribute(QStringLiteral("Timestamp"), now);
                    writer.writeAttribute(QStringLiteral("Lib_Type"), QStringLiteral("0"));
                    writer.writeAttribute(QStringLiteral("CheckType"), QStringLiteral("0"));
                    writer.writeEndElement();
                }
            }
            writer.writeEndElement();
        }
    }
    writer.writeEndDocument();
    if (reader.hasError()) {
        kLogger.warning() << "masterPlaylists6.xml not changed:" << reader.errorString();
        return;
    }
    QSaveFile save(path);
    if (save.open(QIODevice::WriteOnly)) {
        save.write(out);
        save.commit();
    }
}
} // namespace

QString RekordboxMasterDb::defaultPath() {
    QString appData = qEnvironmentVariable("APPDATA");
    if (appData.isEmpty()) {
        appData = QDir::home().filePath(QStringLiteral("AppData/Roaming"));
    }
    return QDir::fromNativeSeparators(
            QDir(appData).filePath(QStringLiteral("Pioneer/rekordbox/master.db")));
}

QString RekordboxMasterDb::backupRoot() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
            .filePath(QStringLiteral("FLXXX3-Backups"));
}

bool RekordboxMasterDb::rekordboxRunning() {
#ifdef _WIN32
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return true; // unknown: better not write
    }
    PROCESSENTRY32W entry;
    entry.dwSize = sizeof(entry);
    bool running = false;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, L"rekordbox.exe") == 0) {
                running = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return running;
#else
    return false;
#endif
}

qint64 RekordboxMasterDb::changeStamp(const QString& dbPath) {
    // Time and size of both files count. (Not the larger of the two values: the one of an
    // older master.db could be larger, and what rekordbox had written to the -wal since then
    // was never read.)
    quint64 stamp = 0;
    for (const QString& suffix : {QString(), QStringLiteral("-wal")}) {
        const QFileInfo info(dbPath + suffix);
        stamp *= 1000003;
        if (info.exists()) {
            stamp += static_cast<quint64>(info.lastModified().toMSecsSinceEpoch() ^ info.size());
        }
    }
    return static_cast<qint64>(stamp);
}

QJsonObject RekordboxMasterDb::readLibrary(const QString& dbPath, QString* pError) {
    if (!QFileInfo::exists(dbPath)) {
        *pError = QStringLiteral("master.db not found: ") + dbPath;
        return {};
    }
    // A copy: rekordbox may be running and writing.
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                .filePath(QStringLiteral("flxxx3-rekordbox-read"));
    if (!copyDatabase(dbPath, dir, pError)) {
        return {};
    }
    const QString copy = QDir(dir).filePath(QFileInfo(dbPath).fileName());
    QJsonObject library;
    {
        Database db;
        if (!db.open(copy, pError)) {
            return {};
        }
        QJsonArray tracks;
        QSet<QString> trackIds;
        QHash<QString, QJsonObject> analysis;
        // The analysis files of rekordbox: <folder of master.db>/share/PIONEER/USBANLZ/...
        const QString shareDir = QFileInfo(dbPath).dir().filePath(QStringLiteral("share"));
        Statement tracksQuery(db,
                "SELECT c.ID, c.Title, a.Name, al.Name, g.Name, c.Length, c.BPM, k.ScaleName, "
                "c.Rating, c.Commnt, c.FolderPath, c.FileNameL, c.AnalysisDataPath, c.ColorID, "
                "c.updated_at "
                "FROM djmdContent c "
                "LEFT JOIN djmdArtist a ON a.ID = c.ArtistID "
                "LEFT JOIN djmdAlbum al ON al.ID = c.AlbumID "
                "LEFT JOIN djmdGenre g ON g.ID = c.GenreID "
                "LEFT JOIN djmdKey k ON k.ID = c.KeyID "
                "WHERE c.rb_local_deleted = 0 ORDER BY c.ID");
        if (!tracksQuery.ok()) {
            *pError = tracksQuery.error();
            return {};
        }
        while (tracksQuery.next()) {
            QJsonObject track;
            const QString id = tracksQuery.textAt(0);
            const QString path = tracksQuery.textAt(10);
            QString file = tracksQuery.textAt(11);
            if (file.isEmpty()) {
                file = QFileInfo(path).fileName();
            }
            track.insert(QStringLiteral("id"), id);
            track.insert(QStringLiteral("title"), tracksQuery.textAt(1));
            track.insert(QStringLiteral("artist"), tracksQuery.textAt(2));
            track.insert(QStringLiteral("album"), tracksQuery.textAt(3));
            track.insert(QStringLiteral("genre"), tracksQuery.textAt(4));
            track.insert(QStringLiteral("duration"), tracksQuery.integerAt(5));
            track.insert(QStringLiteral("bpm"), tracksQuery.integerAt(6) / 100.0);
            track.insert(QStringLiteral("key"), tracksQuery.textAt(7));
            track.insert(QStringLiteral("rating"),
                    static_cast<int>(std::clamp<qint64>(tracksQuery.integerAt(8), 0, 5)));
            track.insert(QStringLiteral("comment"), tracksQuery.textAt(9));
            track.insert(QStringLiteral("path"), path);
            track.insert(QStringLiteral("file"), file);
            tracks.append(track);
            trackIds.insert(id);
            // For the import of beat grid, waveform and cues when a track is loaded (not
            // part of the library that goes to the phone).
            QJsonObject info;
            const QString anlz = tracksQuery.textAt(12);
            if (!anlz.isEmpty()) {
                info.insert(QStringLiteral("anlz"), shareDir + anlz);
            }
            info.insert(QStringLiteral("color"), tracksQuery.integerAt(13));
            info.insert(QStringLiteral("stamp"), tracksQuery.textAt(14));
            analysis.insert(id, info);
        }

        // The cues of each track (memory cues, hot cues, loops).
        Statement cuesQuery(db,
                "SELECT ContentID, Kind, InMsec, OutMsec, Comment, updated_at, "
                "ColorTableIndex FROM djmdCue WHERE rb_local_deleted = 0 "
                "ORDER BY ContentID, InMsec");
        while (cuesQuery.next()) {
            const QString content = cuesQuery.textAt(0);
            if (!analysis.contains(content)) {
                continue;
            }
            QJsonObject info = analysis.value(content);
            QJsonArray cues = info.value(QStringLiteral("cues")).toArray();
            cues.append(QJsonArray{cuesQuery.integerAt(1),
                    cuesQuery.integerAt(2),
                    cuesQuery.integerAt(3),
                    cuesQuery.textAt(4),
                    cuesQuery.integerAt(1) > 0 ? cuesQuery.integerAt(6) : 0});
            info.insert(QStringLiteral("cues"), cues);
            // Any change of a cue changes the stamp of the track.
            info.insert(QStringLiteral("stamp"),
                    info.value(QStringLiteral("stamp")).toString() + QLatin1Char('|') +
                            cuesQuery.textAt(5));
            analysis.insert(content, info);
        }

        // Playlist -> its tracks (in order).
        QHash<QString, QJsonArray> songs;
        Statement songsQuery(db,
                "SELECT PlaylistID, ContentID FROM djmdSongPlaylist "
                "WHERE rb_local_deleted = 0 ORDER BY PlaylistID, TrackNo");
        while (songsQuery.next()) {
            const QString content = songsQuery.textAt(1);
            if (trackIds.contains(content)) {
                songs[songsQuery.textAt(0)].append(content);
            }
        }

        // The tree (normal playlists and folders; intelligent playlists are left out).
        struct Entry {
            QString id;
            QString name;
            bool folder;
        };
        QHash<QString, QList<Entry>> childrenOf;
        Statement playlistsQuery(db,
                "SELECT ID, Name, Attribute, ParentID FROM djmdPlaylist "
                "WHERE rb_local_deleted = 0 AND Attribute IN (0, 1) ORDER BY Seq, Name");
        while (playlistsQuery.next()) {
            childrenOf[playlistsQuery.textAt(3)].append(Entry{playlistsQuery.textAt(0),
                    playlistsQuery.textAt(1),
                    playlistsQuery.integerAt(2) == 1});
        }
        std::function<QJsonArray(const QString&, int)> build = [&](const QString& parent,
                                                                     int depth) {
            QJsonArray nodes;
            if (depth > 32) {
                return nodes;
            }
            for (const Entry& entry : childrenOf.value(parent)) {
                QJsonObject node;
                node.insert(QStringLiteral("id"), entry.id);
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
        library.insert(QStringLiteral("tracks"), tracks);
        library.insert(QStringLiteral("playlists"), build(QStringLiteral("root"), 0));
        library.insert(QStringLiteral("source"), QStringLiteral("masterdb"));
        QJsonObject analysisObject;
        for (auto it = analysis.cbegin(); it != analysis.cend(); ++it) {
            analysisObject.insert(it.key(), it.value());
        }
        library.insert(QStringLiteral("analysis"), analysisObject);
        library.insert(QStringLiteral("editable"), true);
    }
    // The copy is not needed any more.
    QDir(dir).removeRecursively();
    return library;
}

QJsonObject RekordboxMasterDb::readForImport(const QString& dbPath, QString* pError) {
    if (!QFileInfo::exists(dbPath)) {
        *pError = QStringLiteral("master.db not found: ") + dbPath;
        return {};
    }
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                .filePath(QStringLiteral("flxxx3-rekordbox-import"));
    if (!copyDatabase(dbPath, dir, pError)) {
        return {};
    }
    const QString copy = QDir(dir).filePath(QFileInfo(dbPath).fileName());
    QJsonObject result;
    {
        Database db;
        if (!db.open(copy, pError)) {
            return {};
        }
        const auto rows = [&](const char* sql, const QString& key) {
            QJsonArray array;
            Statement query(db, sql);
            if (!query.ok()) {
                *pError = key + QStringLiteral(": ") + query.error();
                return false;
            }
            while (query.next()) {
                array.append(query.rowObject());
            }
            result.insert(key, array);
            return true;
        };
        const bool ok =
                rows("SELECT c.ID, c.UUID, c.Title, a.Name AS Artist, al.Name AS Album, "
                     "g.Name AS Genre, l.Name AS Label, r.Name AS Remixer, "
                     "cp.Name AS Composer, c.ReleaseYear, c.BPM, k.ScaleName AS KeyText, "
                     "c.Length, c.Rating, c.Commnt, c.ColorID, col.ColorCode, c.BitRate, c.SampleRate, "
                     "c.FileSize, c.FolderPath, c.FileNameL, c.StockDate, c.DateCreated, c.created_at, "
                     "c.DJPlayCount, c.AnalysisDataPath, c.updated_at "
                     "FROM djmdContent c "
                     "LEFT JOIN djmdArtist a ON a.ID = c.ArtistID "
                     "LEFT JOIN djmdAlbum al ON al.ID = c.AlbumID "
                     "LEFT JOIN djmdGenre g ON g.ID = c.GenreID "
                     "LEFT JOIN djmdLabel l ON l.ID = c.LabelID "
                     "LEFT JOIN djmdArtist r ON r.ID = c.RemixerID "
                     "LEFT JOIN djmdArtist cp ON cp.ID = c.ComposerID "
                     "LEFT JOIN djmdKey k ON k.ID = c.KeyID "
                     "LEFT JOIN djmdColor col ON col.ID = c.ColorID "
                     "WHERE c.rb_local_deleted = 0 ORDER BY c.ID",
                        QStringLiteral("tracks")) &&
                rows("SELECT ContentID, Kind, InMsec, OutMsec, Comment, Color, "
                     "ColorTableIndex, updated_at FROM djmdCue WHERE rb_local_deleted = 0 "
                     "ORDER BY ContentID, InMsec",
                        QStringLiteral("cues")) &&
                rows("SELECT ID, Seq, Name, Attribute, ParentID, SmartList FROM djmdPlaylist "
                     "WHERE rb_local_deleted = 0 ORDER BY ParentID, Seq",
                        QStringLiteral("playlists")) &&
                rows("SELECT PlaylistID, ContentID, TrackNo FROM djmdSongPlaylist "
                     "WHERE rb_local_deleted = 0 ORDER BY PlaylistID, TrackNo",
                        QStringLiteral("playlistTracks")) &&
                rows("SELECT ID, Seq, Name, Attribute, ParentID FROM djmdMyTag "
                     "WHERE rb_local_deleted = 0 ORDER BY ParentID, Seq",
                        QStringLiteral("myTags")) &&
                rows("SELECT MyTagID, ContentID FROM djmdSongMyTag "
                     "WHERE rb_local_deleted = 0",
                        QStringLiteral("songMyTags")) &&
                rows("SELECT ID, Seq, Name, Attribute, ParentID, DateCreated FROM djmdHistory "
                     "WHERE rb_local_deleted = 0 ORDER BY DateCreated, Seq",
                        QStringLiteral("histories")) &&
                rows("SELECT HistoryID, ContentID, TrackNo FROM djmdSongHistory "
                     "WHERE rb_local_deleted = 0 ORDER BY HistoryID, TrackNo",
                        QStringLiteral("historyTracks"));
        if (!ok) {
            QDir(dir).removeRecursively();
            return {};
        }
        // The analysis files: <folder of master.db>/share/PIONEER/USBANLZ/...
        const QString shareDir = QFileInfo(dbPath).dir().filePath(QStringLiteral("share"));
        QJsonArray tracks = result.value(QStringLiteral("tracks")).toArray();
        for (int i = 0; i < tracks.size(); ++i) {
            QJsonObject track = tracks.at(i).toObject();
            const QString anlz = track.value(QStringLiteral("AnalysisDataPath")).toString();
            if (!anlz.isEmpty()) {
                track.insert(QStringLiteral("anlz"), shareDir + anlz);
            }
            tracks.replace(i, track);
        }
        result.insert(QStringLiteral("tracks"), tracks);
    }
    QDir(dir).removeRecursively();
    return result;
}

bool RekordboxMasterDb::applyChanges(const QString& dbPath,
        const QJsonArray& changes,
        bool makeBackup,
        QHash<QString, QString>* pNewIds,
        QString* pError) {
    if (changes.isEmpty()) {
        return true;
    }
    // rekordbox only has its own master.db open (a copy for a test can be written).
    const bool ownDb = QFileInfo(dbPath).absoluteFilePath().compare(
                               QFileInfo(defaultPath()).absoluteFilePath(), Qt::CaseInsensitive) == 0;
    if (ownDb && rekordboxRunning()) {
        *pError = QStringLiteral("rekordbox is running");
        return false;
    }
    if (!QFileInfo::exists(dbPath)) {
        *pError = QStringLiteral("master.db not found: ") + dbPath;
        return false;
    }
    if (makeBackup && !backupDatabase(dbPath, pError)) {
        return false;
    }
    QHash<QString, QPair<QString, int>> createdXml;
    QSet<QString> deletedXml;
    QSet<QString> touchedXml;
    QHash<QString, QString> movedXml;
    {
        Database db;
        if (!db.open(dbPath, pError)) {
            return false;
        }
        if (!db.exec("BEGIN IMMEDIATE;", pError)) {
            return false;
        }
        auto fail = [&](const QString& error) {
            *pError = error;
            QString ignored;
            db.exec("ROLLBACK;", &ignored);
            kLogger.warning() << "rekordbox library not changed:" << error;
            return false;
        };

        qint64 usn = 0;
        {
            Statement query(db,
                    "SELECT int_1 FROM agentRegistry WHERE registry_id = 'localUpdateCount'");
            if (!query.next()) {
                return fail(QStringLiteral("master.db: no update count"));
            }
            usn = query.integerAt(0);
        }
        const QString now = nowText();
        auto realId = [&](const QString& id) {
            return pNewIds->value(id, id);
        };
        // Attribute of an active playlist (-1: none).
        auto attributeOf = [&](const QString& id) -> int {
            Statement query(db,
                    "SELECT Attribute FROM djmdPlaylist WHERE ID = ? AND rb_local_deleted = 0");
            query.text(1, id);
            return query.next() ? static_cast<int>(query.integerAt(0)) : -1;
        };
        int applied = 0;
        // The tables that refer to a track (ContentID), for deleting tracks.
        QStringList contentTables;
        bool contentTablesRead = false;
        auto readContentTables = [&]() {
            contentTablesRead = true;
            QStringList tables;
            {
                Statement query(db, "SELECT name FROM sqlite_master WHERE type = 'table'");
                while (query.next()) {
                    tables.append(query.textAt(0));
                }
            }
            for (const QString& table : std::as_const(tables)) {
                if (table == QLatin1String("djmdSongPlaylist") ||
                        table == QLatin1String("djmdContent")) {
                    continue;
                }
                const QByteArray sql = "PRAGMA table_info(\"" + table.toUtf8() + "\")";
                Statement info(db, sql.constData());
                while (info.next()) {
                    if (info.textAt(1) == QLatin1String("ContentID")) {
                        contentTables.append(table);
                        break;
                    }
                }
            }
        };

        for (const QJsonValue& value : changes) {
            const QJsonObject change = value.toObject();
            const QString op = change.value(QStringLiteral("op")).toString();
            const QString playlist = realId(change.value(QStringLiteral("playlist")).toString());
            if (op == QLatin1String("add")) {
                const QString track = change.value(QStringLiteral("track")).toString();
                if (attributeOf(playlist) != 0) {
                    continue;
                }
                {
                    Statement query(db,
                            "SELECT 1 FROM djmdContent WHERE ID = ? AND rb_local_deleted = 0");
                    query.text(1, track);
                    if (!query.next()) {
                        continue;
                    }
                }
                {
                    Statement query(db,
                            "SELECT 1 FROM djmdSongPlaylist WHERE PlaylistID = ? AND "
                            "ContentID = ? AND rb_local_deleted = 0");
                    query.text(1, playlist).text(2, track);
                    if (query.next()) {
                        continue; // already in it
                    }
                }
                qint64 trackNo = 1;
                {
                    Statement query(db,
                            "SELECT COALESCE(MAX(TrackNo), 0) + 1 FROM djmdSongPlaylist "
                            "WHERE PlaylistID = ? AND rb_local_deleted = 0");
                    query.text(1, playlist);
                    if (query.next()) {
                        trackNo = query.integerAt(0);
                    }
                }
                Statement insert(db,
                        "INSERT INTO djmdSongPlaylist (ID, PlaylistID, ContentID, TrackNo, UUID, "
                        "rb_data_status, rb_local_data_status, rb_local_deleted, "
                        "rb_local_synced, usn, rb_local_usn, created_at, updated_at) "
                        "VALUES (?, ?, ?, ?, ?, 0, 0, 0, 0, NULL, ?, ?, ?)");
                insert.text(1, QUuid::createUuid().toString(QUuid::WithoutBraces))
                        .text(2, playlist)
                        .text(3, track)
                        .integer(4, trackNo)
                        .text(5, QUuid::createUuid().toString(QUuid::WithoutBraces))
                        .integer(6, ++usn)
                        .text(7, now)
                        .text(8, now);
                if (!insert.run()) {
                    return fail(insert.error());
                }
                touchedXml.insert(playlist);
                ++applied;
            } else if (op == QLatin1String("remove")) {
                const QString track = change.value(QStringLiteral("track")).toString();
                QList<QPair<QString, qint64>> rows;
                {
                    Statement query(db,
                            "SELECT ID, TrackNo FROM djmdSongPlaylist WHERE PlaylistID = ? AND "
                            "ContentID = ? AND rb_local_deleted = 0 ORDER BY TrackNo DESC");
                    query.text(1, playlist).text(2, track);
                    while (query.next()) {
                        rows.append({query.textAt(0), query.integerAt(1)});
                    }
                }
                if (rows.isEmpty()) {
                    continue;
                }
                const qint64 removeUsn = ++usn;
                const qint64 moveUsn = ++usn;
                Q_UNUSED(removeUsn);
                Statement remove(db, "DELETE FROM djmdSongPlaylist WHERE ID = ?");
                Statement move(db,
                        "UPDATE djmdSongPlaylist SET TrackNo = TrackNo - 1, updated_at = ?, "
                        "rb_local_usn = ? WHERE PlaylistID = ? AND TrackNo > ? AND "
                        "rb_local_deleted = 0");
                for (const auto& row : std::as_const(rows)) {
                    remove.text(1, row.first);
                    if (!remove.run()) {
                        return fail(remove.error());
                    }
                    move.text(1, now).integer(2, moveUsn).text(3, playlist).integer(4, row.second);
                    if (!move.run()) {
                        return fail(move.error());
                    }
                }
                touchedXml.insert(playlist);
                ++applied;
            } else if (op == QLatin1String("moveTrack")) {
                struct Entry {
                    QString id;
                    QString track;
                    qint64 trackNo = 0;
                };
                QList<Entry> entries;
                {
                    Statement query(db,
                            "SELECT ID, ContentID, TrackNo FROM djmdSongPlaylist WHERE "
                            "PlaylistID = ? AND rb_local_deleted = 0 ORDER BY TrackNo");
                    query.text(1, playlist);
                    while (query.next()) {
                        entries.append({query.textAt(0), query.textAt(1), query.integerAt(2)});
                    }
                }
                // The nth entry of a track, as QmlPcSyncProxy counts them.
                const auto indexOf = [&entries](const QString& track, int nth) {
                    int last = -1;
                    for (int i = 0; i < entries.size(); ++i) {
                        if (entries.at(i).track == track) {
                            last = i;
                            if (nth-- <= 0) {
                                break;
                            }
                        }
                    }
                    return last;
                };
                const int from = indexOf(change.value(QStringLiteral("track")).toString(),
                        change.value(QStringLiteral("nth")).toInt());
                // Before a track rekordbox does not know: the next one it knows.
                const bool other = change.contains(QStringLiteral("rbBefore"));
                const QString before = change.value(other ? QStringLiteral("rbBefore")
                                                          : QStringLiteral("before"))
                                               .toString();
                int to = before.isEmpty() ? -1
                                          : indexOf(before,
                                                    change.value(other ? QStringLiteral("rbBeforeNth")
                                                                       : QStringLiteral("beforeNth"))
                                                            .toInt());
                if (to < 0) {
                    to = static_cast<int>(entries.size());
                }
                if (attributeOf(playlist) != 0 || from < 0 || to == from || to == from + 1) {
                    continue;
                }
                entries.move(from, to > from ? to - 1 : to);
                const qint64 moveUsn = ++usn;
                Statement move(db,
                        "UPDATE djmdSongPlaylist SET TrackNo = ?, updated_at = ?, "
                        "rb_local_usn = ? WHERE ID = ?");
                for (int i = 0; i < entries.size(); ++i) {
                    if (entries.at(i).trackNo == i + 1) {
                        continue;
                    }
                    move.integer(1, i + 1).text(2, now).integer(3, moveUsn).text(4, entries.at(i).id);
                    if (!move.run()) {
                        return fail(move.error());
                    }
                }
                touchedXml.insert(playlist);
                ++applied;
            } else if (op == QLatin1String("moveFile")) {
                // The analysis files only hold the file name: FolderPath (the full path of the
                // file) and the name are all that changes, as when a track is located again in
                // rekordbox.
                const QString track = change.value(QStringLiteral("track")).toString();
                const auto keyOf = [](const QString& path) {
                    return QDir::cleanPath(QDir::fromNativeSeparators(path)).toLower();
                };
                {
                    Statement query(db,
                            "SELECT FolderPath FROM djmdContent WHERE ID = ? AND "
                            "rb_local_deleted = 0");
                    query.text(1, track);
                    if (!query.next()) {
                        continue;
                    }
                    const QString path = query.textAt(0);
                    if (keyOf(path) != keyOf(change.value(QStringLiteral("from")).toString())) {
                        if (change.value(QStringLiteral("renamed")).toBool()) {
                            // Renamed in FLXXX3 earlier, located somewhere else in rekordbox
                            // since: its place counts, the other changes are written.
                            kLogger.warning() << "rekordbox has another place for" << path;
                            continue;
                        }
                        return fail(QStringLiteral("rekordbox has another place for ") + path);
                    }
                }
                Statement update(db,
                        "UPDATE djmdContent SET FolderPath = ?, FileNameL = ?, updated_at = ?, "
                        "rb_local_usn = ? WHERE ID = ?");
                const QString to =
                        QDir::fromNativeSeparators(change.value(QStringLiteral("to")).toString());
                update.text(1, to)
                        .text(2, QFileInfo(to).fileName())
                        .text(3, now)
                        .integer(4, ++usn)
                        .text(5, track);
                if (!update.run()) {
                    return fail(update.error());
                }
                ++applied;
            } else if (op == QLatin1String("create")) {
                const QString tempId = change.value(QStringLiteral("id")).toString();
                QString parent = realId(change.value(QStringLiteral("parent")).toString());
                if (parent.isEmpty()) {
                    parent = QStringLiteral("root");
                }
                if (parent != QLatin1String("root") && attributeOf(parent) != 1) {
                    continue; // the folder is gone
                }
                const bool folder = change.value(QStringLiteral("folder")).toBool();
                QString name = change.value(QStringLiteral("name")).toString().trimmed();
                if (name.isEmpty()) {
                    name = folder ? QStringLiteral("New folder") : QStringLiteral("New playlist");
                }
                // A free id below 2^28, as rekordbox makes them.
                QString id;
                for (int attempt = 0; attempt < 1000 && id.isEmpty(); ++attempt) {
                    const quint32 candidate = QRandomGenerator::system()->generate() >> 4;
                    if (candidate < 100) {
                        continue;
                    }
                    Statement query(db, "SELECT 1 FROM djmdPlaylist WHERE ID = ?");
                    query.text(1, QString::number(candidate));
                    if (!query.next()) {
                        id = QString::number(candidate);
                    }
                }
                if (id.isEmpty()) {
                    return fail(QStringLiteral("no free playlist id"));
                }
                qint64 seq = 1;
                {
                    Statement query(db,
                            "SELECT COALESCE(MAX(Seq), 0) + 1 FROM djmdPlaylist "
                            "WHERE ParentID = ? AND rb_local_deleted = 0");
                    query.text(1, parent);
                    if (query.next()) {
                        seq = query.integerAt(0);
                    }
                }
                Statement insert(db,
                        "INSERT INTO djmdPlaylist (ID, Seq, Name, ImagePath, Attribute, "
                        "ParentID, SmartList, UUID, rb_data_status, rb_local_data_status, "
                        "rb_local_deleted, rb_local_synced, usn, rb_local_usn, created_at, "
                        "updated_at) VALUES (?, ?, ?, NULL, ?, ?, NULL, ?, 0, 0, 0, 0, NULL, "
                        "?, ?, ?)");
                insert.text(1, id)
                        .integer(2, seq)
                        .text(3, name)
                        .integer(4, folder ? 1 : 0)
                        .text(5, parent)
                        .text(6, QUuid::createUuid().toString(QUuid::WithoutBraces))
                        .integer(7, ++usn)
                        .text(8, now)
                        .text(9, now);
                if (!insert.run()) {
                    return fail(insert.error());
                }
                if (!tempId.isEmpty()) {
                    pNewIds->insert(tempId, id);
                }
                createdXml.insert(id, {parent, folder ? 1 : 0});
                ++applied;
            } else if (op == QLatin1String("rename")) {
                const QString name = change.value(QStringLiteral("name")).toString().trimmed();
                if (name.isEmpty() || attributeOf(playlist) < 0) {
                    continue;
                }
                Statement update(db,
                        "UPDATE djmdPlaylist SET Name = ?, updated_at = ?, rb_local_usn = ? "
                        "WHERE ID = ?");
                update.text(1, name).text(2, now).integer(3, ++usn).text(4, playlist);
                if (!update.run()) {
                    return fail(update.error());
                }
                touchedXml.insert(playlist);
                ++applied;
            } else if (op == QLatin1String("move")) {
                // Into another folder ("" = top level) and / or before another entry ("" = at
                // the end). Seq counts all entries of a folder (folders and playlists).
                QString parent = realId(change.value(QStringLiteral("parent")).toString());
                if (parent.isEmpty()) {
                    parent = QStringLiteral("root");
                }
                const QString before = realId(change.value(QStringLiteral("before")).toString());
                QString oldParent;
                qint64 oldSeq = 0;
                {
                    Statement query(db,
                            "SELECT ParentID, Seq FROM djmdPlaylist WHERE ID = ? AND "
                            "rb_local_deleted = 0 AND Attribute IN (0, 1)");
                    query.text(1, playlist);
                    if (!query.next()) {
                        continue;
                    }
                    oldParent = query.textAt(0);
                    oldSeq = query.integerAt(1);
                }
                if (parent != QLatin1String("root") && attributeOf(parent) != 1) {
                    continue; // the folder is gone
                }
                // Not into itself or a folder inside it.
                bool inside = false;
                for (QString up = parent; up != QLatin1String("root") && !up.isEmpty();) {
                    if (up == playlist) {
                        inside = true;
                        break;
                    }
                    Statement query(db, "SELECT ParentID FROM djmdPlaylist WHERE ID = ?");
                    query.text(1, up);
                    up = query.next() ? query.textAt(0) : QString();
                }
                if (inside || before == playlist) {
                    continue;
                }
                const qint64 moveUsn = ++usn;
                // Close the gap at the old place.
                Statement closeGap(db,
                        "UPDATE djmdPlaylist SET Seq = Seq - 1, updated_at = ?, rb_local_usn = ? "
                        "WHERE ParentID = ? AND Seq > ? AND ID != ? AND rb_local_deleted = 0");
                closeGap.text(1, now).integer(2, moveUsn).text(3, oldParent).integer(4, oldSeq).text(
                        5, playlist);
                if (!closeGap.run()) {
                    return fail(closeGap.error());
                }
                qint64 seq = -1;
                if (!before.isEmpty()) {
                    Statement query(db,
                            "SELECT Seq FROM djmdPlaylist WHERE ID = ? AND ParentID = ? AND "
                            "rb_local_deleted = 0");
                    query.text(1, before).text(2, parent);
                    if (query.next()) {
                        seq = query.integerAt(0);
                    }
                }
                if (seq >= 0) {
                    Statement makeRoom(db,
                            "UPDATE djmdPlaylist SET Seq = Seq + 1, updated_at = ?, "
                            "rb_local_usn = ? WHERE ParentID = ? AND Seq >= ? AND ID != ? AND "
                            "rb_local_deleted = 0");
                    makeRoom.text(1, now).integer(2, moveUsn).text(3, parent).integer(4, seq).text(
                            5, playlist);
                    if (!makeRoom.run()) {
                        return fail(makeRoom.error());
                    }
                } else {
                    Statement query(db,
                            "SELECT COALESCE(MAX(Seq), 0) + 1 FROM djmdPlaylist WHERE "
                            "ParentID = ? AND ID != ? AND rb_local_deleted = 0");
                    query.text(1, parent).text(2, playlist);
                    seq = query.next() ? query.integerAt(0) : 1;
                }
                Statement update(db,
                        "UPDATE djmdPlaylist SET ParentID = ?, Seq = ?, updated_at = ?, "
                        "rb_local_usn = ? WHERE ID = ?");
                update.text(1, parent).integer(2, seq).text(3, now).integer(4, ++usn).text(
                        5, playlist);
                if (!update.run()) {
                    return fail(update.error());
                }
                if (parent != oldParent) {
                    movedXml.insert(playlist, parent);
                } else {
                    touchedXml.insert(playlist);
                }
                ++applied;
            } else if (op == QLatin1String("field")) {
                // A star rating, comment or text of a track (artist, album and genre are
                // names in their own tables: an existing entry of that name, else a new one).
                const QString track = change.value(QStringLiteral("track")).toString();
                const QString field = change.value(QStringLiteral("field")).toString();
                {
                    Statement query(db,
                            "SELECT 1 FROM djmdContent WHERE ID = ? AND rb_local_deleted = 0");
                    query.text(1, track);
                    if (!query.next()) {
                        continue;
                    }
                }
                QByteArray column;
                QString text;
                qint64 number = 0;
                bool isNumber = false;
                bool isNull = false;
                if (field == QLatin1String("rating")) {
                    column = "Rating";
                    number = std::clamp(change.value(QStringLiteral("value")).toInt(), 0, 5);
                    isNumber = true;
                } else if (field == QLatin1String("comment")) {
                    column = "Commnt";
                    text = change.value(QStringLiteral("value")).toString();
                } else if (field == QLatin1String("year")) {
                    column = "ReleaseYear";
                    number = std::max(0, change.value(QStringLiteral("value")).toInt());
                    isNumber = true;
                } else if (field == QLatin1String("title")) {
                    column = "Title";
                    text = change.value(QStringLiteral("value")).toString();
                } else if (field == QLatin1String("artist") || field == QLatin1String("album") ||
                        field == QLatin1String("genre")) {
                    const QByteArray table = field == QLatin1String("artist")
                            ? QByteArrayLiteral("djmdArtist")
                            : field == QLatin1String("album") ? QByteArrayLiteral("djmdAlbum")
                                                              : QByteArrayLiteral("djmdGenre");
                    column = field == QLatin1String("artist")
                            ? QByteArrayLiteral("ArtistID")
                            : field == QLatin1String("album") ? QByteArrayLiteral("AlbumID")
                                                              : QByteArrayLiteral("GenreID");
                    const QString name = change.value(QStringLiteral("value")).toString().trimmed();
                    if (name.isEmpty()) {
                        isNull = true;
                    } else {
                        const QByteArray find = "SELECT ID FROM " + table +
                                " WHERE Name = ? AND rb_local_deleted = 0 ORDER BY ID LIMIT 1";
                        Statement query(db, find.constData());
                        query.text(1, name);
                        if (query.next()) {
                            text = query.textAt(0);
                        } else {
                            // A new entry with the columns this table has.
                            QStringList columns;
                            {
                                const QByteArray info = "PRAGMA table_info(" + table + ")";
                                Statement infoQuery(db, info.constData());
                                while (infoQuery.next()) {
                                    columns.append(infoQuery.textAt(1));
                                }
                            }
                            QString id;
                            for (int attempt = 0; attempt < 1000 && id.isEmpty(); ++attempt) {
                                const quint32 candidate = QRandomGenerator::system()->generate() >> 4;
                                if (candidate < 100) {
                                    continue;
                                }
                                const QByteArray taken = "SELECT 1 FROM " + table + " WHERE ID = ?";
                                Statement check(db, taken.constData());
                                check.text(1, QString::number(candidate));
                                if (!check.next()) {
                                    id = QString::number(candidate);
                                }
                            }
                            if (id.isEmpty()) {
                                return fail(QStringLiteral("no free id in ") +
                                        QString::fromLatin1(table));
                            }
                            QList<QPair<QByteArray, QVariant>> values = {
                                    {"ID", id},
                                    {"Name", name},
                                    {"UUID", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                    {"rb_data_status", 0},
                                    {"rb_local_data_status", 0},
                                    {"rb_local_deleted", 0},
                                    {"rb_local_synced", 0},
                                    {"rb_local_usn", ++usn},
                                    {"created_at", now},
                                    {"updated_at", now}};
                            QByteArray names;
                            QByteArray marks;
                            QList<QVariant> bound;
                            for (const auto& value : std::as_const(values)) {
                                if (!columns.contains(QString::fromLatin1(value.first))) {
                                    continue;
                                }
                                names += (names.isEmpty() ? "" : ", ") + value.first;
                                marks += marks.isEmpty() ? "?" : ", ?";
                                bound.append(value.second);
                            }
                            const QByteArray sql =
                                    "INSERT INTO " + table + " (" + names + ") VALUES (" + marks + ")";
                            Statement insert(db, sql.constData());
                            for (int i = 0; i < bound.size(); ++i) {
                                if (bound.at(i).typeId() == QMetaType::QString) {
                                    insert.text(i + 1, bound.at(i).toString());
                                } else {
                                    insert.integer(i + 1, bound.at(i).toLongLong());
                                }
                            }
                            if (!insert.run()) {
                                return fail(insert.error());
                            }
                            text = id;
                        }
                    }
                } else {
                    continue;
                }
                const QByteArray sql = "UPDATE djmdContent SET " + column +
                        " = ?, updated_at = ?, rb_local_usn = ? WHERE ID = ?";
                Statement update(db, sql.constData());
                if (isNull) {
                    update.null(1);
                } else if (isNumber) {
                    update.integer(1, number);
                } else {
                    update.text(1, text);
                }
                update.text(2, now).integer(3, ++usn).text(4, track);
                if (!update.run()) {
                    return fail(update.error());
                }
                ++applied;
            } else if (op == QLatin1String("cues")) {
                // The cues of a track as they are in FLXXX3 now ([kind, in ms, out ms (-1:
                // none), comment], kinds as rekordbox has them). A cue that did not change keeps
                // its row (colour and all); a hot cue that moved keeps the row of its pad; new
                // ones get rows as rekordbox makes them; the rest is deleted (rekordbox deletes
                // cue rows as well).
                const QString track = change.value(QStringLiteral("track")).toString();
                QString contentUuid;
                {
                    Statement query(db,
                            "SELECT UUID FROM djmdContent WHERE ID = ? AND rb_local_deleted = 0");
                    query.text(1, track);
                    if (!query.next()) {
                        continue;
                    }
                    contentUuid = query.textAt(0);
                }
                struct Row {
                    QString id;
                    qint64 kind = 0;
                    qint64 inMs = 0;
                    qint64 outMs = -1;
                    QString comment;
                    qint64 colorCode = 0;
                    bool used = false;
                };
                QList<Row> rows;
                {
                    Statement query(db,
                            "SELECT ID, Kind, InMsec, OutMsec, Comment, ColorTableIndex FROM djmdCue "
                            "WHERE ContentID = ? AND rb_local_deleted = 0 ORDER BY InMsec");
                    query.text(1, track);
                    while (query.next()) {
                        Row row;
                        row.id = query.textAt(0);
                        row.kind = query.integerAt(1);
                        row.inMs = query.integerAt(2);
                        row.outMs = query.integerAt(3);
                        row.comment = query.textAt(4);
                        row.colorCode = query.integerAt(5);
                        rows.append(row);
                    }
                }
                // rekordbox counts its "frames" in 1/150 s.
                const auto frameOf = [](qint64 ms) {
                    return ms * 150 / 1000;
                };
                const auto isLoop = [](qint64 inMs, qint64 outMs) {
                    return outMs > 0 && outMs > inMs;
                };
                bool changedCues = false;
                for (const QJsonValue& value : change.value(QStringLiteral("cues")).toArray()) {
                    const QJsonArray cue = value.toArray();
                    const qint64 kind = cue.at(0).toInt();
                    const qint64 inMs = std::max(0, cue.at(1).toInt());
                    qint64 outMs = cue.at(2).toInt(-1);
                    if (!isLoop(inMs, outMs)) {
                        outMs = -1;
                    }
                    const QString comment = cue.at(3).toString();
                    // Hot cues: the colour code of rekordbox (0: none). Memory cues keep theirs.
                    const qint64 colorCode = kind > 0 ? std::clamp(cue.at(4).toInt(), 0, 0x3F) : 0;
                    if (kind < 0 || kind > 11 || kind == 4) {
                        continue;
                    }
                    Row* pSame = nullptr;
                    Row* pPad = nullptr;
                    for (Row& row : rows) {
                        if (row.used || row.kind != kind) {
                            continue;
                        }
                        if (std::abs(row.inMs - inMs) <= 2 &&
                                isLoop(row.inMs, row.outMs) == isLoop(inMs, outMs) &&
                                (!isLoop(inMs, outMs) || std::abs(row.outMs - outMs) <= 2)) {
                            pSame = &row;
                            break;
                        }
                        if (!pPad && kind != 0) {
                            pPad = &row;
                        }
                    }
                    if (pSame) {
                        pSame->used = true;
                        const qint64 newColor = kind > 0 ? colorCode : pSame->colorCode;
                        if (pSame->comment != comment || pSame->colorCode != newColor) {
                            Statement update(db,
                                    "UPDATE djmdCue SET Comment = ?, ColorTableIndex = ?, "
                                    "updated_at = ?, rb_local_usn = ? WHERE ID = ?");
                            update.text(1, comment)
                                    .integer(2, newColor)
                                    .text(3, now)
                                    .integer(4, ++usn)
                                    .text(5, pSame->id);
                            if (!update.run()) {
                                return fail(update.error());
                            }
                            changedCues = true;
                        }
                        continue;
                    }
                    if (pPad) {
                        pPad->used = true;
                        Statement update(db,
                                "UPDATE djmdCue SET InMsec = ?, InFrame = ?, InMpegFrame = 0, "
                                "InMpegAbs = 0, OutMsec = ?, OutFrame = ?, OutMpegFrame = 0, "
                                "OutMpegAbs = 0, CueMicrosec = 0, InPointSeekInfo = NULL, "
                                "OutPointSeekInfo = NULL, Comment = ?, ColorTableIndex = ?, "
                                "updated_at = ?, rb_local_usn = ? WHERE ID = ?");
                        update.integer(1, inMs)
                                .integer(2, frameOf(inMs))
                                .integer(3, outMs)
                                .integer(4, outMs > 0 ? frameOf(outMs) : 0)
                                .text(5, comment)
                                .integer(6, colorCode)
                                .text(7, now)
                                .integer(8, ++usn)
                                .text(9, pPad->id);
                        if (!update.run()) {
                            return fail(update.error());
                        }
                        changedCues = true;
                        continue;
                    }
                    QString id;
                    for (int attempt = 0; attempt < 1000 && id.isEmpty(); ++attempt) {
                        const quint32 candidate = QRandomGenerator::system()->generate();
                        if (candidate < 100) {
                            continue;
                        }
                        Statement check(db, "SELECT 1 FROM djmdCue WHERE ID = ?");
                        check.text(1, QString::number(candidate));
                        if (!check.next()) {
                            id = QString::number(candidate);
                        }
                    }
                    if (id.isEmpty()) {
                        return fail(QStringLiteral("no free cue id"));
                    }
                    Statement insert(db,
                            "INSERT INTO djmdCue (ID, ContentID, InMsec, InFrame, InMpegFrame, "
                            "InMpegAbs, OutMsec, OutFrame, OutMpegFrame, OutMpegAbs, Kind, Color, "
                            "ColorTableIndex, ActiveLoop, Comment, BeatLoopSize, CueMicrosec, "
                            "InPointSeekInfo, OutPointSeekInfo, ContentUUID, UUID, "
                            "rb_data_status, rb_local_data_status, rb_local_deleted, "
                            "rb_local_synced, usn, rb_local_usn, created_at, updated_at) "
                            "VALUES (?, ?, ?, ?, 0, 0, ?, ?, 0, 0, ?, -1, ?, 0, ?, 0, 0, NULL, "
                            "NULL, ?, ?, 0, 0, 0, 0, NULL, ?, ?, ?)");
                    insert.text(1, id)
                            .text(2, track)
                            .integer(3, inMs)
                            .integer(4, frameOf(inMs))
                            .integer(5, outMs)
                            .integer(6, outMs > 0 ? frameOf(outMs) : 0)
                            .integer(7, kind)
                            .integer(8, colorCode)
                            .text(9, comment)
                            .text(10, contentUuid)
                            .text(11, QUuid::createUuid().toString(QUuid::WithoutBraces))
                            .integer(12, ++usn)
                            .text(13, now)
                            .text(14, now);
                    if (!insert.run()) {
                        return fail(insert.error());
                    }
                    changedCues = true;
                }
                Statement remove(db, "DELETE FROM djmdCue WHERE ID = ?");
                for (const Row& row : std::as_const(rows)) {
                    if (row.used) {
                        continue;
                    }
                    remove.text(1, row.id);
                    if (!remove.run()) {
                        return fail(remove.error());
                    }
                    changedCues = true;
                }
                if (changedCues) {
                    ++applied;
                }
            } else if (op == QLatin1String("deleteTrack")) {
                // A track out of the collection: out of every playlist (the others move up),
                // its cues and other data, then the track itself.
                const QString track = change.value(QStringLiteral("track")).toString();
                {
                    Statement query(db, "SELECT 1 FROM djmdContent WHERE ID = ?");
                    query.text(1, track);
                    if (!query.next()) {
                        continue;
                    }
                }
                QList<std::tuple<QString, QString, qint64>> rows;
                {
                    Statement query(db,
                            "SELECT ID, PlaylistID, TrackNo FROM djmdSongPlaylist WHERE "
                            "ContentID = ? ORDER BY TrackNo DESC");
                    query.text(1, track);
                    while (query.next()) {
                        rows.append({query.textAt(0), query.textAt(1), query.integerAt(2)});
                    }
                }
                const qint64 moveUsn = ++usn;
                Statement remove(db, "DELETE FROM djmdSongPlaylist WHERE ID = ?");
                Statement move(db,
                        "UPDATE djmdSongPlaylist SET TrackNo = TrackNo - 1, updated_at = ?, "
                        "rb_local_usn = ? WHERE PlaylistID = ? AND TrackNo > ? AND "
                        "rb_local_deleted = 0");
                for (const auto& row : std::as_const(rows)) {
                    remove.text(1, std::get<0>(row));
                    if (!remove.run()) {
                        return fail(remove.error());
                    }
                    move.text(1, now)
                            .integer(2, moveUsn)
                            .text(3, std::get<1>(row))
                            .integer(4, std::get<2>(row));
                    if (!move.run()) {
                        return fail(move.error());
                    }
                    touchedXml.insert(std::get<1>(row));
                }
                if (!contentTablesRead) {
                    readContentTables();
                }
                for (const QString& table : std::as_const(contentTables)) {
                    const QByteArray sql =
                            "DELETE FROM \"" + table.toUtf8() + "\" WHERE ContentID = ?";
                    Statement other(db, sql.constData());
                    other.text(1, track);
                    if (!other.run()) {
                        return fail(other.error());
                    }
                }
                Statement content(db, "DELETE FROM djmdContent WHERE ID = ?");
                content.text(1, track);
                if (!content.run()) {
                    return fail(content.error());
                }
                ++usn;
                kLogger.info() << "rekordbox: track deleted from the collection" << track
                               << "(in" << rows.size() << "playlists)";
                ++applied;
            } else if (op == QLatin1String("delete")) {
                QString parent;
                qint64 seq = 0;
                {
                    Statement query(db,
                            "SELECT ParentID, Seq FROM djmdPlaylist WHERE ID = ? AND "
                            "rb_local_deleted = 0");
                    query.text(1, playlist);
                    if (!query.next()) {
                        continue;
                    }
                    parent = query.textAt(0);
                    seq = query.integerAt(1);
                }
                // The playlist and everything inside.
                QStringList ids{playlist};
                for (int i = 0; i < ids.size() && i < 10000; ++i) {
                    Statement query(db, "SELECT ID FROM djmdPlaylist WHERE ParentID = ?");
                    query.text(1, ids.at(i));
                    while (query.next()) {
                        ids.append(query.textAt(0));
                    }
                }
                Statement removeSongs(db, "DELETE FROM djmdSongPlaylist WHERE PlaylistID = ?");
                Statement removePlaylist(db, "DELETE FROM djmdPlaylist WHERE ID = ?");
                for (const QString& id : std::as_const(ids)) {
                    removeSongs.text(1, id);
                    removePlaylist.text(1, id);
                    if (!removeSongs.run() || !removePlaylist.run()) {
                        return fail(db.error());
                    }
                    deletedXml.insert(id);
                }
                ++usn;
                Statement move(db,
                        "UPDATE djmdPlaylist SET Seq = Seq - 1, updated_at = ?, rb_local_usn = ? "
                        "WHERE ParentID = ? AND Seq > ? AND rb_local_deleted = 0");
                move.text(1, now).integer(2, ++usn).text(3, parent).integer(4, seq);
                if (!move.run()) {
                    return fail(move.error());
                }
                ++applied;
            }
        }

        Statement count(db,
                "UPDATE agentRegistry SET int_1 = ? WHERE registry_id = 'localUpdateCount'");
        count.integer(1, usn);
        if (!count.run()) {
            return fail(count.error());
        }
        if (!db.exec("COMMIT;", pError)) {
            return fail(*pError);
        }
        kLogger.info() << "rekordbox library:" << applied << "of" << changes.size()
                       << "changes written";
    }
    updatePlaylistsXml(dbPath, createdXml, deletedXml, touchedXml, movedXml);
    return true;
}

} // namespace qml
} // namespace mixxx
