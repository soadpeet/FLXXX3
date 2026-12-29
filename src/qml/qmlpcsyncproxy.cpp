#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX // windows.h: no macros min / max
#endif
#include "track/keyfactory.h"
#include "track/keyutils.h"
#include "util/flxstartmark.h"
#include "util/flxtagwriter.h"
#include "qml/qmlpcsyncproxy.h"

#include <QtConcurrent>
#include <QFutureWatcher>
#include <QElapsedTimer>
#include <QDesktopServices>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shobjidl.h>
// objbase.h makes "interface" a keyword; the code below uses it as a name.
#undef interface
#endif
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QImage>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QStorageInfo>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTime>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QXmlStreamReader>
#include <algorithm>
#include <limits>
#include <cmath>
#include <functional>
#include <utility>

#include "control/controlobject.h"
#include "library/coverartutils.h"
#include "library/library.h"
#include "library/rekordbox/rekordboxfeature.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "waveform/waveformfactory.h"
#include "mixer/playerinfo.h"
#include "sources/soundsourceproxy.h"
#include "track/cue.h"
#include "track/track.h"
#include "track/trackref.h"
#include "moc_qmlpcsyncproxy.cpp"
#include "qml/qmllibraryproxy.h"
#include "qml/qmltracknotesproxy.h"
#ifdef FLXXX3_REKORDBOX_DB
#include "qml/rekordboxmasterdb.h"
#include "library/flxxx3/cdjexport.h"
#include "library/flxxx3/flxxx3db.h"
#include "qml/flxxx3dbimport.h"
#endif
#include "util/logger.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace mixxx {
namespace qml {

namespace {
const Logger kLogger("QmlPcSync");

const QString kDevicesFile = QStringLiteral("flxxx3_sync_devices.json"); // computer
const QString kClientFile = QStringLiteral("flxxx3_sync.json");          // phone
const QString kLibraryFile = QStringLiteral("flxxx3_pc_library.json");   // phone
const QByteArray kDiscoverAsk = QByteArrayLiteral("FLXXX3-DISCOVER 1");
const QByteArray kDiscoverAnswer = QByteArrayLiteral("FLXXX3-HERE 1");
const ConfigKey kServerKey(QStringLiteral("[FLXXX3]"), QStringLiteral("sync_server"));
const ConfigKey kXmlKey(QStringLiteral("[FLXXX3]"), QStringLiteral("rekordbox_xml"));
const ConfigKey kDbKey(QStringLiteral("[FLXXX3]"), QStringLiteral("rekordbox_db"));
// Playlist changes not yet in rekordbox (computer: not yet written, phone: not yet sent).
const QString kChangesFile = QStringLiteral("flxxx3_playlist_changes.json");
// In library.keys_sub_version: the key is only a guess (see AnalyzerKey).
const QString kUnsureKey = QStringLiteral("unsure=1");
// Computer: what the import of rekordbox data took over last (track -> stamp).
const QString kImportStampsFile = QStringLiteral("flxxx3_rekordbox_import.json");
// Computer: files taken out of FLXXX3 (duplicates): they do not show in the library.
const QString kHiddenFilesFile = QStringLiteral("flxxx3_hidden_files.json");
// Computer: the rules of "Sort into folders" and the last files it moved (for Undo).
const QString kFolderRulesFile = QStringLiteral("flxxx3_folder_rules.json");
const QString kFileMovesFile = QStringLiteral("flxxx3_folder_moves.json");
const QString kTagEditsFile = QStringLiteral("flxxx3_tag_edits.json");
constexpr int kKeepTagEdits = 1000; // that can be taken back
constexpr int kTagTries = 6;        // when another program holds the file
// Computer: from this many changes on (a deleted playlist counts its tracks) they are written
// to master.db only after a confirmation.
constexpr int kConfirmWeight = 20;
constexpr int kKeepSeenUids = 2000;
constexpr int kBackupMinutes = 10; // at most one backup so often (if only FLXXX3 wrote)
constexpr int kProtocol = 1;
constexpr int kPairingSeconds = 5 * 60;
constexpr int kMaxWrongCodes = 5;
constexpr int kMaxRequestBytes = 64 * 1024;
constexpr double kLengthTolerance = 2.0; // seconds
constexpr int kPingSeconds = 3;           // the connected phone says hello this often
constexpr int kConnectedSeconds = 10;     // the computer counts a phone as connected so long
constexpr int kSearchSeconds = 15;        // the phone looks for its computer so long

QJsonObject readJsonFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        kLogger.warning() << "Unreadable file" << path << error.errorString();
        return {};
    }
    return doc.object();
}

bool writeJsonFile(const QString& path, const QJsonObject& object) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        kLogger.warning() << "Cannot write" << path << file.errorString();
        return false;
    }
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    if (!file.commit()) {
        kLogger.warning() << "Cannot save" << path << file.errorString();
        return false;
    }
    return true;
}

// "file://localhost/C:/Music/A%20B.aiff" -> "C:/Music/A B.aiff"
QString pathOfLocation(const QString& location) {
    QString rest = location;
    for (const QString& prefix : {QStringLiteral("file://localhost/"),
                 QStringLiteral("file:///"),
                 QStringLiteral("file://")}) {
        if (rest.startsWith(prefix, Qt::CaseInsensitive)) {
            rest = rest.mid(prefix.size());
            break;
        }
    }
    rest = QUrl::fromPercentEncoding(rest.toUtf8());
    // macOS paths start with "/", Windows paths with the drive letter.
    if (!rest.isEmpty() && !(rest.size() > 1 && rest.at(1) == QLatin1Char(':')) &&
            !rest.startsWith(QLatin1Char('/'))) {
        rest.prepend(QLatin1Char('/'));
    }
    return rest;
}

// For comparing names: lower case, without accents, only letters and digits.
QString normalized(const QString& text) {
    const QString decomposed = text.toLower().normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        if (c.isLetterOrNumber()) {
            out.append(c);
        }
    }
    return out;
}

QString randomHex(int bytes) {
    QByteArray data(bytes, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(
            reinterpret_cast<quint32*>(data.data()), bytes / 4);
    return QString::fromLatin1(data.toHex());
}

int starsOfRating(int rating) {
    // Rekordbox: 0, 51, 102, 153, 204, 255
    return std::clamp(static_cast<int>(std::lround(rating / 51.0)), 0, 5);
}
// Calls `edit` with the array that holds the playlist `id` and its index there.
bool editPlaylistNode(QJsonArray& nodes,
        const QString& id,
        const std::function<void(QJsonArray&, int)>& edit) {
    for (int i = 0; i < nodes.size(); ++i) {
        QJsonObject node = nodes.at(i).toObject();
        if (node.value(QStringLiteral("id")).toString() == id) {
            edit(nodes, i);
            return true;
        }
        if (node.value(QStringLiteral("folder")).toBool()) {
            QJsonArray children = node.value(QStringLiteral("children")).toArray();
            if (editPlaylistNode(children, id, edit)) {
                node.insert(QStringLiteral("children"), children);
                nodes[i] = node;
                return true;
            }
        }
    }
    return false;
}

// Track ids of a playlist; of a folder: those of all playlists inside, each once, in the order
// of the playlists.
void collectTracks(const QJsonObject& node, QStringList* pIds) {
    if (!node.value(QStringLiteral("folder")).toBool()) {
        for (const QJsonValue& value : node.value(QStringLiteral("tracks")).toArray()) {
            pIds->append(value.toString());
        }
        return;
    }
    QSet<QString> seen(pIds->cbegin(), pIds->cend());
    QStringList inside;
    for (const QJsonValue& child : node.value(QStringLiteral("children")).toArray()) {
        collectTracks(child.toObject(), &inside);
    }
    for (const QString& id : std::as_const(inside)) {
        if (!seen.contains(id)) {
            seen.insert(id);
            pIds->append(id);
        }
    }
}

// The ids of the tracks the lists can show.
QSet<QString> knownTrackIds(const QJsonObject& library) {
    QSet<QString> ids;
    const QJsonArray tracks = library.value(QStringLiteral("tracks")).toArray();
    ids.reserve(tracks.size());
    for (const QJsonValue& value : tracks) {
        ids.insert(value.toObject().value(QStringLiteral("id")).toString());
    }
    return ids;
}

// Number of tracks of a playlist as its list shows them: a track whose file was moved to the
// recycle bin is still in the playlist of rekordbox, but not shown.
int shownTrackCount(const QJsonObject& playlist, const QSet<QString>& known) {
    int count = 0;
    for (const QJsonValue& value : playlist.value(QStringLiteral("tracks")).toArray()) {
        if (known.contains(value.toString())) {
            ++count;
        }
    }
    return count;
}

// Whether `id` is `node` or lies inside it.
bool containsPlaylist(const QJsonObject& node, const QString& id) {
    if (node.value(QStringLiteral("id")).toString() == id) {
        return true;
    }
    for (const QJsonValue& child : node.value(QStringLiteral("children")).toArray()) {
        if (containsPlaylist(child.toObject(), id)) {
            return true;
        }
    }
    return false;
}

/// When the file was created on this device ("" if it is not there), as the file manager shows it.
QString createdText(const QString& path) {
    const QFileInfo info(path);
    QDateTime time = info.birthTime();
    if (!time.isValid()) {
        time = info.lastModified(); // file systems without a creation time (Android)
    }
    return time.isValid() ? time.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss")) : QString();
}

/// "2026-05-01" or "2026" as a number (0: unknown).
int yearOf(const QString& text) {
    return text.left(4).toInt();
}

/// The place of the `nth` entry with this id in the tracks of a playlist (-1: not there).
int indexOfTrack(const QJsonArray& tracks, const QString& id, int nth) {
    int last = -1;
    for (int i = 0; i < tracks.size(); ++i) {
        if (tracks.at(i).toString() == id) {
            last = i;
            if (nth-- <= 0) {
                break;
            }
        }
    }
    return last;
}

/// From this place on the first track rekordbox knows, and the how many-th entry of it that
/// is (empty: none, the end of the playlist).
std::pair<QString, int> nextInRekordbox(const QJsonArray& tracks, int from) {
    for (int i = std::max(0, from); i < tracks.size(); ++i) {
        const QString id = tracks.at(i).toString();
        if (id.startsWith(QLatin1String("fx:"))) {
            continue;
        }
        int nth = 0;
        for (int k = 0; k < i; ++k) {
            nth += tracks.at(k).toString() == id ? 1 : 0;
        }
        return {id, nth};
    }
    return {QString(), 0};
}

QString localFile(const QString& url) {
    const QUrl parsed(url);
    QString path = parsed.isLocalFile() ? parsed.toLocalFile() : url;
    path = QDir::fromNativeSeparators(QDir::cleanPath(path));
#ifdef _WIN32
    path = path.toLower();
#endif
    return path;
}
} // namespace

namespace {
QPointer<QmlPcSyncProxy> s_pPcSync;
} // namespace

QmlPcSyncProxy* QmlPcSyncProxy::instance() {
    return s_pPcSync;
}

QmlPcSyncProxy::QmlPcSyncProxy(QObject* parent)
        : QObject(parent) {
    s_pPcSync = this;
    // (Several changes in a row: once.)
    m_pFolderInfoTimer = new QTimer(this);
    m_pFolderInfoTimer->setSingleShot(true);
    m_pFolderInfoTimer->setInterval(100);
    connect(m_pFolderInfoTimer, &QTimer::timeout, this, &QmlPcSyncProxy::sendFolderTrackInfo);
    connect(this, &QmlPcSyncProxy::libraryChanged, m_pFolderInfoTimer, qOverload<>(&QTimer::start));
    m_pFolderInfoTimer->start();
    loadClient();
    loadLibrary();
    loadChanges();
    if (serverAvailable()) {
        loadTagEdits();
    }
    if (!serverAvailable()) {
        // The files of this device that the computer does not know are not saved: found
        // again a moment after the start (the library of the phone is open then).
        auto* pStartMatch = new QTimer(this);
        pStartMatch->setInterval(1500);
        connect(pStartMatch, &QTimer::timeout, this, [this, pStartMatch]() {
            Library* pLibrary = QmlLibraryProxy::get();
            if (!pLibrary || !pLibrary->trackCollectionManager() ||
                    !pLibrary->trackCollectionManager()->internalCollection()) {
                return; // not open yet: next try
            }
            pStartMatch->stop();
            pStartMatch->deleteLater();
            rematch();
        });
        pStartMatch->start();
        // The phone talks to the computer only while it is connected ("Connect to PC"), not
        // all the time.
        m_pPingTimer = new QTimer(this);
        m_pPingTimer->setInterval(kPingSeconds * 1000);
        connect(m_pPingTimer, &QTimer::timeout, this, &QmlPcSyncProxy::ping);
        m_pConnectTimer = new QTimer(this);
        m_pConnectTimer->setSingleShot(true);
        connect(m_pConnectTimer, &QTimer::timeout, this, [this]() {
            if (m_connectState == QLatin1String("searching")) {
                kLogger.warning() << "Search: the computer did not answer, last address" << m_host
                                  << ", others found" << m_found.size();
                setConnectState(QStringLiteral("failed"));
            }
        });
        // To the background (Android may end the app there): note what was just set.
        connect(qGuiApp,
                &QGuiApplication::applicationStateChanged,
                this,
                [this](Qt::ApplicationState state) {
                    if (state != Qt::ApplicationActive) {
                        noteCueEdits();
                    }
                });
        // Files may have been added or moved since the last sync: find the tracks again
        // once the library is up.
        QTimer::singleShot(15000, this, &QmlPcSyncProxy::rematch);
    }
    if (serverAvailable()) {
#ifdef FLXXX3_REKORDBOX_DB
        // Beat grids and previews of the rekordbox tracks from flxxx3.db; cues changed on a
        // deck go back to it and to rekordbox.
        if (s_pConfig) {
            RekordboxFeature::setOwnDatabase(mixxx::flxxx3db::Database::defaultPath(s_pConfig));
        }
        QPointer<QmlPcSyncProxy> pThis(this);
        RekordboxFeature::setLocalCuesChangedHandler(
                [pThis](const QString& location, const QList<RekordboxFeature::LocalCue>& cues) {
                    if (!pThis) {
                        return;
                    }
                    QJsonArray list;
                    for (const RekordboxFeature::LocalCue& cue : cues) {
                        list.append(QJsonArray{cue.kind,
                                cue.inMs,
                                cue.isLoop() ? cue.outMs : -1,
                                cue.comment,
                                cue.colorCode});
                    }
                    pThis->deckCuesChanged(location, list);
                });
#endif
        // The list of connected phones goes out of date without a request.
        m_pConnectedTimer = new QTimer(this);
        m_pConnectedTimer->setInterval(2000);
        connect(m_pConnectedTimer, &QTimer::timeout, this, [this]() {
            if (connectedDevices() != m_connected || sessionPhone() != m_lastSessionPhone) {
                m_connected = connectedDevices();
                if (sessionPhone().isEmpty() && !m_lastSessionPhone.isEmpty()) {
                    // The phone went away: waiting for it (or another one) again.
                    m_sessionDevice.clear();
                    m_sessionSyncRequested = false;
                    m_sessionSyncing = false;
                }
                m_lastSessionPhone = sessionPhone();
                emit serverChanged();
            }
        });
        m_pConnectedTimer->start();
        loadDevices();
        if (s_pConfig) {
            m_serverEnabled = s_pConfig->getValue<bool>(kServerKey, false);
        }
        if (m_serverEnabled) {
            startServer();
        }
        // The own collection for the music player (source "rekordbox"): right after the
        // window is up (reading master.db takes about 0.4 s).
#ifdef FLXXX3_REKORDBOX_DB
        // The library is read in the background at once (while the window is built).
        if (usesMasterDb()) {
            startLibraryRead(RekordboxMasterDb::changeStamp(dbPath()), false);
        }
#endif
        QTimer::singleShot(300, this, &QmlPcSyncProxy::loadLocalCollection);
        // Playlist changes go to rekordbox a moment after the last one (or once rekordbox is
        // closed).
        m_pWriteTimer = new QTimer(this);
        m_pWriteTimer->setSingleShot(true);
        connect(m_pWriteTimer, &QTimer::timeout, this, &QmlPcSyncProxy::writeChanges);
        // The changes wait for EXPORT TO REKORDBOX (ADVANCED SETTINGS > LIBRARY): never
        // written into master.db by themselves.
        // Changes made in rekordbox show up in FLXXX3 (master.db is read again when it
        // changed).
        auto* pPollTimer = new QTimer(this);
        pPollTimer->setInterval(10000);
        connect(pPollTimer, &QTimer::timeout, this, [this]() {
            if (!m_onAir && usesMasterDb()) {
                loadLocalCollection();
            }
        });
        pPollTimer->start();
    } else {
        // Beat grids moved by hand on this phone go to the computer.
        QPointer<QmlPcSyncProxy> pThis(this);
        // Hot cues and memory cues: those of the computer come, changed ones go there.
        RekordboxFeature::setTrackLoadHandler([pThis](const TrackPointer& pTrack) {
            if (pThis) {
                pThis->trackLoadedOnPhone(pTrack);
            }
        });
        // Decided which cues stay: those of the phone now count as changed against the ones of
        // the computer, or they are replaced by them.
        QmlTrackNotesProxy::setCueConflictHandler([pThis](const QString& key,
                                                          bool keepPhone,
                                                          const QString& phone,
                                                          const QString& pc) {
            if (!pThis) {
                return;
            }
            const auto it = pThis->m_cueLookup.constFind(RekordboxFeature::localKey(key));
            if (it != pThis->m_cueLookup.constEnd()) {
                pThis->setAppliedCues(it->id, keepPhone ? pc : phone);
                pThis->comparePlayerCues();
            }
        });
        RekordboxFeature::setGridEditedHandler([pThis](const QString& location,
                                                       const QString& version,
                                                       const QByteArray& grid,
                                                       int sampleRate) {
            const QString modified =
                    QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
            QMetaObject::invokeMethod(QCoreApplication::instance(), [=]() {
                if (pThis) {
                    pThis->gridEdited(location, version, grid, sampleRate, modified);
                }
            });
        });
    }
}

#ifdef FLXXX3_REKORDBOX_DB
void QmlPcSyncProxy::startLibraryRead(qint64 stamp, bool import) {
    // flxxx3.db is brought up to date with rekordbox (only what rekordbox changed is read
    // again) and the library comes from there. Before the first takeover into flxxx3.db is
    // done, master.db itself is read as before.
    const QString path = dbPath();
    const QString ownDb = s_pConfig ? mixxx::flxxx3db::Database::defaultPath(s_pConfig)
                                    : QString();
    m_prefetchStamp = stamp;
    m_prefetchImport = import;
    if (import) {
        setImportState(QStringLiteral("importing"));
    }
    m_prefetch = QtConcurrent::run([path, ownDb, import]() {
        QString error;
        if (!ownDb.isEmpty()) {
            mixxx::flxxx3db::Database db;
            if (db.open(ownDb, &error) &&
                    !db.meta(QStringLiteral("import_done")).isEmpty()) {
                if (!import) {
                    // Without IMPORT: the library of FLXXX3 as it is.
                    QJsonObject library = mixxx::flxxx3db::rekordboxLibrary(db);
                    library.insert(QStringLiteral("readFrom"), QStringLiteral("flxxx3.db"));
                    return qMakePair(library, QString());
                }
                const auto sync = mixxx::flxxx3db::syncFromRekordbox(&db, path);
                if (sync.ok) {
                    if (sync.ran) {
                        kLogger.warning() << "flxxx3.db synced with rekordbox:" << sync.summary;
                    }
                    QJsonObject library = mixxx::flxxx3db::rekordboxLibrary(db);
                    library.insert(QStringLiteral("readFrom"), QStringLiteral("flxxx3.db"));
                    return qMakePair(library, QString());
                }
                kLogger.warning() << "flxxx3.db cannot be synced with rekordbox:" << sync.error
                                  << "- reading master.db";
            }
            error.clear();
        }
        QJsonObject library = RekordboxMasterDb::readLibrary(path, &error);
        library.insert(QStringLiteral("readFrom"), QStringLiteral("master.db"));
        return qMakePair(library, error);
    });
    auto* pWatcher = new QFutureWatcher<QPair<QJsonObject, QString>>(this);
    connect(pWatcher, &QFutureWatcherBase::finished, this, [this, pWatcher]() {
        pWatcher->deleteLater();
        loadLocalCollection();
    });
    pWatcher->setFuture(m_prefetch);
}
#endif

void QmlPcSyncProxy::loadLocalCollection() {
    if (!serverAvailable()) {
        return;
    }
    flxStartMark("library: loadLocalCollection");
#ifdef FLXXX3_REKORDBOX_DB
    // Stars / comments given in the player of the computer: also into rekordbox.
    if (!m_playerNotesConnected && QmlTrackNotesProxy::instance()) {
        m_playerNotesConnected = true;
        connect(QmlTrackNotesProxy::instance(),
                &QmlTrackNotesProxy::changed,
                this,
                &QmlPcSyncProxy::takePlayerNotes,
                Qt::QueuedConnection);
        takePlayerNotes();
    }
#endif
    // On the computer the paths in the collection are the files themselves.
    auto findFiles = [this]() {
        m_matches.clear();
        m_matched = m_ambiguous = m_missing = 0;
        for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
            const QJsonObject track = value.toObject();
            const QString path = track.value(QStringLiteral("path")).toString();
            QVariantMap match;
            if (!path.isEmpty() && QFileInfo::exists(path)) {
                match.insert(QStringLiteral("url"), QUrl::fromLocalFile(path).toString());
                match.insert(QStringLiteral("match"), QStringLiteral("path"));
                ++m_matched;
            } else {
                match.insert(QStringLiteral("match"), QStringLiteral("missing"));
                ++m_missing;
            }
            m_matches.insert(track.value(QStringLiteral("id")).toString(), match);
        }
    };
#ifdef FLXXX3_REKORDBOX_DB
    // The rekordbox library itself (master.db) when it is there: playlists can be changed.
    if (usesMasterDb()) {
        // rekordbox is taken over only with IMPORT FROM REKORDBOX: what it changed since is not
        // read (FLXXX3 shows its own library, flxxx3.db).
        qint64 stamp = RekordboxMasterDb::changeStamp(dbPath());
        if (!m_importRequested && m_dbStamp != 0 && !m_library.isEmpty()) {
            stamp = m_dbStamp;
        }
        const qint64 foldersStamp = musicFoldersStamp();
        if (stamp == m_dbStamp && foldersStamp == m_foldersStamp && !m_library.isEmpty()) {
            return;
        }
        QElapsedTimer flxTimer;
        flxTimer.start();
        QString error;
        QJsonObject library;
        bool read = false;
        if (m_prefetch.isValid()) {
            if (!m_prefetch.isFinished()) {
                // Still being read in the background: its end calls this again.
                return;
            }
            const auto result = m_prefetch.result();
            m_prefetch = {};
            if (m_prefetchImport) {
                m_prefetchImport = false;
                setImportState(result.second.isEmpty()
                                ? QStringLiteral("done ") +
                                        QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"))
                                : result.second);
            }
            if (m_prefetchStamp == stamp) {
                library = result.first;
                error = result.second;
                read = true;
            }
        }
        if (!read) {
            // Brought up to date and read in the background: its end calls this again.
            if (!m_prefetch.isValid()) {
                startLibraryRead(stamp, m_importRequested);
                m_importRequested = false;
            }
            return;
        }
        const qint64 flxRead = flxTimer.restart();
        if (!error.isEmpty()) {
            kLogger.warning() << "rekordbox library cannot be read:" << error;
            return;
        }
        m_dbStamp = stamp;
        m_foldersStamp = foldersStamp;
        applyRenames(&library);
        mergeMusicFolders(&library);
        const qint64 flxMerge = flxTimer.restart();
        library.insert(QStringLiteral("protocol"), kProtocol);
        library.insert(QStringLiteral("pc"), computerName());
        m_library = library;
        // What is not yet written stays visible.
        for (const QJsonValue& change : std::as_const(m_changes)) {
            applyToLibrary(change.toObject());
        }
        const QList<QJsonObject> knownNow = resolvePendingTracks();
        findFiles();
        // Marked tracks rekordbox knows by now: into its playlists (written like any change).
        for (const QJsonObject& change : knownNow) {
            addChange(change);
        }
        resolvePendingFields();
        kLogger.warning() << "FLXXX3 start: library read" << flxRead << "ms, music folders"
                          << flxMerge << "ms, files" << flxTimer.restart() << "ms";
        kLogger.warning() << "rekordbox library ("
                          << library.value(QStringLiteral("readFrom")).toString() << "):"
                          << trackCount() << "tracks,"
                          << playlistCount() << "playlists," << m_missing << "files missing,"
                          << m_outside << "outside the music folders," << m_own
                          << "only in the music folders";
        emit libraryChanged();
        takePlayerNotes();
        takePcValuesIntoNotes();
        if (!m_fileMovesChecked) {
            m_fileMovesChecked = true;
            recoverFileMoves();
        }
        return;
    }
#endif
    const QFileInfo info(xmlPath());
    if (!info.exists()) {
        if (!m_library.isEmpty()) {
            m_library = QJsonObject();
            m_matches.clear();
            m_matched = m_ambiguous = m_missing = 0;
            m_localXmlTime = QDateTime();
            emit libraryChanged();
        }
        return;
    }
    if (info.absoluteFilePath() == m_localXmlPath && info.lastModified() == m_localXmlTime) {
        return;
    }
    QString error;
    const QJsonObject library = readXml(&error);
    if (!error.isEmpty()) {
        kLogger.warning() << "rekordbox.xml cannot be read for the player:" << error;
        return;
    }
    m_localXmlPath = info.absoluteFilePath();
    m_localXmlTime = info.lastModified();
    m_library = library;
    findFiles();
    kLogger.warning() << "Own rekordbox collection:" << trackCount() << "tracks," << m_matched
                      << "files found," << m_missing << "missing";
    emit libraryChanged();
}

QmlPcSyncProxy::~QmlPcSyncProxy() {
    if (serverAvailable()) {
        RekordboxFeature::setLocalCuesChangedHandler(nullptr);
    } else {
        RekordboxFeature::setGridEditedHandler(nullptr);
        RekordboxFeature::setTrackLoadHandler(nullptr);
        QmlTrackNotesProxy::setCueConflictHandler(nullptr);
    }
    stopServer();
}

QString QmlPcSyncProxy::settingsFile(const QString& name) const {
    if (!s_pConfig) {
        return QString();
    }
    return QDir(s_pConfig->getSettingsPath()).filePath(name);
}

// ============================== computer (server) ==============================

bool QmlPcSyncProxy::serverAvailable() const {
#ifdef __ANDROID__
    return false;
#else
    return true;
#endif
}

QString QmlPcSyncProxy::computerName() const {
    const QString name = QSysInfo::machineHostName();
    return name.isEmpty() ? QStringLiteral("PC") : name;
}

void QmlPcSyncProxy::setServerEnabled(bool enabled) {
    if (!serverAvailable() || enabled == m_serverEnabled) {
        return;
    }
    m_serverEnabled = enabled;
    if (s_pConfig) {
        s_pConfig->setValue(kServerKey, enabled);
    }
    if (enabled) {
        startServer();
    } else {
        stopServer();
    }
    emit serverChanged();
}

bool QmlPcSyncProxy::serverRunning() const {
    return m_pServer && m_pServer->isListening();
}

void QmlPcSyncProxy::startServer() {
    if (serverRunning()) {
        return;
    }
    m_serverError.clear();
    if (!m_pServer) {
        m_pServer = new QTcpServer(this);
        connect(m_pServer, &QTcpServer::newConnection, this, &QmlPcSyncProxy::onNewConnection);
    }
    if (!m_pServer->listen(QHostAddress::AnyIPv4, kTcpPort)) {
        m_serverError = m_pServer->errorString();
        kLogger.warning() << "Sync server does not start:" << m_serverError;
    } else {
        kLogger.info() << "Sync server listens on port" << kTcpPort;
    }
    if (!m_pDiscovery) {
        m_pDiscovery = new QUdpSocket(this);
        if (m_pDiscovery->bind(QHostAddress::AnyIPv4,
                    kUdpPort,
                    QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
            connect(m_pDiscovery,
                    &QUdpSocket::readyRead,
                    this,
                    &QmlPcSyncProxy::onDiscoveryDatagram);
        } else {
            kLogger.warning() << "Discovery port not available:" << m_pDiscovery->errorString();
        }
    }
    emit serverChanged();
}

void QmlPcSyncProxy::stopServer() {
    if (m_pServer) {
        m_pServer->close();
    }
    if (m_pDiscovery) {
        m_pDiscovery->close();
        m_pDiscovery->deleteLater();
        m_pDiscovery = nullptr;
    }
    m_pairingCode.clear();
}

QStringList QmlPcSyncProxy::addresses() const {
    // Only real network adapters (WLAN, Ethernet): not the virtual ones of WSL, Hyper-V,
    // VirtualBox or VMware, a phone cannot reach those.
    QStringList list;
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface& interface : interfaces) {
        if (!(interface.flags() & QNetworkInterface::IsUp) ||
                !(interface.flags() & QNetworkInterface::IsRunning) ||
                (interface.flags() & QNetworkInterface::IsLoopBack) ||
                interface.type() == QNetworkInterface::Virtual) {
            continue;
        }
        const QString name = interface.humanReadableName() + QLatin1Char(' ') + interface.name();
        bool isVirtual = false;
        for (const char* word : {"vEthernet", "WSL", "Hyper-V", "VirtualBox", "VMware", "Loopback"}) {
            isVirtual = isVirtual || name.contains(QLatin1String(word), Qt::CaseInsensitive);
        }
        if (isVirtual) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : interface.addressEntries()) {
            const QHostAddress address = entry.ip();
            if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLoopback() &&
                    !address.isLinkLocal()) {
                list.append(address.toString());
            }
        }
    }
    return list;
}

QString QmlPcSyncProxy::pairingCode() const {
    return pairingSecondsLeft() > 0 ? m_pairingCode : QString();
}

int QmlPcSyncProxy::pairingSecondsLeft() const {
    if (m_pairingCode.isEmpty() || !m_pairingValidUntil.isValid()) {
        return 0;
    }
    return std::max<qint64>(0, QDateTime::currentDateTimeUtc().secsTo(m_pairingValidUntil));
}

void QmlPcSyncProxy::newPairingCode() {
    m_pairingCode = QStringLiteral("%1").arg(
            QRandomGenerator::system()->bounded(1000000), 6, 10, QLatin1Char('0'));
    m_pairingValidUntil = QDateTime::currentDateTimeUtc().addSecs(kPairingSeconds);
    m_wrongCodes = 0;
    emit serverChanged();
}

QVariantList QmlPcSyncProxy::pairedDevices() const {
    QVariantList list;
    for (const QVariant& value : m_devices) {
        QVariantMap device = value.toMap();
        device.remove(QStringLiteral("token")); // never into the user interface
        list.append(device);
    }
    return list;
}

void QmlPcSyncProxy::removeDevice(const QString& id) {
    for (int i = 0; i < m_devices.size(); ++i) {
        if (m_devices.at(i).toMap().value(QStringLiteral("id")).toString() == id) {
            m_devices.removeAt(i);
            saveDevices();
            emit serverChanged();
            return;
        }
    }
}

void QmlPcSyncProxy::loadDevices() {
    const QJsonObject root = readJsonFile(settingsFile(kDevicesFile));
    m_devices = root.value(QStringLiteral("devices")).toArray().toVariantList();
}

void QmlPcSyncProxy::saveDevices() {
    QJsonObject root;
    root.insert(QStringLiteral("version"), kProtocol);
    root.insert(QStringLiteral("devices"), QJsonArray::fromVariantList(m_devices));
    writeJsonFile(settingsFile(kDevicesFile), root);
}

QStringList QmlPcSyncProxy::connectedDevices() const {
    QStringList names;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const QVariant& value : m_devices) {
        const QVariantMap device = value.toMap();
        const QDateTime last = m_lastContact.value(device.value(QStringLiteral("id")).toString());
        if (last.isValid() && last.secsTo(now) <= kConnectedSeconds) {
            names.append(device.value(QStringLiteral("name")).toString());
        }
    }
    return names;
}

QString QmlPcSyncProxy::sessionPhone() const {
    if (m_sessionDevice.isEmpty()) {
        return QString();
    }
    const QDateTime last = m_lastContact.value(m_sessionDevice);
    if (!last.isValid() || last.secsTo(QDateTime::currentDateTimeUtc()) > kConnectedSeconds) {
        return QString();
    }
    for (const QVariant& value : m_devices) {
        const QVariantMap device = value.toMap();
        if (device.value(QStringLiteral("id")).toString() == m_sessionDevice) {
            const QString name = device.value(QStringLiteral("name")).toString();
            return name.isEmpty() ? QStringLiteral("Phone") : name;
        }
    }
    return QString();
}

void QmlPcSyncProxy::startWaiting() {
    setServerEnabled(true);
    m_waiting = true;
    m_sessionDevice.clear();
    m_lastSessionPhone.clear();
    m_sessionSyncRequested = false;
    m_sessionSyncing = false;
    m_sessionResult.clear();
    emit serverChanged();
}

void QmlPcSyncProxy::stopWaiting() {
    m_waiting = false;
    m_sessionDevice.clear();
    m_lastSessionPhone.clear();
    m_sessionSyncRequested = false;
    m_sessionSyncing = false;
    emit serverChanged();
}

void QmlPcSyncProxy::requestSync() {
    if (sessionPhone().isEmpty()) {
        return;
    }
    m_sessionSyncRequested = true;
    m_sessionSyncing = true;
    m_sessionResult.clear();
    emit serverChanged();
}

QString QmlPcSyncProxy::deviceForToken(const QByteArray& token) const {
    if (token.isEmpty()) {
        return QString();
    }
    for (const QVariant& value : m_devices) {
        const QVariantMap device = value.toMap();
        if (device.value(QStringLiteral("token")).toString().toLatin1() == token) {
            return device.value(QStringLiteral("id")).toString();
        }
    }
    return QString();
}

QString QmlPcSyncProxy::xmlPath() const {
    QString path;
    if (s_pConfig) {
        path = s_pConfig->getValueString(kXmlKey);
    }
    if (path.isEmpty()) {
        path = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                       .filePath(QStringLiteral("rekordbox/rekordbox.xml"));
    }
    return QDir::fromNativeSeparators(path);
}

void QmlPcSyncProxy::setXmlPath(const QString& path) {
    if (!s_pConfig) {
        return;
    }
    QString clean = path;
    if (clean.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
        clean = QUrl(clean).toLocalFile();
    }
    s_pConfig->setValue(kXmlKey, QDir::fromNativeSeparators(clean));
    emit serverChanged();
    loadLocalCollection();
}

QVariantMap QmlPcSyncProxy::checkXml() const {
    QString error;
    const QJsonObject library = readXml(&error);
    QVariantMap result;
    result.insert(QStringLiteral("ok"), error.isEmpty());
    result.insert(QStringLiteral("error"), error);
    result.insert(QStringLiteral("tracks"),
            library.value(QStringLiteral("tracks")).toArray().size());
    int playlists = 0;
    std::function<void(const QJsonArray&)> count = [&](const QJsonArray& nodes) {
        for (const QJsonValue& node : nodes) {
            const QJsonObject object = node.toObject();
            if (object.value(QStringLiteral("folder")).toBool()) {
                count(object.value(QStringLiteral("children")).toArray());
            } else {
                ++playlists;
            }
        }
    };
    count(library.value(QStringLiteral("playlists")).toArray());
    result.insert(QStringLiteral("playlists"), playlists);
    return result;
}

// Reads rekordbox.xml (read only) into what the phone gets.
QJsonObject QmlPcSyncProxy::readXml(QString* pError) const {
    const QString path = xmlPath();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *pError = QStringLiteral("rekordbox.xml not found: ") + path;
        return {};
    }
    QXmlStreamReader xml(&file);
    QJsonArray tracks;
    QHash<QString, QString> idOfLocation;
    // Playlists: a stack of the open NODE elements.
    struct Node {
        QJsonObject object;
        QJsonArray children;
        QJsonArray trackIds;
        bool folder = false;
        bool root = false;
        int keyType = 0;
    };
    QList<Node> stack;
    QJsonArray playlists;
    bool inCollection = false;
    bool inPlaylists = false;
    QJsonObject track;
    QJsonArray cues;
    bool inTrack = false;

    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const auto name = xml.name();
            const QXmlStreamAttributes a = xml.attributes();
            if (name == QLatin1String("COLLECTION")) {
                inCollection = true;
            } else if (name == QLatin1String("PLAYLISTS")) {
                inPlaylists = true;
            } else if (inCollection && name == QLatin1String("TRACK")) {
                inTrack = true;
                cues = QJsonArray();
                track = QJsonObject();
                const QString id = a.value(QLatin1String("TrackID")).toString();
                const QString location = a.value(QLatin1String("Location")).toString();
                const QString filePath = pathOfLocation(location);
                track.insert(QStringLiteral("id"), id);
                track.insert(QStringLiteral("title"), a.value(QLatin1String("Name")).toString());
                track.insert(QStringLiteral("artist"),
                        a.value(QLatin1String("Artist")).toString());
                track.insert(QStringLiteral("album"), a.value(QLatin1String("Album")).toString());
                track.insert(QStringLiteral("genre"), a.value(QLatin1String("Genre")).toString());
                track.insert(QStringLiteral("duration"),
                        a.value(QLatin1String("TotalTime")).toInt());
                track.insert(QStringLiteral("bpm"),
                        a.value(QLatin1String("AverageBpm")).toDouble());
                track.insert(QStringLiteral("key"),
                        a.value(QLatin1String("Tonality")).toString());
                track.insert(QStringLiteral("rating"),
                        starsOfRating(a.value(QLatin1String("Rating")).toInt()));
                track.insert(QStringLiteral("comment"),
                        a.value(QLatin1String("Comments")).toString());
                track.insert(QStringLiteral("path"), filePath);
                track.insert(QStringLiteral("file"), QFileInfo(filePath).fileName());
                idOfLocation.insert(location, id);
            } else if (inTrack && name == QLatin1String("POSITION_MARK")) {
                QJsonObject cue;
                cue.insert(QStringLiteral("name"), a.value(QLatin1String("Name")).toString());
                cue.insert(QStringLiteral("type"), a.value(QLatin1String("Type")).toInt());
                cue.insert(QStringLiteral("start"), a.value(QLatin1String("Start")).toDouble());
                if (a.hasAttribute(QLatin1String("End"))) {
                    cue.insert(QStringLiteral("end"), a.value(QLatin1String("End")).toDouble());
                }
                cue.insert(QStringLiteral("num"), a.value(QLatin1String("Num")).toInt());
                cues.append(cue);
            } else if (inPlaylists && name == QLatin1String("NODE")) {
                Node node;
                node.folder = a.value(QLatin1String("Type")).toInt() == 0;
                node.root = stack.isEmpty();
                node.keyType = a.value(QLatin1String("KeyType")).toInt();
                node.object.insert(QStringLiteral("name"), a.value(QLatin1String("Name")).toString());
                node.object.insert(QStringLiteral("folder"), node.folder);
                stack.append(node);
            } else if (inPlaylists && name == QLatin1String("TRACK") && !stack.isEmpty()) {
                const QString key = a.value(QLatin1String("Key")).toString();
                // KeyType 0: the TrackID, 1: the Location.
                stack.last().trackIds.append(
                        stack.last().keyType == 1 ? idOfLocation.value(key) : key);
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const auto name = xml.name();
            if (name == QLatin1String("COLLECTION")) {
                inCollection = false;
            } else if (name == QLatin1String("PLAYLISTS")) {
                inPlaylists = false;
            } else if (inTrack && name == QLatin1String("TRACK")) {
                inTrack = false;
                if (!cues.isEmpty()) {
                    track.insert(QStringLiteral("cues"), cues);
                }
                tracks.append(track);
            } else if (inPlaylists && name == QLatin1String("NODE") && !stack.isEmpty()) {
                Node node = stack.takeLast();
                if (node.folder) {
                    node.object.insert(QStringLiteral("children"), node.children);
                } else {
                    node.object.insert(QStringLiteral("tracks"), node.trackIds);
                }
                if (node.root) {
                    playlists = node.children; // the ROOT folder itself is not shown
                } else if (!stack.isEmpty()) {
                    stack.last().children.append(node.object);
                }
            }
        }
    }
    if (xml.hasError()) {
        *pError = QStringLiteral("rekordbox.xml cannot be read: ") + xml.errorString();
        return {};
    }
    QJsonObject library;
    library.insert(QStringLiteral("protocol"), kProtocol);
    library.insert(QStringLiteral("pc"), computerName());
    library.insert(QStringLiteral("xmlModified"),
            QFileInfo(path).lastModified().toUTC().toString(Qt::ISODate));
    library.insert(QStringLiteral("tracks"), tracks);
    library.insert(QStringLiteral("playlists"), playlists);
    return library;
}

void QmlPcSyncProxy::onDiscoveryDatagram() {
    while (m_pDiscovery && m_pDiscovery->hasPendingDatagrams()) {
        QHostAddress sender;
        quint16 senderPort = 0;
        QByteArray data(static_cast<int>(m_pDiscovery->pendingDatagramSize()), Qt::Uninitialized);
        m_pDiscovery->readDatagram(data.data(), data.size(), &sender, &senderPort);
        if (!data.startsWith(kDiscoverAsk)) {
            continue;
        }
        kLogger.info() << "A phone is looking for this computer:" << sender.toString();
        const QByteArray answer = kDiscoverAnswer + ' ' + QByteArray::number(kTcpPort) + ' ' +
                computerName().toUtf8();
        m_pDiscovery->writeDatagram(answer, sender, senderPort);
    }
}

void QmlPcSyncProxy::onNewConnection() {
    while (m_pServer->hasPendingConnections()) {
        QTcpSocket* pSocket = m_pServer->nextPendingConnection();
        m_buffers.insert(pSocket, QByteArray());
        connect(pSocket, &QTcpSocket::readyRead, this, [this, pSocket]() {
            onSocketReadyRead(pSocket);
        });
        connect(pSocket, &QTcpSocket::disconnected, this, [this, pSocket]() {
            m_buffers.remove(pSocket);
            pSocket->deleteLater();
        });
        // A phone that does not finish its request in time is dropped.
        QTimer::singleShot(15000, pSocket, [pSocket]() {
            pSocket->abort();
        });
    }
}

void QmlPcSyncProxy::onSocketReadyRead(QTcpSocket* pSocket) {
    if (!m_buffers.contains(pSocket)) {
        return;
    }
    QByteArray& buffer = m_buffers[pSocket];
    buffer.append(pSocket->readAll());
    if (buffer.size() > kMaxRequestBytes) {
        reply(pSocket, 413, QJsonObject{{QStringLiteral("error"), QStringLiteral("too large")}});
        return;
    }
    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        return;
    }
    const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
    const QList<QByteArray> requestLine = lines.value(0).trimmed().split(' ');
    if (requestLine.size() < 2) {
        reply(pSocket, 400, QJsonObject{{QStringLiteral("error"), QStringLiteral("bad request")}});
        return;
    }
    QHash<QByteArray, QByteArray> headers;
    for (int i = 1; i < lines.size(); ++i) {
        const int colon = lines.at(i).indexOf(':');
        if (colon > 0) {
            headers.insert(lines.at(i).left(colon).trimmed().toLower(),
                    lines.at(i).mid(colon + 1).trimmed());
        }
    }
    const int length = headers.value("content-length").toInt();
    if (buffer.size() < headerEnd + 4 + length) {
        return; // the body is still coming
    }
    const QByteArray body = buffer.mid(headerEnd + 4, length);
    m_buffers[pSocket] = QByteArray();
    handleRequest(pSocket, requestLine.at(0), requestLine.at(1), headers, body);
}

void QmlPcSyncProxy::handleRequest(QTcpSocket* pSocket,
        const QByteArray& method,
        const QByteArray& path,
        const QHash<QByteArray, QByteArray>& headers,
        const QByteArray& body) {
    if (method == "GET" && path == "/flxxx3/hello") {
        reply(pSocket,
                200,
                QJsonObject{{QStringLiteral("app"), QStringLiteral("FLXXX3")},
                        {QStringLiteral("protocol"), kProtocol},
                        {QStringLiteral("pc"), computerName()}});
        return;
    }
    if (method == "POST" && path == "/flxxx3/pair") {
        const QJsonObject request = QJsonDocument::fromJson(body).object();
        const QString code = request.value(QStringLiteral("code")).toString().trimmed();
        if (pairingSecondsLeft() <= 0) {
            reply(pSocket,
                    403,
                    QJsonObject{{QStringLiteral("error"), QStringLiteral("no code")}});
            return;
        }
        if (code != m_pairingCode) {
            // Several wrong codes: the code becomes invalid (nobody can try them all).
            if (++m_wrongCodes >= kMaxWrongCodes) {
                m_pairingCode.clear();
                emit serverChanged();
            }
            reply(pSocket,
                    403,
                    QJsonObject{{QStringLiteral("error"), QStringLiteral("wrong code")}});
            return;
        }
        QVariantMap device;
        device.insert(QStringLiteral("id"), randomHex(8));
        device.insert(QStringLiteral("name"),
                request.value(QStringLiteral("device")).toString().left(60));
        device.insert(QStringLiteral("token"), randomHex(32));
        device.insert(QStringLiteral("paired"),
                QDateTime::currentDateTime().toString(Qt::ISODate));
        m_devices.append(device);
        saveDevices();
        m_pairingCode.clear(); // one code, one phone
        emit serverChanged();
        reply(pSocket,
                200,
                QJsonObject{{QStringLiteral("token"), device.value(QStringLiteral("token")).toString()},
                        {QStringLiteral("pc"), computerName()}});
        kLogger.info() << "Paired with" << device.value(QStringLiteral("name")).toString();
        return;
    }
    // Everything else needs a paired phone.
    QByteArray auth = headers.value("authorization");
    if (auth.startsWith("Bearer ")) {
        auth = auth.mid(7);
    }
    const QString deviceId = deviceForToken(auth);
    if (deviceId.isEmpty()) {
        reply(pSocket,
                401,
                QJsonObject{{QStringLiteral("error"), QStringLiteral("not paired")}});
        return;
    }
    if (method == "GET" && path == "/flxxx3/bye") {
        // The phone closed its "Connect to PC".
        m_lastContact.remove(deviceId);
        if (deviceId == m_sessionDevice) {
            m_sessionDevice.clear();
            m_sessionSyncRequested = false;
            m_sessionSyncing = false;
        }
        m_connected = connectedDevices();
        m_lastSessionPhone = sessionPhone();
        emit serverChanged();
        reply(pSocket, 200, QJsonObject{});
        return;
    }
    m_lastContact.insert(deviceId, QDateTime::currentDateTimeUtc());
    // "Connect phone" on the computer: the first phone that comes is the one of this session.
    if (m_waiting && sessionPhone().isEmpty()) {
        m_sessionDevice = deviceId;
        m_sessionResult.clear();
    }
    if (connectedDevices() != m_connected || sessionPhone() != m_lastSessionPhone) {
        m_connected = connectedDevices();
        m_lastSessionPhone = sessionPhone();
        emit serverChanged();
    }
    if (method == "GET" && path == "/flxxx3/ping") {
        QJsonObject answer{{QStringLiteral("pc"), computerName()}};
        if (m_sessionSyncRequested && deviceId == m_sessionDevice) {
            // "Sync now" on the computer: the phone fetches the collection.
            answer.insert(QStringLiteral("sync"), true);
            m_sessionSyncRequested = false;
        }
        reply(pSocket, 200, answer);
        return;
    }
    if (method == "GET" && path == "/flxxx3/library") {
        // The time of the last sync is kept (shown under the paired phones).
        for (int i = 0; i < m_devices.size(); ++i) {
            QVariantMap device = m_devices.at(i).toMap();
            if (device.value(QStringLiteral("id")).toString() == deviceId) {
                device.insert(QStringLiteral("lastSeen"),
                        QDateTime::currentDateTime().toString(Qt::ISODate));
                m_devices[i] = device;
            }
        }
        saveDevices();
        emit serverChanged();
        QString error;
        QJsonObject library;
        if (usesMasterDb()) {
            // The rekordbox library itself, with the changes not yet written.
            loadLocalCollection();
            library = m_library;
            QJsonObject newIds;
            for (auto it = m_newIds.constBegin(); it != m_newIds.constEnd(); ++it) {
                newIds.insert(it.key(), it.value());
            }
            library.insert(QStringLiteral("newIds"), newIds);
            addCuesForPhone(&library);
            addOldNames(&library);
            if (library.isEmpty()) {
                error = QStringLiteral("rekordbox library cannot be read");
            }
        } else {
            library = readXml(&error);
        }
        if (deviceId == m_sessionDevice) {
            m_sessionSyncing = false;
            m_sessionResult = error.isEmpty()
                    ? QStringLiteral("%1 tracks sent at %2")
                              .arg(library.value(QStringLiteral("tracks")).toArray().size())
                              .arg(QTime::currentTime().toString(QStringLiteral("HH:mm")))
                    : error;
            emit serverChanged();
        }
        if (!error.isEmpty()) {
            reply(pSocket, 500, QJsonObject{{QStringLiteral("error"), error}});
            return;
        }
        reply(pSocket, 200, library);
        return;
    }
    if (method == "POST" && path == "/flxxx3/waveforms") {
        // The waveforms of rekordbox of the tracks the phone asks for (only those changed
        // since the stamp it has).
        loadLocalCollection();
        const QJsonObject wanted = QJsonDocument::fromJson(body).object();
        const QJsonObject have = wanted.value(QStringLiteral("have")).toObject();
        // Analysed by FLXXX3 itself (an older FLXXX3 on the phone cannot read those).
        const bool own = wanted.value(QStringLiteral("own")).toBool();
        QHash<QString, QString> pathOf;
        if (own) {
            for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
                const QJsonObject track = value.toObject();
                const QString id = track.value(QStringLiteral("id")).toString();
                if (have.contains(id)) {
                    pathOf.insert(id,
                            QDir::fromNativeSeparators(
                                    track.value(QStringLiteral("path")).toString()));
                }
            }
        }
        Library* pOwnLibrary = QmlLibraryProxy::get();
        QByteArray data;
        QDataStream stream(&data, QIODevice::WriteOnly);
        QList<QPair<QString, QPair<QString, QByteArray>>> entries;
        for (auto it = have.constBegin(); it != have.constEnd(); ++it) {
            const QString known = it.value().toString();
            QString stamp;
            QByteArray waveform = RekordboxFeature::waveformForSync(it.key(), known, &stamp);
            if (own && stamp == QLatin1String("none") && pOwnLibrary &&
                    pOwnLibrary->trackCollectionManager()) {
                waveform = RekordboxFeature::ownWaveformForSync(pathOf.value(it.key()),
                        known,
                        pOwnLibrary->trackCollectionManager()->internalCollection()->database(),
                        s_pConfig,
                        &stamp);
            }
            if (stamp == known) {
                continue;
            }
            entries.append({it.key(), {stamp, waveform}});
        }
        stream << static_cast<qint32>(entries.size());
        for (const auto& entry : std::as_const(entries)) {
            stream << entry.first << entry.second.first << entry.second.second;
        }
        replyBinary(pSocket, qCompress(data));
        return;
    }
    if (method == "POST" && path == "/flxxx3/changes") {
        // Playlist changes made on the phone.
        if (!usesMasterDb()) {
            reply(pSocket,
                    409,
                    QJsonObject{{QStringLiteral("error"),
                            QStringLiteral("rekordbox library (master.db) not found on the PC")}});
            return;
        }
        loadLocalCollection();
        const QJsonArray incoming =
                QJsonDocument::fromJson(body).object().value(QStringLiteral("changes")).toArray();
        QJsonArray accepted;
        for (const QJsonValue& value : incoming) {
            const QJsonObject change = value.toObject();
            const QString uid = change.value(QStringLiteral("uid")).toString();
            if (uid.isEmpty()) {
                continue;
            }
            accepted.append(uid);
            if (m_seenUids.contains(uid)) {
                continue; // sent twice (the answer got lost)
            }
            m_seenUids.append(uid);
            QJsonObject described = change;
            described.insert(QStringLiteral("text"), describeChange(change));
            addRekordboxPlace(&described);
            applyToLibrary(change);
            m_changes.append(described);
        }
        while (m_seenUids.size() > kKeepSeenUids) {
            m_seenUids.removeFirst();
        }
        takeOwnTrackChanges();
        saveChanges();
        emit changesChanged();
        emit libraryChanged();
        reply(pSocket, 200, QJsonObject{{QStringLiteral("accepted"), accepted}});
        return;
    }
    if (method == "POST" && path == "/flxxx3/notes") {
        // Stars, comments and texts changed on the phone.
        if (!usesMasterDb()) {
            reply(pSocket,
                    409,
                    QJsonObject{{QStringLiteral("error"),
                            QStringLiteral("rekordbox library (master.db) not found on the PC")}});
            return;
        }
        const QJsonObject answer = receiveNotes(
                QJsonDocument::fromJson(body).object().value(QStringLiteral("notes")).toArray());
        if (answer.contains(QStringLiteral("error"))) {
            reply(pSocket, 500, answer);
            return;
        }
        reply(pSocket, 200, answer);
        return;
    }
    if (method == "POST" && path == "/flxxx3/grids") {
        // Beat grids changed on the phone.
        loadLocalCollection();
        reply(pSocket,
                200,
                receiveGrids(QJsonDocument::fromJson(body)
                                     .object()
                                     .value(QStringLiteral("grids"))
                                     .toArray()));
        return;
    }
    reply(pSocket, 404, QJsonObject{{QStringLiteral("error"), QStringLiteral("unknown")}});
}

void QmlPcSyncProxy::reply(QTcpSocket* pSocket, int code, const QJsonObject& body) {
    const QByteArray json = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QByteArray head = "HTTP/1.1 " + QByteArray::number(code) +
            (code == 200 ? " OK" : " Error") +
            "\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: " +
            QByteArray::number(json.size()) + "\r\nConnection: close\r\n\r\n";
    pSocket->write(head);
    pSocket->write(json);
    pSocket->disconnectFromHost();
}

void QmlPcSyncProxy::replyBinary(QTcpSocket* pSocket, const QByteArray& body) {
    const QByteArray head =
            "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " +
            QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n";
    pSocket->write(head);
    pSocket->write(body);
    pSocket->disconnectFromHost();
}

// ============================== phone (client) ==============================

void QmlPcSyncProxy::loadClient() {
    const QJsonObject root = readJsonFile(settingsFile(kClientFile));
    m_host = root.value(QStringLiteral("host")).toString();
    m_port = static_cast<quint16>(root.value(QStringLiteral("port")).toInt(kTcpPort));
    m_token = root.value(QStringLiteral("token")).toString();
    m_pcName = root.value(QStringLiteral("pc")).toString();
    m_lastSync = QDateTime::fromString(root.value(QStringLiteral("lastSync")).toString(),
            Qt::ISODate);
}

void QmlPcSyncProxy::saveClient() {
    QJsonObject root;
    root.insert(QStringLiteral("version"), kProtocol);
    root.insert(QStringLiteral("host"), m_host);
    root.insert(QStringLiteral("port"), m_port);
    root.insert(QStringLiteral("token"), m_token);
    root.insert(QStringLiteral("pc"), m_pcName);
    if (m_lastSync.isValid()) {
        root.insert(QStringLiteral("lastSync"), m_lastSync.toString(Qt::ISODate));
    }
    writeJsonFile(settingsFile(kClientFile), root);
}

void QmlPcSyncProxy::loadLibrary() {
    const QJsonObject root = readJsonFile(settingsFile(kLibraryFile));
    m_library = root.value(QStringLiteral("library")).toObject();
    m_matches.clear();
    const QJsonObject matches = root.value(QStringLiteral("matches")).toObject();
    for (auto it = matches.constBegin(); it != matches.constEnd(); ++it) {
        m_matches.insert(it.key(), it.value().toObject().toVariantMap());
    }
    m_matched = root.value(QStringLiteral("matched")).toInt();
    m_ambiguous = root.value(QStringLiteral("ambiguous")).toInt();
    m_missing = root.value(QStringLiteral("missing")).toInt();
}

bool QmlPcSyncProxy::saveLibrary() {
    QJsonObject matches;
    for (auto it = m_matches.constBegin(); it != m_matches.constEnd(); ++it) {
        matches.insert(it.key(), QJsonObject::fromVariantMap(it.value()));
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), kProtocol);
    root.insert(QStringLiteral("library"), m_library);
    root.insert(QStringLiteral("matches"), matches);
    root.insert(QStringLiteral("matched"), m_matched);
    root.insert(QStringLiteral("ambiguous"), m_ambiguous);
    root.insert(QStringLiteral("missing"), m_missing);
    return writeJsonFile(settingsFile(kLibraryFile), root);
}

QString QmlPcSyncProxy::lastSync() const {
    return m_lastSync.isValid()
            ? m_lastSync.toLocalTime().toString(QStringLiteral("dd.MM.yyyy HH:mm"))
            : QString();
}

int QmlPcSyncProxy::trackCount() const {
    return m_library.value(QStringLiteral("tracks")).toArray().size();
}

int QmlPcSyncProxy::playlistCount() const {
    int count = 0;
    std::function<void(const QJsonArray&)> walk = [&](const QJsonArray& nodes) {
        for (const QJsonValue& node : nodes) {
            const QJsonObject object = node.toObject();
            if (object.value(QStringLiteral("folder")).toBool()) {
                walk(object.value(QStringLiteral("children")).toArray());
            } else {
                ++count;
            }
        }
    };
    walk(m_library.value(QStringLiteral("playlists")).toArray());
    return count;
}

void QmlPcSyncProxy::setStatus(const QString& status, bool busy) {
    m_status = status;
    m_busy = busy;
    emit clientChanged();
}

void QmlPcSyncProxy::discover() {
    if (!m_pSearchTimer) {
        m_pSearchTimer = new QTimer(this);
        m_pSearchTimer->setSingleShot(true);
        connect(m_pSearchTimer, &QTimer::timeout, this, [this]() {
            if (m_connectState == QLatin1String("searching")) {
                // Nothing yet: ask again until the search ends (kSearchSeconds).
                tryHost(m_host, m_port);
                askForComputers();
                return;
            }
            m_searching = false;
            emit clientChanged();
        });
    }
    m_found.clear();
    m_searching = true;
    emit clientChanged();
    askForComputers();
}

void QmlPcSyncProxy::askForComputers() {
    // A new socket each time: an old one can belong to a network the phone has left (Android),
    // nothing is answered on it any more.
    if (m_pSearch) {
        m_pSearch->disconnect(this);
        m_pSearch->deleteLater();
    }
    m_pSearch = new QUdpSocket(this);
    connect(m_pSearch, &QUdpSocket::readyRead, this, &QmlPcSyncProxy::onDiscoveryAnswer);
    if (!m_pSearch->bind(QHostAddress::AnyIPv4, 0)) {
        m_searching = false;
        setStatus(QStringLiteral("Search not possible: ") + m_pSearch->errorString(), false);
        return;
    }
    // To every network of the phone (WLAN and the general broadcast address) and to the
    // computer at its last address.
    QList<QHostAddress> targets{QHostAddress::Broadcast};
    const QHostAddress lastHost(m_host);
    if (!lastHost.isNull()) {
        targets.append(lastHost);
    }
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface& interface : interfaces) {
        if (!(interface.flags() & QNetworkInterface::IsUp) ||
                (interface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : interface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol &&
                    !entry.broadcast().isNull()) {
                targets.append(entry.broadcast());
            }
        }
    }
    // Three times, a datagram can get lost in the WLAN.
    for (int round = 0; round < 3; ++round) {
        QTimer::singleShot(round * 400, this, [this, targets]() {
            for (const QHostAddress& target : targets) {
                if (m_pSearch->writeDatagram(kDiscoverAsk, target, kUdpPort) < 0) {
                    kLogger.warning() << "Search: cannot send to" << target.toString()
                                      << m_pSearch->errorString();
                }
            }
        });
    }
    m_pSearchTimer->start(2200);
}

void QmlPcSyncProxy::onDiscoveryAnswer() {
    while (m_pSearch->hasPendingDatagrams()) {
        QHostAddress sender;
        quint16 senderPort = 0;
        QByteArray data(static_cast<int>(m_pSearch->pendingDatagramSize()), Qt::Uninitialized);
        m_pSearch->readDatagram(data.data(), data.size(), &sender, &senderPort);
        if (!data.startsWith(kDiscoverAnswer)) {
            continue;
        }
        // "FLXXX3-HERE 1 <port> <name>"
        const QList<QByteArray> parts = data.split(' ');
        const QString host = QHostAddress(sender.toIPv4Address()).toString();
        bool known = false;
        for (const QVariant& value : std::as_const(m_found)) {
            known = known || value.toMap().value(QStringLiteral("host")).toString() == host;
        }
        if (known) {
            continue;
        }
        QVariantMap computer;
        computer.insert(QStringLiteral("host"), host);
        computer.insert(QStringLiteral("port"), parts.value(2).toInt());
        computer.insert(QStringLiteral("name"),
                QString::fromUtf8(parts.mid(3).join(' ')));
        m_found.append(computer);
        emit clientChanged();
        // "Connect to PC": the paired computer may have a new address.
        if (m_connectState == QLatin1String("searching") && paired()) {
            const int port = parts.value(2).toInt();
            tryHost(host, port > 0 ? static_cast<quint16>(port) : kTcpPort);
        }
    }
}

void QmlPcSyncProxy::pair(const QString& host, const QString& code, const QString& deviceName) {
    if (m_busy) {
        return;
    }
    if (!m_pNetwork) {
        m_pNetwork = new QNetworkAccessManager(this);
    }
    QString cleanHost = host.trimmed();
    quint16 port = kTcpPort;
    if (cleanHost.contains(QLatin1Char(':'))) {
        port = static_cast<quint16>(cleanHost.section(QLatin1Char(':'), 1).toInt());
        cleanHost = cleanHost.section(QLatin1Char(':'), 0, 0);
    }
    QNetworkRequest request(QUrl(QStringLiteral("http://%1:%2/flxxx3/pair").arg(cleanHost).arg(port)));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(8000);
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("code"), code.trimmed()},
                                                  {QStringLiteral("device"), deviceName}})
                                    .toJson(QJsonDocument::Compact);
    setStatus(QStringLiteral("Pairing …"), true);
    QNetworkReply* pReply = m_pNetwork->post(request, body);
    connect(pReply, &QNetworkReply::finished, this, [this, pReply, cleanHost, port]() {
        pReply->deleteLater();
        const int code = pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(pReply->readAll()).object();
        if (code == 200 && !answer.value(QStringLiteral("token")).toString().isEmpty()) {
            m_host = cleanHost;
            m_port = port;
            m_token = answer.value(QStringLiteral("token")).toString();
            m_pcName = answer.value(QStringLiteral("pc")).toString();
            saveClient();
            m_pcOnline = true;
            m_failedPings = 0;
            m_pPingTimer->start();
            setConnectState(QStringLiteral("connected"));
            setStatus(QStringLiteral("Paired with ") + m_pcName, false);
            sync();
            return;
        }
        QString message;
        const QString error = answer.value(QStringLiteral("error")).toString();
        if (error == QLatin1String("wrong code")) {
            message = QStringLiteral("Wrong code");
        } else if (error == QLatin1String("no code")) {
            message = QStringLiteral("Show a code on the PC first");
        } else if (code == 0) {
            message = QStringLiteral("PC not reachable (") + pReply->errorString() +
                    QStringLiteral(")");
        } else {
            message = QStringLiteral("Pairing failed (") + QString::number(code) +
                    QStringLiteral(")");
        }
        setStatus(message, false);
    });
}

void QmlPcSyncProxy::sync() {
    if (m_token.isEmpty() || m_host.isEmpty()) {
        setStatus(QStringLiteral("Not paired"), false);
        return;
    }
    noteCueEdits();
    if (!m_changes.isEmpty()) {
        // The playlist changes of the phone go first; then the collection comes with them.
        m_syncAfterSend = true;
        sendChanges();
        if (m_sending) {
            setStatus(QStringLiteral("Sending playlist changes …"), true);
            return;
        }
        m_syncAfterSend = false;
    }
    // Then stars, comments and texts (once per sync; their answer calls sync() again).
    if (!m_notesSent) {
        m_notesSent = true;
        if (sendNotes()) {
            setStatus(QStringLiteral("Sending stars, comments and cues …"), true);
            return;
        }
    }
    // Then the beat grids changed on the phone, before the newer ones of the computer come.
    if (!m_gridsSent) {
        m_gridsSent = true;
        if (sendGrids(true)) {
            setStatus(QStringLiteral("Sending beat grids …"), true);
            return;
        }
    }
    m_notesSent = false;
    m_gridsSent = false;
    if (!m_pNetwork) {
        m_pNetwork = new QNetworkAccessManager(this);
    }
    QNetworkRequest request(QUrl(QStringLiteral("http://%1:%2/flxxx3/library").arg(m_host).arg(m_port)));
    request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    request.setTransferTimeout(30000);
    setStatus(QStringLiteral("Getting the collection from the PC …"), true);
    QNetworkReply* pReply = m_pNetwork->get(request);
    connect(pReply, &QNetworkReply::finished, this, [this, pReply]() {
        pReply->deleteLater();
        const int code = pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray data = pReply->readAll();
        if (code == 401) {
            setStatus(QStringLiteral("The PC no longer knows this device: pair again"), false);
            return;
        }
        if (code != 200) {
            const QString error = QJsonDocument::fromJson(data)
                                          .object()
                                          .value(QStringLiteral("error"))
                                          .toString();
            setStatus(code == 0
                            ? QStringLiteral("PC not reachable. Is FLXXX3 running there "
                                             "with SYNC on?")
                            : QStringLiteral("Error from the PC: ") + error,
                    false);
            return;
        }
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            setStatus(QStringLiteral("Answer from the PC unreadable"), false);
            return;
        }
        m_library = doc.object();
        for (const QJsonValue& change : std::as_const(m_changes)) {
            applyToLibrary(change.toObject()); // not sent yet: stays visible
        }
        if (!m_library.value(QStringLiteral("pc")).toString().isEmpty()) {
            m_pcName = m_library.value(QStringLiteral("pc")).toString();
        }
        m_lastSync = QDateTime::currentDateTimeUtc();
        m_pcOnline = true;
        match();
        takePcValuesIntoNotes();
        saveLibrary();
        saveClient();
        m_doneStatus = QStringLiteral("Done: %1 tracks, %2 playlists")
                               .arg(trackCount())
                               .arg(playlistCount());
        emit libraryChanged();
        // Cues: onto the loaded tracks; those set here before they were synchronised go to
        // the computer now (once more the notes, then the collection again).
        {
            const QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
            const int before = pNotes ? pNotes->revision() : 0;
            comparePlayerCues();
            compareStoredCues();
            if (pNotes && pNotes->revision() != before && !m_cueNotesSent) {
                m_cueNotesSent = true;
                m_notesSent = true;
                m_gridsSent = true;
                if (sendNotes()) {
                    setStatus(QStringLiteral("Sending cues …"), true);
                    return;
                }
                m_notesSent = false;
                m_gridsSent = false;
            }
            m_cueNotesSent = false;
        }
        syncWaveforms();
    });
}

namespace {
QHash<QString, TrackPointer> tracksInPlayers(bool playing); // below

// The files of a track in waveformDir() (ids of tracks that are not in rekordbox: "fx:12").
QString waveformName(const QString& id) {
    return QString(id).replace(QLatin1Char(':'), QLatin1Char('_'));
}
} // namespace

QString QmlPcSyncProxy::waveformDir() const {
    const QString file = settingsFile(QStringLiteral("rekordbox_waveforms"));
    if (!file.isEmpty()) {
        QDir().mkpath(file);
    }
    return file;
}

void QmlPcSyncProxy::loadWaveformStamps() {
    if (m_waveformStampsLoaded) {
        return;
    }
    m_waveformStampsLoaded = true;
    const QDir dir(waveformDir());
    // Once: grids of rekordbox that were taken over but got lost again before the track was
    // saved (until 0.1.3) are read anew at the next load.
    const QString renewed = dir.filePath(QStringLiteral("grids.renewed"));
    if (!serverAvailable() && !QFileInfo::exists(renewed)) {
        const QStringList grids = dir.entryList({QStringLiteral("*.DAT")}, QDir::Files);
        for (const QString& grid : grids) {
            const QString base = dir.filePath(QFileInfo(grid).completeBaseName());
            if (!QFileInfo::exists(base + QStringLiteral(".OWN"))) {
                QFile marker(base + QStringLiteral(".rbnew"));
                if (!marker.open(QIODevice::WriteOnly)) {
                    kLogger.warning() << "beat grid not marked:" << marker.errorString();
                }
            }
        }
        QFile marker(renewed);
        if (!marker.open(QIODevice::WriteOnly)) {
            kLogger.warning() << "not marked:" << marker.errorString();
        }
    }
    const QJsonObject stamps = readJsonFile(waveformDir() + QStringLiteral("/stamps.json"));
    for (auto it = stamps.constBegin(); it != stamps.constEnd(); ++it) {
        m_waveformStamps.insert(it.key(), it.value().toString());
    }
}

void QmlPcSyncProxy::saveWaveformStamps() {
    QJsonObject stamps;
    for (auto it = m_waveformStamps.constBegin(); it != m_waveformStamps.constEnd(); ++it) {
        stamps.insert(it.key(), it.value());
    }
    writeJsonFile(waveformDir() + QStringLiteral("/stamps.json"), stamps);
}

// Phone: the tracks found on the phone get the waveform of rekordbox (not an own analysis).
void QmlPcSyncProxy::installWaveformLookup() {
    if (serverAvailable()) {
        return;
    }
    loadWaveformStamps();
    const QString dir = waveformDir();
    QHash<QString, QString> byPath;
    for (auto it = m_matches.constBegin(); it != m_matches.constEnd(); ++it) {
        const QString url = it.value().value(QStringLiteral("url")).toString();
        const QString stamp = m_waveformStamps.value(it.key());
        if (url.isEmpty() || stamp.isEmpty() || stamp == QLatin1String("none")) {
            continue;
        }
        byPath.insert(RekordboxFeature::localKey(QUrl(url).toLocalFile()),
                dir + QLatin1Char('/') + waveformName(it.key()));
    }
    installCueLookup();
    RekordboxFeature::setSyncedWaveformLookup([byPath](const QString& location) {
        return byPath.value(RekordboxFeature::localKey(location));
    });
    // Loaded before its analysis came: not only at the next load.
    const QHash<QString, TrackPointer> loaded = tracksInPlayers(false);
    for (const TrackPointer& pTrack : loaded) {
        if (!pTrack->getBeats() || !pTrack->getWaveform()) {
            RekordboxFeature::importDataForTrack(pTrack);
        }
    }
    // The small waveforms in the list: with the new ones.
    RekordboxFeature::forgetOwnPreviews();
    QTimer::singleShot(0, this, [this]() { emit listCuesChanged(QString()); });
}

void QmlPcSyncProxy::syncWaveforms() {
    loadWaveformStamps();
    m_waveformsPending.clear();
    const QString dir = waveformDir();
    for (auto it = m_matches.constBegin(); it != m_matches.constEnd(); ++it) {
        if (it.value().value(QStringLiteral("url")).toString().isEmpty()) {
            continue;
        }
        // Files gone (cleaned up), or taken over before the beat grid came along: fetch again.
        const QString stamp = m_waveformStamps.value(it.key());
        const QString base = dir + QLatin1Char('/') + waveformName(it.key());
        if (!stamp.isEmpty() && stamp != QLatin1String("none") &&
                (!QFileInfo::exists(base + QStringLiteral(".EXT")) ||
                        (!QFileInfo::exists(base + QStringLiteral(".DAT")) &&
                                !QFileInfo::exists(base + QStringLiteral(".nogrid"))))) {
            m_waveformStamps.remove(it.key());
        }
        m_waveformsPending.append(it.key());
    }
    m_waveformsTotal = m_waveformsPending.size();
    fetchWaveforms();
}

void QmlPcSyncProxy::fetchWaveforms() {
    constexpr int kBatch = 20;
    if (m_waveformsPending.isEmpty()) {
        saveWaveformStamps();
        installWaveformLookup();
        setStatus(m_doneStatus, false);
        return;
    }
    QJsonObject have;
    const QStringList batch = m_waveformsPending.mid(0, kBatch);
    m_waveformsPending = m_waveformsPending.mid(batch.size());
    for (const QString& id : batch) {
        have.insert(id, m_waveformStamps.value(id));
    }
    QNetworkRequest request(
            QUrl(QStringLiteral("http://%1:%2/flxxx3/waveforms").arg(m_host).arg(m_port)));
    request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(60000);
    setStatus(QStringLiteral("Waveforms from rekordbox: %1 / %2 …")
                      .arg(m_waveformsTotal - m_waveformsPending.size() - batch.size())
                      .arg(m_waveformsTotal),
            true);
    QNetworkReply* pReply = m_pNetwork->post(request,
            QJsonDocument(QJsonObject{{QStringLiteral("have"), have}, {QStringLiteral("own"), true}})
                    .toJson(QJsonDocument::Compact));
    connect(pReply, &QNetworkReply::finished, this, [this, pReply]() {
        pReply->deleteLater();
        const int code = pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray data = qUncompress(pReply->readAll());
        if (code != 200 || data.isEmpty()) {
            // An older FLXXX3 on the computer, or the connection broke: next sync again.
            m_waveformsPending.clear();
            saveWaveformStamps();
            installWaveformLookup();
            setStatus(m_doneStatus + QStringLiteral(" (waveforms: no answer from the PC)"), false);
            return;
        }
        QDataStream stream(data);
        qint32 count = 0;
        stream >> count;
        const QString dir = waveformDir();
        for (qint32 i = 0; i < count && stream.status() == QDataStream::Ok; ++i) {
            QString id;
            QString stamp;
            QByteArray waveform;
            stream >> id >> stamp >> waveform;
            if (id.isEmpty() || id.contains(QLatin1Char('/')) || id.contains(QLatin1Char('\\'))) {
                continue;
            }
            const QString base = dir + QLatin1Char('/') + waveformName(id);
            if (waveform.isEmpty()) {
                QFile::remove(base + QStringLiteral(".OWN"));
                QFile::remove(base + QStringLiteral(".ownnew"));
                QFile::remove(base + QStringLiteral(".EXT"));
                QFile::remove(base + QStringLiteral(".2EX"));
                QFile::remove(base + QStringLiteral(".DAT"));
                m_waveformStamps.insert(id, stamp);
                continue;
            }
            QByteArray ext;
            QByteArray twoEx;
            QByteArray grid;
            QString ownVersion;
            QByteArray ownGrid;
            QDataStream parts(waveform);
            qint32 ownRate = 0; // (not sent by an older FLXXX3)
            parts >> ext >> twoEx >> grid >> ownVersion >> ownGrid >> ownRate;
            double leadMs = 0.0;
            double pcOffsetMs = 0.0;
            const bool withTimes = !parts.atEnd();
            if (withTimes) {
                parts >> leadMs >> pcOffsetMs;
            }
            bool ok = !ext.isEmpty();
            // The grid of rekordbox counts (again), or rekordbox made a new one.
            QFile oldGrid(base + QStringLiteral(".DAT"));
            const bool hadGrid = oldGrid.open(QIODevice::ReadOnly);
            QFile oldLead(base + QStringLiteral(".LEAD"));
            const double leadBefore =
                    oldLead.open(QIODevice::ReadOnly) ? oldLead.readAll().toDouble() : 0.0;
            oldLead.close();
            const bool leadIsNew = std::abs(leadBefore - leadMs) >= 0.5;
            const bool gridIsNew = !grid.isEmpty() &&
                    (QFileInfo::exists(base + QStringLiteral(".OWN")) ||
                            (hadGrid && (leadIsNew || oldGrid.readAll() != grid)));
            oldGrid.close();
            // The beat grid moved in FLXXX3 on the computer: taken over at the next load.
            if (ownGrid.isEmpty()) {
                QFile::remove(base + QStringLiteral(".OWN"));
                QFile::remove(base + QStringLiteral(".ownnew"));
                if (gridIsNew) {
                    QFile marker(base + QStringLiteral(".rbnew"));
                    ok = marker.open(QIODevice::WriteOnly) && ok;
                }
            } else {
                QFile::remove(base + QStringLiteral(".rbnew"));
                QFile oldOwn(base + QStringLiteral(".OWN"));
                const QByteArray before =
                        oldOwn.open(QIODevice::ReadOnly) ? oldOwn.readAll() : QByteArray();
                oldOwn.close();
                QByteArray head;
                QDataStream headStream(&head, QIODevice::WriteOnly);
                headStream << ownVersion << ownGrid;
                if (!before.startsWith(head)) {
                    QFile::remove(base + QStringLiteral(".MOVED")); // a new one
                }
                QSaveFile own(base + QStringLiteral(".OWN"));
                if (own.open(QIODevice::WriteOnly)) {
                    QDataStream out(&own);
                    out << ownVersion << ownGrid << ownRate;
                    if (withTimes) {
                        out << pcOffsetMs;
                    }
                }
                QFile marker(base + QStringLiteral(".ownnew"));
                ok = ok && own.commit() && marker.open(QIODevice::WriteOnly);
            }
            if (std::abs(leadMs) < 0.5) {
                QFile::remove(base + QStringLiteral(".LEAD"));
            } else {
                QSaveFile lead(base + QStringLiteral(".LEAD"));
                ok = ok && lead.open(QIODevice::WriteOnly) &&
                        lead.write(QByteArray::number(leadMs, 'f', 3)) > 0 && lead.commit();
            }
            // No beat grid in rekordbox: noted (else it would be fetched at every sync).
            if (grid.isEmpty()) {
                QFile marker(base + QStringLiteral(".nogrid"));
                ok = ok && marker.open(QIODevice::WriteOnly);
            } else {
                QFile::remove(base + QStringLiteral(".nogrid"));
            }
            for (const auto& [suffix, bytes] :
                    {std::pair{QStringLiteral(".EXT"), ext},
                            std::pair{QStringLiteral(".2EX"), twoEx},
                            std::pair{QStringLiteral(".DAT"), grid}}) {
                if (bytes.isEmpty()) {
                    QFile::remove(base + suffix);
                    continue;
                }
                QSaveFile file(base + suffix);
                ok = ok && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() &&
                        file.commit();
            }
            if (ok) {
                m_waveformStamps.insert(id, stamp);
            }
        }
        if (m_waveformsPending.size() % 200 < 20) {
            saveWaveformStamps();
        }
        fetchWaveforms();
    });
}

void QmlPcSyncProxy::setConnectState(const QString& state) {
    if (state == m_connectState) {
        return;
    }
    m_connectState = state;
    emit clientChanged();
}

// Phone: the paired computer at `host`? It answers the hello with our token.
void QmlPcSyncProxy::tryHost(const QString& host, quint16 port) {
    if (host.isEmpty() || m_token.isEmpty()) {
        return;
    }
    if (!m_pNetwork) {
        m_pNetwork = new QNetworkAccessManager(this);
    }
    QNetworkRequest request(QUrl(QStringLiteral("http://%1:%2/flxxx3/ping").arg(host).arg(port)));
    request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    request.setTransferTimeout(4000);
    const int attempt = m_connectAttempt;
    QNetworkReply* pReply = m_pNetwork->get(request);
    connect(pReply, &QNetworkReply::finished, this, [this, pReply, host, port, attempt]() {
        pReply->deleteLater();
        if (attempt != m_connectAttempt || m_connectState != QLatin1String("searching")) {
            return; // an old try, or already connected
        }
        const int code = pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code == 401) {
            setStatus(QStringLiteral("The PC no longer knows this device: pair again"), false);
            m_pConnectTimer->stop();
            setConnectState(QStringLiteral("failed"));
            return;
        }
        if (code != 200) {
            return; // another computer or none: the search goes on
        }
        const QJsonObject answer = QJsonDocument::fromJson(pReply->readAll()).object();
        if (m_host != host || m_port != port) {
            m_host = host;
            m_port = port;
            saveClient();
        }
        if (!answer.value(QStringLiteral("pc")).toString().isEmpty()) {
            m_pcName = answer.value(QStringLiteral("pc")).toString();
        }
        m_pConnectTimer->stop();
        m_pcOnline = true;
        m_failedPings = 0;
        m_pPingTimer->start();
        setStatus(QString(), false);
        setConnectState(QStringLiteral("connected"));
    });
}

void QmlPcSyncProxy::connectToPc() {
    if (!m_pPingTimer || !paired()) {
        return;
    }
    ++m_connectAttempt;
    m_pPingTimer->stop();
    if (m_pNetwork) {
        // Kept connections can belong to a network that is gone.
        m_pNetwork->clearConnectionCache();
    }
    setStatus(QString(), false);
    setConnectState(QStringLiteral("searching"));
    // The last address first (quick), the home network at the same time (new address).
    tryHost(m_host, m_port);
    discover();
    m_pConnectTimer->start(kSearchSeconds * 1000);
}

void QmlPcSyncProxy::disconnectFromPc() {
    if (!m_pPingTimer) {
        return;
    }
    ++m_connectAttempt;
    m_pPingTimer->stop();
    m_pConnectTimer->stop();
    if (m_connectState == QLatin1String("connected") && m_pNetwork) {
        // The computer shows at once that the phone left.
        QNetworkRequest request(
                QUrl(QStringLiteral("http://%1:%2/flxxx3/bye").arg(m_host).arg(m_port)));
        request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
        request.setTransferTimeout(3000);
        QNetworkReply* pReply = m_pNetwork->get(request);
        connect(pReply, &QNetworkReply::finished, pReply, &QObject::deleteLater);
    }
    if (m_pcOnline) {
        m_pcOnline = false;
        emit clientChanged();
    }
    setConnectState(QStringLiteral("idle"));
}

// Phone, connected: a short hello every few seconds (the computer shows the phone as
// connected and may ask for a sync).
void QmlPcSyncProxy::ping() {
    if (m_token.isEmpty() || m_host.isEmpty()) {
        return;
    }
    if (!m_pNetwork) {
        m_pNetwork = new QNetworkAccessManager(this);
    }
    QNetworkRequest request(QUrl(QStringLiteral("http://%1:%2/flxxx3/ping").arg(m_host).arg(m_port)));
    request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    request.setTransferTimeout(4000);
    const int attempt = m_connectAttempt;
    QNetworkReply* pReply = m_pNetwork->get(request);
    connect(pReply, &QNetworkReply::finished, this, [this, pReply, attempt]() {
        pReply->deleteLater();
        if (attempt != m_connectAttempt || m_connectState != QLatin1String("connected")) {
            return;
        }
        const bool online =
                pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
        if (!online) {
            // Two misses in a row: the connection is gone.
            if (++m_failedPings >= 2) {
                m_pPingTimer->stop();
                m_pcOnline = false;
                setStatus(QStringLiteral("Connection to the PC lost"), false);
                setConnectState(QStringLiteral("failed"));
            }
            return;
        }
        m_failedPings = 0;
        const QJsonObject answer = QJsonDocument::fromJson(pReply->readAll()).object();
        if (answer.value(QStringLiteral("sync")).toBool() && !m_busy) {
            sync(); // "Sync now" on the computer
        } else if (!m_changes.isEmpty()) {
            sendChanges(); // playlist changes made while not connected
        } else if (!m_busy && QDateTime::currentMSecsSinceEpoch() >= m_gridRetryAt) {
            sendGrids(false); // beat grids changed while not connected
        }
    });
}

void QmlPcSyncProxy::unpair() {
    disconnectFromPc();
    m_token.clear();
    m_host.clear();
    m_pcName.clear();
    m_pcOnline = false;
    saveClient();
    setStatus(QString(), false);
}

// ---- tags read again ----

namespace {
constexpr int kTagsPerPart = 20;

struct FileTags {
    QString path;
    bool read = false;
    QString title;
    QString artist;
    QString album;
    QString genre;
    QString year;
    QString comment;
    CoverInfoRelative cover;
};

FileTags readFileTags(const QString& path) {
    FileTags tags;
    tags.path = path;
    const mixxx::FileInfo file(path);
    mixxx::TrackMetadata metadata;
    QImage cover;
    const auto [result, time] = SoundSourceProxy::importTrackMetadataAndCoverImageFromFile(
            mixxx::FileAccess(file), &metadata, &cover, false);
    if (result != mixxx::MetadataSource::ImportResult::Succeeded) {
        return tags;
    }
    const auto& track = metadata.getTrackInfo();
    tags.read = true;
    tags.title = track.getTitle().trimmed();
    tags.artist = track.getArtist().trimmed();
    tags.album = metadata.getAlbumInfo().getTitle().trimmed();
    tags.genre = track.getGenre().trimmed();
    tags.year = track.getYear().trimmed();
    tags.comment = track.getComment().trimmed();
    tags.cover = CoverInfoGuesser().guessCoverInfo(file, tags.album, cover);
    return tags;
}

// True: something is different now.
bool putFileTags(const TrackPointer& pTrack, const FileTags& tags) {
    bool changed = false;
    const auto put = [&changed](const QString& now, const QString& tag, const auto& set) {
        if (!tag.isEmpty() && tag != now) {
            set(tag);
            changed = true;
        }
    };
    put(pTrack->getTitle(), tags.title, [&](const QString& v) { pTrack->setTitle(v); });
    put(pTrack->getArtist(), tags.artist, [&](const QString& v) { pTrack->setArtist(v); });
    put(pTrack->getAlbum(), tags.album, [&](const QString& v) { pTrack->setAlbum(v); });
    put(pTrack->getGenre(), tags.genre, [&](const QString& v) { pTrack->updateGenre(v); });
    put(pTrack->getYear(), tags.year, [&](const QString& v) { pTrack->setYear(v); });
    if (pTrack->getComment().trimmed().isEmpty()) {
        put(QString(), tags.comment, [&](const QString& v) { pTrack->setComment(v); });
    }
    // Not over a cover file chosen by the user, and not away.
    const CoverInfoRelative now = pTrack->getCoverInfo();
    if (tags.cover.type != CoverInfo::NONE &&
            !(now.source == CoverInfo::USER_SELECTED && now.type == CoverInfo::FILE) &&
            !(now == tags.cover)) {
        pTrack->setCoverInfo(tags.cover);
        changed = true;
    }
    return changed;
}
} // namespace

void QmlPcSyncProxy::readTags(const QStringList& urls) {
    for (const QString& url : urls) {
        const QUrl parsed(url);
        const QString path = parsed.isLocalFile() ? parsed.toLocalFile() : url;
        if (!path.isEmpty() && !m_tagQueue.contains(path)) {
            m_tagQueue.append(path);
            ++m_tagsTotal;
        }
    }
    if (!m_tagsReading) {
        readNextTags();
    }
}

// ---- tag view of the computer: texts into the files, other file names ----

namespace {
QString localPathOf(const QString& url) {
    const QUrl parsed(url);
    return parsed.isLocalFile() ? parsed.toLocalFile() : url;
}

/// Why a file cannot have this name ("" if it can); `name` with its ending.
QString nameProblem(const QString& name) {
    const QString base = QFileInfo(name).completeBaseName();
    if (base.trimmed().isEmpty()) {
        return QStringLiteral("A file needs a name.");
    }
    for (const QChar c : name) {
        if (c.unicode() < 32 || QStringLiteral("\\/:*?\"<>|").contains(c)) {
            return QStringLiteral("These characters cannot be in a file name: \\ / : * ? \" < > |");
        }
    }
    static const QStringList kReserved = {QStringLiteral("con"),
            QStringLiteral("prn"),
            QStringLiteral("aux"),
            QStringLiteral("nul")};
    const QString first = name.section(QLatin1Char('.'), 0, 0).trimmed().toLower();
    if (kReserved.contains(first) ||
            (first.size() == 4 && first.at(3).isDigit() &&
                    (first.startsWith(QLatin1String("com")) ||
                            first.startsWith(QLatin1String("lpt"))))) {
        return QStringLiteral("Windows does not allow this name.");
    }
    return {};
}
} // namespace

int QmlPcSyncProxy::tagsWaiting() const {
    return static_cast<int>(m_tagJobs.size());
}

void QmlPcSyncProxy::loadTagEdits() {
    const QJsonObject root = readJsonFile(settingsFile(kTagEditsFile));
    m_tagsDone = root.value(QStringLiteral("done")).toArray();
    m_oldNames = root.value(QStringLiteral("oldNames")).toObject();
    for (const QJsonValue& value : root.value(QStringLiteral("waiting")).toArray()) {
        const QJsonObject entry = value.toObject();
        TagJob job;
        job.path = entry.value(QStringLiteral("path")).toString();
        job.fields = entry.value(QStringLiteral("fields")).toObject().toVariantMap();
        job.was = entry.value(QStringLiteral("was")).toObject().toVariantMap();
        job.undo = entry.value(QStringLiteral("undo")).toBool();
        if (!job.path.isEmpty() && !job.fields.isEmpty()) {
            m_tagJobs.append(job);
        }
    }
    if (!m_tagJobs.isEmpty()) {
        kLogger.warning() << "texts that wait for their files:" << m_tagJobs.size();
        QTimer::singleShot(10000, this, &QmlPcSyncProxy::runTagJobs);
    }
}

void QmlPcSyncProxy::saveTagEdits() {
    QJsonArray waiting;
    for (const TagJob& job : std::as_const(m_tagJobs)) {
        if (!job.fields.isEmpty()) { // (another name is given at once or not at all)
            waiting.append(QJsonObject{{QStringLiteral("path"), job.path},
                    {QStringLiteral("fields"), QJsonObject::fromVariantMap(job.fields)},
                    {QStringLiteral("was"), QJsonObject::fromVariantMap(job.was)},
                    {QStringLiteral("undo"), job.undo}});
        }
    }
    while (m_tagsDone.size() > kKeepTagEdits) {
        m_tagsDone.removeFirst();
    }
    writeJsonFile(settingsFile(kTagEditsFile),
            QJsonObject{{QStringLiteral("waiting"), waiting},
                    {QStringLiteral("done"), m_tagsDone},
                    {QStringLiteral("oldNames"), m_oldNames}});
}

void QmlPcSyncProxy::writeTags(
        const QString& url, const QVariantMap& fields, const QVariantMap& was) {
    TagJob job;
    job.path = QDir::cleanPath(localPathOf(url));
    job.fields = fields;
    job.was = was;
    if (job.path.isEmpty() || fields.isEmpty()) {
        return;
    }
    if (!flxTagsWritable(job.path)) {
        emit tagEditFailed(QFileInfo(job.path).fileName(),
                QStringLiteral("this kind of file has no tags FLXXX3 can write"));
        return;
    }
    m_tagJobs.append(job);
    saveTagEdits();
    emit tagEditsChanged();
    runTagJobs();
}

QString QmlPcSyncProxy::renameFile(const QString& url, const QString& name) {
    TagJob job;
    job.path = QDir::cleanPath(localPathOf(url));
    const QFileInfo file(job.path);
    if (!file.exists()) {
        return QStringLiteral("The file is not there.");
    }
    // (Windows drops dots and spaces at the end.)
    QString base = name.trimmed();
    const QString suffix = file.suffix().isEmpty() ? QString() : QLatin1Char('.') + file.suffix();
    if (!suffix.isEmpty() && base.endsWith(suffix, Qt::CaseInsensitive)) {
        base.chop(suffix.size());
    }
    base = base.trimmed();
    const QString problem = nameProblem(base + suffix);
    if (!problem.isEmpty()) {
        return problem;
    }
    job.to = file.absolutePath() + QLatin1Char('/') + base + suffix;
    if (job.to == job.path) {
        return {};
    }
    if (job.to.size() > 255) {
        return QStringLiteral("The name is too long.");
    }
    if (QFileInfo::exists(job.to) &&
            RekordboxFeature::localKey(job.to) != RekordboxFeature::localKey(job.path)) {
        return QStringLiteral("A file with this name is there already.");
    }
    if (PlayerInfo::instance().isFileLoaded(job.path)) {
        emit tagFileInPreview();
        if (PlayerInfo::instance().isFileLoaded(job.path)) {
            return QStringLiteral(
                    "This song is loaded. Load another one into the deck, then rename the file.");
        }
    }
    m_tagJobs.append(job);
    emit tagEditsChanged();
    runTagJobs();
    return {};
}

QVariantMap QmlPcSyncProxy::undoTagEdit() {
    if (m_tagWriting) {
        return {{QStringLiteral("busy"), true}};
    }
    // Not in its file yet: it just does not go there.
    for (int i = static_cast<int>(m_tagJobs.size()) - 1; i >= 0; --i) {
        if (m_tagJobs.at(i).undo || m_tagJobs.at(i).fields.isEmpty()) {
            continue;
        }
        const TagJob job = m_tagJobs.takeAt(i);
        saveTagEdits();
        emit tagEditsChanged();
        return {{QStringLiteral("url"), QUrl::fromLocalFile(job.path).toString()},
                {QStringLiteral("fields"), job.was}};
    }
    if (m_tagsDone.isEmpty()) {
        return {};
    }
    const QJsonObject edit = m_tagsDone.last().toObject();
    TagJob job;
    job.undo = true;
    job.path = edit.value(QStringLiteral("path")).toString();
    const QString name = edit.value(QStringLiteral("name")).toString();
    if (!name.isEmpty()) {
        job.to = QFileInfo(job.path).absolutePath() + QLatin1Char('/') + name;
        if (PlayerInfo::instance().isFileLoaded(job.path)) {
            emit tagFileInPreview();
        }
        if (PlayerInfo::instance().isFileLoaded(job.path)) {
            emit tagEditFailed(QFileInfo(job.path).fileName(),
                    QStringLiteral("the song is loaded, its old name cannot come back now"));
            return {};
        }
    } else {
        job.fields = edit.value(QStringLiteral("before")).toObject().toVariantMap();
    }
    m_tagsDone.removeLast();
    m_tagJobs.append(job);
    saveTagEdits();
    emit tagEditsChanged();
    const QVariantMap result{{QStringLiteral("url"), QUrl::fromLocalFile(job.path).toString()},
            {QStringLiteral("fields"),
                    edit.value(QStringLiteral("was")).toObject().toVariantMap()}};
    runTagJobs();
    return result;
}

// One after the other. A loaded song is held open by its deck (Windows): its texts wait.
void QmlPcSyncProxy::runTagJobs() {
    if (m_tagWriting || m_tagJobs.isEmpty()) {
        return;
    }
    if (!m_pTagTimer) {
        m_pTagTimer = new QTimer(this);
        m_pTagTimer->setSingleShot(true);
        m_pTagTimer->setInterval(3000);
        connect(m_pTagTimer, &QTimer::timeout, this, &QmlPcSyncProxy::runTagJobs);
    }
    int next = -1;
    bool inPreview = false;
    const auto loaded = PlayerInfo::instance().getLoadedTracks();
    for (int i = 0; i < m_tagJobs.size() && next < 0; ++i) {
        const QString key = RekordboxFeature::localKey(m_tagJobs.at(i).path);
        bool preview = false;
        bool deck = false;
        for (auto it = loaded.cbegin(); it != loaded.cend(); ++it) {
            if (it.value() && RekordboxFeature::localKey(it.value()->getLocation()) == key) {
                (it.key().startsWith(QLatin1String("[PreviewDeck")) ? preview : deck) = true;
            }
        }
        if (!deck && !preview) {
            next = i;
        } else if (!deck) {
            inPreview = true;
        }
    }
    if (next < 0) {
        if (inPreview) {
            emit tagFileInPreview();
        }
        m_pTagTimer->start();
        return;
    }
    const TagJob job = m_tagJobs.takeAt(next);
    if (job.fields.isEmpty()) {
        const QString error = renameNow(job);
        if (error.isEmpty()) {
            tagJobDone(job, {});
        } else {
            tagJobFailed(job, error);
        }
        QTimer::singleShot(0, this, &QmlPcSyncProxy::runTagJobs);
        return;
    }
    m_tagWriting = true;
    QMap<QString, QString> fields;
    for (auto it = job.fields.cbegin(); it != job.fields.cend(); ++it) {
        fields.insert(it.key(), it.value().toString());
    }
    auto* pWatcher = new QFutureWatcher<FlxTagResult>(this);
    connect(pWatcher, &QFutureWatcherBase::finished, this, [this, pWatcher, job]() {
        pWatcher->deleteLater();
        m_tagWriting = false;
        const FlxTagResult result = pWatcher->result();
        if (result.ok) {
            tagJobDone(job, result.before);
        } else {
            tagJobFailed(job, result.error);
        }
        runTagJobs();
    });
    const QString path = job.path;
    pWatcher->setFuture(QtConcurrent::run([path, fields]() {
        return flxWriteTags(path, fields);
    }));
}

void QmlPcSyncProxy::tagJobDone(const TagJob& job, const QMap<QString, QString>& before) {
    if (!job.undo) {
        QJsonObject edit{{QStringLiteral("path"), job.to.isEmpty() ? job.path : job.to},
                {QStringLiteral("time"),
                        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))}};
        if (!job.to.isEmpty()) {
            edit.insert(QStringLiteral("name"), QFileInfo(job.path).fileName());
        } else {
            QJsonObject old;
            for (auto it = before.cbegin(); it != before.cend(); ++it) {
                old.insert(it.key(), it.value());
            }
            edit.insert(QStringLiteral("before"), old);
            edit.insert(QStringLiteral("after"), QJsonObject::fromVariantMap(job.fields));
            edit.insert(QStringLiteral("was"), QJsonObject::fromVariantMap(job.was));
        }
        m_tagsDone.append(edit);
    }
    saveTagEdits();
    kLogger.warning() << (job.undo ? "tag edit taken back:" : "tag edit in the file:")
                      << (job.to.isEmpty() ? QStringList(job.fields.keys()).join(QLatin1Char(' '))
                                           : QStringLiteral("name"))
                      << QFileInfo(job.path).fileName();
    emit tagEditsChanged();
}

void QmlPcSyncProxy::tagJobFailed(TagJob job, const QString& error) {
    if (!job.fields.isEmpty() && ++job.tries < kTagTries && QFileInfo::exists(job.path)) {
        // A virus scanner or the analysis may just read it: again in a moment.
        m_tagJobs.append(job);
        if (m_pTagTimer) {
            m_pTagTimer->start();
        }
        m_tagWriting = true;
        QTimer::singleShot(1000, this, [this]() {
            m_tagWriting = false;
            runTagJobs();
        });
        return;
    }
    saveTagEdits();
    kLogger.warning() << "tag edit not in the file:" << job.path << error;
    emit tagEditsChanged();
    emit tagEditFailed(QFileInfo(job.path).fileName(), error);
}

QString QmlPcSyncProxy::renameNow(const TagJob& job) {
    QFile file(job.path);
    if (!file.rename(job.to)) {
        return file.errorString();
    }
    QStringList ids;
    QString title;
    const QString key = RekordboxFeature::localKey(job.path);
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        if (RekordboxFeature::localKey(track.value(QStringLiteral("path")).toString()) == key) {
            ids.append(track.value(QStringLiteral("id")).toString());
            title = track.value(QStringLiteral("title")).toString();
        }
    }
    // A phone still has the file under this name (see match()).
    QJsonArray names = m_oldNames.value(key).toArray();
    const QString oldName = QFileInfo(job.path).fileName();
    if (!names.contains(oldName)) {
        names.append(oldName);
    }
    m_oldNames.insert(key, names);
    fileMovesDone({FileMove{ids, title, job.path, job.to}});
    m_collectChanges = true;
    for (const QString& id : std::as_const(ids)) {
        if (!id.startsWith(QLatin1String("fx:"))) {
            addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("moveFile")},
                    {QStringLiteral("renamed"), true},
                    {QStringLiteral("track"), id},
                    {QStringLiteral("from"), job.path},
                    {QStringLiteral("to"), job.to}});
        }
    }
    m_collectChanges = false;
    changesAdded();
    return {};
}

// Files renamed in FLXXX3 that rekordbox still looks for under their old name (until EXPORT).
void QmlPcSyncProxy::applyRenames(QJsonObject* pLibrary) const {
    QHash<QString, QString> pathOf; // track -> its file now
    for (const QJsonValue& value : m_changes) {
        const QJsonObject change = value.toObject();
        if (change.value(QStringLiteral("op")).toString() == QLatin1String("moveFile")) {
            pathOf.insert(change.value(QStringLiteral("track")).toString(),
                    change.value(QStringLiteral("to")).toString());
        }
    }
    if (pathOf.isEmpty()) {
        return;
    }
    QJsonArray tracks = pLibrary->value(QStringLiteral("tracks")).toArray();
    for (int i = 0; i < tracks.size(); ++i) {
        QJsonObject track = tracks.at(i).toObject();
        const QString path = pathOf.value(track.value(QStringLiteral("id")).toString());
        if (!path.isEmpty() && QFileInfo::exists(path)) {
            track.insert(QStringLiteral("path"), path);
            track.insert(QStringLiteral("file"), QFileInfo(path).fileName());
            tracks[i] = track;
        }
    }
    pLibrary->insert(QStringLiteral("tracks"), tracks);
}

void QmlPcSyncProxy::addOldNames(QJsonObject* pLibrary) const {
    if (m_oldNames.isEmpty() || pLibrary->isEmpty()) {
        return;
    }
    QJsonArray tracks = pLibrary->value(QStringLiteral("tracks")).toArray();
    for (int i = 0; i < tracks.size(); ++i) {
        QJsonObject track = tracks.at(i).toObject();
        const QJsonValue names = m_oldNames.value(
                RekordboxFeature::localKey(track.value(QStringLiteral("path")).toString()));
        if (names.isArray()) {
            track.insert(QStringLiteral("oldFiles"), names);
            tracks[i] = track;
        }
    }
    pLibrary->insert(QStringLiteral("tracks"), tracks);
}

void QmlPcSyncProxy::readNextTags() {
    const QStringList part = m_tagQueue.mid(0, kTagsPerPart);
    m_tagQueue = m_tagQueue.mid(part.size());
    m_tagsReading = !part.isEmpty();
    if (part.isEmpty()) {
        m_tagsTotal = 0;
        return;
    }
    auto* pWatcher = new QFutureWatcher<QList<FileTags>>(this);
    connect(pWatcher, &QFutureWatcherBase::finished, this, [this, pWatcher]() {
        pWatcher->deleteLater();
        Library* pLibrary = QmlLibraryProxy::get();
        QVariantList tracks;
        int failed = 0;
        bool yearChanged = false;
        const QList<FileTags> read = pWatcher->result();
        for (const FileTags& tags : read) {
            if (!tags.read) {
                ++failed;
                kLogger.warning() << "tags not read:" << tags.path;
                continue;
            }
            bool changed = false;
            const TrackPointer pTrack = pLibrary && pLibrary->trackCollectionManager()
                    ? pLibrary->trackCollectionManager()->getTrackByRef(
                              TrackRef::fromFilePath(tags.path))
                    : TrackPointer();
            if (pTrack) {
                const QString year = pTrack->getYear();
                changed = putFileTags(pTrack, tags);
                if (changed) {
                    pLibrary->trackCollectionManager()->saveTrack(pTrack);
                }
                if (serverAvailable() && pTrack->getYear() != year) {
                    // (The year of a rekordbox track comes from rekordbox.)
                    const QString id = QStringLiteral("fx:") + pTrack->getId().toString();
                    yearChanged |= applyToLibrary(QJsonObject{
                            {QStringLiteral("op"), QStringLiteral("field")},
                            {QStringLiteral("track"), id},
                            {QStringLiteral("field"), QStringLiteral("year")},
                            {QStringLiteral("value"), yearOf(pTrack->getYear())}});
                }
            }
            tracks.append(QVariantMap{
                    {QStringLiteral("url"), QUrl::fromLocalFile(tags.path).toString()},
                    {QStringLiteral("title"), tags.title},
                    {QStringLiteral("artist"), tags.artist},
                    {QStringLiteral("album"), tags.album},
                    {QStringLiteral("genre"), tags.genre},
                    {QStringLiteral("comment"), tags.comment},
                    {QStringLiteral("changed"), changed}});
        }
        const int total = m_tagsTotal;
        const int done = total - static_cast<int>(m_tagQueue.size());
        emit tagsRead(tracks, failed, done, total);
        if (yearChanged) {
            emit libraryChanged();
        }
        if (done == total) {
            kLogger.warning() << "tags read again:" << total << "files";
            if (!serverAvailable()) {
                rematch(); // the songs only on this phone, with their new texts
            }
        }
        readNextTags();
    });
    pWatcher->setFuture(QtConcurrent::run([part]() {
        QList<FileTags> read;
        for (const QString& path : part) {
            read.append(readFileTags(path));
        }
        return read;
    }));
}

void QmlPcSyncProxy::rematch() {
    match();
    saveLibrary();
    emit libraryChanged();
}

// Finds the tracks of the computer among the files of the phone.
void QmlPcSyncProxy::match() {
    m_matches.clear();
    m_phoneOnly = QJsonArray();
    m_matched = 0;
    m_ambiguous = 0;
    m_missing = 0;
    // Files taken out of FLXXX3 (library check): not in the library, not matched.
    QSet<QString> hidden;
    for (const QJsonValue& value :
            readJsonFile(settingsFile(kHiddenFilesFile)).value(QStringLiteral("files")).toArray()) {
        hidden.insert(value.toString());
    }
    // The files of the music folders with what the phone knows of them (for the tracks the
    // computer does not know).
    QList<QJsonObject> folderFiles;

    struct Local {
        QString path;
        double duration;
    };
    QMultiHash<QString, Local> byName;
    QMultiHash<QString, Local> byTags;
    int localRows = 0;
    const auto addLocal = [&](const QString& artist,
                                  const QString& title,
                                  double duration,
                                  const QString& path) {
        const Local local{path, duration};
        const QString name = normalized(QFileInfo(path).completeBaseName());
        if (!name.isEmpty()) {
            byName.insert(name, local);
        }
        const QString tags = normalized(artist) + QLatin1Char('|') + normalized(title);
        if (tags.size() > 1) {
            byTags.insert(tags, local);
        }
        ++localRows;
    };
    Library* pLibrary = QmlLibraryProxy::get();
    if (pLibrary && pLibrary->trackCollectionManager() &&
            pLibrary->trackCollectionManager()->internalCollection()) {
        const QSqlDatabase database =
                pLibrary->trackCollectionManager()->internalCollection()->database();
        // 1. Files of the music folders (the Mixxx library).
        QSqlQuery query(database);
        query.setForwardOnly(true);
        if (query.exec(QStringLiteral(
                    "SELECT library.artist, library.title, library.duration, "
                    "track_locations.location, library.album, library.genre, library.bpm, "
                    "library.key, library.rating, library.comment, library.datetime_added, "
                    "library.year, library.keys_sub_version FROM library JOIN "
                    "track_locations ON library.location = track_locations.id "
                    "WHERE COALESCE(library.mixxx_deleted, 0) = 0 "
                    "AND COALESCE(track_locations.fs_deleted, 0) = 0"))) {
            while (query.next()) {
                const QString path = query.value(3).toString();
                if (hidden.contains(RekordboxFeature::localKey(path))) {
                    continue;
                }
                addLocal(query.value(0).toString(),
                        query.value(1).toString(),
                        query.value(2).toDouble(),
                        path);
                QJsonObject track;
                const QString title = query.value(1).toString();
                track.insert(QStringLiteral("id"), QStringLiteral("ph:") + path);
                track.insert(QStringLiteral("title"),
                        title.isEmpty() ? QFileInfo(path).completeBaseName() : title);
                track.insert(QStringLiteral("artist"), query.value(0).toString());
                track.insert(QStringLiteral("album"), query.value(4).toString());
                track.insert(QStringLiteral("genre"), query.value(5).toString());
                track.insert(QStringLiteral("duration"),
                        static_cast<qint64>(std::lround(query.value(2).toDouble())));
                track.insert(QStringLiteral("bpm"), query.value(6).toDouble());
                track.insert(QStringLiteral("key"), query.value(7).toString());
                if (query.value(12).toString().contains(kUnsureKey)) {
                    track.insert(QStringLiteral("keyUnsure"), true);
                }
                track.insert(QStringLiteral("rating"), std::clamp(query.value(8).toInt(), 0, 5));
                track.insert(QStringLiteral("comment"), query.value(9).toString());
                track.insert(QStringLiteral("path"), path);
                track.insert(QStringLiteral("file"), QFileInfo(path).fileName());
                track.insert(QStringLiteral("added"), query.value(10).toString());
                track.insert(QStringLiteral("year"), yearOf(query.value(11).toString()));
                track.insert(QStringLiteral("created"), createdText(path));
                track.insert(QStringLiteral("own"), true);
                track.insert(QStringLiteral("phone"), true);
                folderFiles.append(track);
            }
        } else {
            kLogger.warning() << "Local tracks cannot be read" << query.lastError().text();
        }
        const int fromLibrary = localRows;
        // 2. Folders and sticks with a Rekordbox export (read like a stick). Only files that
        // are there now: a stick that was read once stays in the table after it is pulled.
        QSqlQuery rekordbox(database);
        rekordbox.setForwardOnly(true);
        if (rekordbox.exec(QStringLiteral(
                    "SELECT artist, title, duration, location FROM rekordbox_library "
                    "WHERE analyze_path IS NOT NULL"))) {
            QSet<QString> seen;
            while (rekordbox.next()) {
                const QString path = rekordbox.value(3).toString();
                if (path.isEmpty() || seen.contains(path) || !QFileInfo::exists(path)) {
                    continue;
                }
                seen.insert(path);
                addLocal(rekordbox.value(0).toString(),
                        rekordbox.value(1).toString(),
                        rekordbox.value(2).toDouble(),
                        path);
            }
        }
        kLogger.warning() << "Local files for matching:" << fromLibrary << "from the library,"
                          << (localRows - fromLibrary) << "from Rekordbox exports";
        if (!byName.isEmpty()) {
            kLogger.warning() << "Example of a local name:" << byName.constBegin().key()
                              << byName.constBegin().value().path;
        }
    } else {
        kLogger.warning() << "No library for matching";
    }

    const auto fitting = [](const QList<Local>& candidates, double duration) {
        QList<Local> result;
        for (const Local& local : candidates) {
            if (duration <= 0 || local.duration <= 0 ||
                    std::abs(local.duration - duration) <= kLengthTolerance) {
                result.append(local);
            }
        }
        return result;
    };

    const QJsonArray tracks = m_library.value(QStringLiteral("tracks")).toArray();
    if (!tracks.isEmpty()) {
        const QString file = tracks.first().toObject().value(QStringLiteral("file")).toString();
        kLogger.warning() << "Example of a computer name:"
                          << normalized(QFileInfo(file).completeBaseName()) << file;
    }
    QSet<QString> usedPaths;
    for (const QJsonValue& value : tracks) {
        const QJsonObject track = value.toObject();
        const QString id = track.value(QStringLiteral("id")).toString();
        const double duration = track.value(QStringLiteral("duration")).toDouble();
        QVariantMap match;
        const QString name = normalized(
                QFileInfo(track.value(QStringLiteral("file")).toString()).completeBaseName());
        QList<Local> found = name.isEmpty() ? QList<Local>() : fitting(byName.values(name), duration);
        QString how = QStringLiteral("name");
        // Renamed on the computer: the file here still has one of its earlier names.
        const QJsonArray oldNames = track.value(QStringLiteral("oldFiles")).toArray();
        for (int i = static_cast<int>(oldNames.size()) - 1; found.isEmpty() && i >= 0; --i) {
            const QString old =
                    normalized(QFileInfo(oldNames.at(i).toString()).completeBaseName());
            found = old.isEmpty() ? QList<Local>() : fitting(byName.values(old), duration);
        }
        if (found.isEmpty()) {
            const QString tags = normalized(track.value(QStringLiteral("artist")).toString()) +
                    QLatin1Char('|') + normalized(track.value(QStringLiteral("title")).toString());
            found = tags.size() > 1 ? fitting(byTags.values(tags), duration) : QList<Local>();
            how = QStringLiteral("tags");
        }
        // The same file can come through both lists: count files, not hits.
        QStringList paths;
        for (const Local& local : std::as_const(found)) {
            if (!paths.contains(local.path)) {
                paths.append(local.path);
            }
            usedPaths.insert(local.path);
        }
        if (paths.size() == 1) {
            match.insert(QStringLiteral("url"), QUrl::fromLocalFile(paths.first()).toString());
            match.insert(QStringLiteral("match"), how);
            ++m_matched;
        } else if (paths.size() > 1) {
            // The same song more than once on this device: play the file with the closest
            // length (then the first by path), the others show up in "Find duplicates".
            QString best;
            double bestGap = std::numeric_limits<double>::max();
            std::sort(paths.begin(), paths.end(), [](const QString& a, const QString& b) {
                return a.compare(b, Qt::CaseInsensitive) < 0;
            });
            for (const QString& path : std::as_const(paths)) {
                double gap = 0;
                for (const Local& local : std::as_const(found)) {
                    if (local.path == path && duration > 0 && local.duration > 0) {
                        gap = std::abs(local.duration - duration);
                    }
                }
                if (gap < bestGap) {
                    bestGap = gap;
                    best = path;
                }
            }
            match.insert(QStringLiteral("url"), QUrl::fromLocalFile(best).toString());
            match.insert(QStringLiteral("match"), QStringLiteral("ambiguous"));
            match.insert(QStringLiteral("candidates"), paths);
            ++m_ambiguous;
        } else {
            match.insert(QStringLiteral("match"), QStringLiteral("missing"));
            ++m_missing;
        }
        m_matches.insert(id, match);
    }
    // Phone: the files of the music folders the computer does not know are in the library
    // too (like the own tracks of FLXXX3 on the computer).
    if (!serverAvailable()) {
        for (const QJsonObject& track : std::as_const(folderFiles)) {
            if (!usedPaths.contains(track.value(QStringLiteral("path")).toString())) {
                m_phoneOnly.append(track);
            }
        }
    }
    kLogger.warning() << "Matched" << m_matched << "ambiguous" << m_ambiguous << "missing"
                      << m_missing << "only on this device" << m_phoneOnly.size();
    installWaveformLookup();
}

QVariantList QmlPcSyncProxy::playlistTree() const {
    const QSet<QString> known = knownTrackIds(m_library);
    std::function<QVariantList(const QJsonArray&, const QString&)> walk =
            [&](const QJsonArray& nodes, const QString& prefix) {
                QVariantList list;
                for (int i = 0; i < nodes.size(); ++i) {
                    const QJsonObject object = nodes.at(i).toObject();
                    const QString path = prefix.isEmpty()
                            ? QString::number(i)
                            : prefix + QLatin1Char('/') + QString::number(i);
                    QVariantMap node;
                    node.insert(QStringLiteral("name"), object.value(QStringLiteral("name")).toString());
                    node.insert(QStringLiteral("id"), object.value(QStringLiteral("id")).toString());
                    node.insert(QStringLiteral("path"), path);
                    const bool folder = object.value(QStringLiteral("folder")).toBool();
                    node.insert(QStringLiteral("folder"), folder);
                    if (folder) {
                        const QVariantList children =
                                walk(object.value(QStringLiteral("children")).toArray(), path);
                        node.insert(QStringLiteral("children"), children);
                        node.insert(QStringLiteral("count"), children.size());
                    } else {
                        node.insert(QStringLiteral("count"), shownTrackCount(object, known));
                    }
                    list.append(node);
                }
                return list;
            };
    return walk(m_library.value(QStringLiteral("playlists")).toArray(), QString());
}

QVariantList QmlPcSyncProxy::playlistTracks(const QString& path) const {
    const QJsonArray tracks = m_library.value(QStringLiteral("tracks")).toArray();
    QHash<QString, int> indexOfId;
    for (int i = 0; i < tracks.size(); ++i) {
        indexOfId.insert(tracks.at(i).toObject().value(QStringLiteral("id")).toString(), i);
    }
    QStringList ids;
    if (path.isEmpty()) {
        // All tracks: those of the music folders (rekordbox tracks elsewhere are only in
        // the playlists).
        for (const QJsonValue& value : tracks) {
            const QJsonObject track = value.toObject();
            if (!track.value(QStringLiteral("outside")).toBool()) {
                ids.append(track.value(QStringLiteral("id")).toString());
            }
        }
    } else if (path.startsWith(QStringLiteral("id:"))) {
        // A playlist by its id ("id:<id>"): stays the same when others come or go.
        QJsonArray playlists = m_library.value(QStringLiteral("playlists")).toArray();
        const QString id = resolvePlaylistId(path.mid(3));
        QJsonObject node;
        editPlaylistNode(playlists, id, [&](QJsonArray& nodes, int index) {
            node = nodes.at(index).toObject();
        });
        collectTracks(node, &ids);
    } else {
        QJsonArray nodes = m_library.value(QStringLiteral("playlists")).toArray();
        QJsonObject node;
        const QStringList steps = path.split(QLatin1Char('/'));
        for (const QString& step : steps) {
            node = nodes.at(step.toInt()).toObject();
            nodes = node.value(QStringLiteral("children")).toArray();
        }
        collectTracks(node, &ids);
    }
    QVariantList list;
    for (const QString& id : std::as_const(ids)) {
        const int index = indexOfId.value(id, -1);
        if (index < 0) {
            continue;
        }
        QVariantMap track = tracks.at(index).toObject().toVariantMap();
        track.remove(QStringLiteral("cues"));
        if (serverAvailable()) {
            const double ownBpm = track.value(QStringLiteral("ownBpm")).toDouble();
            const QString ownKey = track.value(QStringLiteral("ownKey")).toString();
            if (ownBpm > 0) {
                track.insert(QStringLiteral("bpm"), ownBpm);
            }
            if (!ownKey.isEmpty()) {
                track.insert(QStringLiteral("key"), ownKey);
            }
        }
        const QVariantMap match = m_matches.value(id);
        track.insert(QStringLiteral("url"), match.value(QStringLiteral("url")).toString());
        track.insert(QStringLiteral("match"),
                match.value(QStringLiteral("match"), QStringLiteral("missing")).toString());
        list.append(track);
    }
    if (path.isEmpty()) {
        for (const QJsonValue& value : std::as_const(m_phoneOnly)) {
            QVariantMap track = value.toObject().toVariantMap();
            track.insert(QStringLiteral("url"),
                    QUrl::fromLocalFile(track.value(QStringLiteral("path")).toString()).toString());
            track.insert(QStringLiteral("match"), QStringLiteral("own"));
            list.append(track);
        }
    }
    return list;
}

void QmlPcSyncProxy::sendFolderTrackInfo() {
    const QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    if (pNotes && !m_folderInfoNotes) {
        m_folderInfoNotes = true;
        connect(pNotes,
                &QmlTrackNotesProxy::changed,
                m_pFolderInfoTimer,
                qOverload<>(&QTimer::start));
    }
    QHash<QString, RekordboxFeature::FolderTrackInfo> list;
    const QJsonArray tracks = m_library.value(QStringLiteral("tracks")).toArray();
    for (const QJsonValue& value : tracks) {
        const QJsonObject track = value.toObject();
        const QString url = m_matches.value(track.value(QStringLiteral("id")).toString())
                                    .value(QStringLiteral("url"))
                                    .toString();
        if (url.isEmpty()) {
            continue;
        }
        const QVariantMap note = pNotes ? pNotes->note(url) : QVariantMap();
        const QVariantMap fields = note.value(QStringLiteral("fields")).toMap();
        // As the lists of the player show it: what was changed there comes first.
        const auto text = [&](const QString& name) {
            return fields.contains(name) ? fields.value(name).toString()
                                         : track.value(name).toString();
        };
        RekordboxFeature::FolderTrackInfo info;
        info.title = text(QStringLiteral("title"));
        info.artist = text(QStringLiteral("artist"));
        info.album = text(QStringLiteral("album"));
        info.genre = text(QStringLiteral("genre"));
        info.comment = note.contains(QStringLiteral("comment"))
                ? note.value(QStringLiteral("comment")).toString()
                : track.value(QStringLiteral("comment")).toString();
        info.rating = note.contains(QStringLiteral("rating"))
                ? note.value(QStringLiteral("rating")).toInt()
                : track.value(QStringLiteral("rating")).toInt();
        info.year = track.value(QStringLiteral("year")).toInt();
        // Analysed again in FLXXX3: its values (as playlistTracks()).
        const double ownBpm = track.value(QStringLiteral("ownBpm")).toDouble();
        const QString ownKey = track.value(QStringLiteral("ownKey")).toString();
        info.bpm = ownBpm > 0 ? ownBpm : track.value(QStringLiteral("bpm")).toDouble();
        info.key = !ownKey.isEmpty() ? ownKey : track.value(QStringLiteral("key")).toString();
        list.insert(RekordboxFeature::localKey(QUrl(url).toLocalFile()), info);
    }
    if (list.isEmpty()) {
        return;
    }
    RekordboxFeature::setFolderTrackInfo(std::move(list));
    if (!m_folderInfoSent) {
        // The list can be on the screen before the library was read: its small waveforms once
        // more, now with the analysis and the cues of rekordbox.
        m_folderInfoSent = true;
        RekordboxFeature::forgetOwnPreviews();
        emit listCuesChanged(QString());
    }
}

void QmlPcSyncProxy::showInDjLibrary(const QString& path) const {
    QVariantList list;
    const QVariantList tracks = playlistTracks(path);
    for (const QVariant& value : tracks) {
        const QVariantMap track = value.toMap();
        const QString location = QUrl(track.value(QStringLiteral("url")).toString()).toLocalFile();
        if (location.isEmpty()) {
            continue;
        }
        QVariantMap entry;
        entry.insert(QStringLiteral("location"), location);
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
            entry.insert(field, track.value(field));
        }
        list.append(entry);
    }
    RekordboxFeature::showOwnPlaylist(path, list);
}

// ============================== playlist changes ==============================


// ---- computer: the music folders are the library, rekordbox adds what it knows ----

// Changes when files of the music folders come or go (or a folder is added / removed).
qint64 QmlPcSyncProxy::musicFoldersStamp() const {
    Library* pLibrary = QmlLibraryProxy::get();
    if (!pLibrary || !pLibrary->trackCollectionManager() ||
            !pLibrary->trackCollectionManager()->internalCollection()) {
        return 0;
    }
    QSqlQuery query(pLibrary->trackCollectionManager()->internalCollection()->database());
    if (!query.exec(QStringLiteral(
                "SELECT (SELECT COUNT(*) FROM library WHERE COALESCE(mixxx_deleted, 0) = 0), "
                "(SELECT COALESCE(MAX(id), 0) FROM library), "
                "(SELECT COUNT(*) FROM directories)")) ||
            !query.next()) {
        return 0;
    }
    return query.value(0).toLongLong() * 1000003 + query.value(1).toLongLong() * 31 +
            query.value(2).toLongLong();
}

void QmlPcSyncProxy::refreshAnalysis() {
    if (!serverAvailable() || m_library.isEmpty()) {
        return;
    }
    RekordboxFeature::forgetOwnPreviews();
    m_foldersStamp = -1;
    if (!m_onAir) { // else once the music stopped (the poll timer sees the stamp)
        loadLocalCollection();
    }
}

// ---- computer: small waveforms in the list ----

namespace {
QHash<QString, TrackPointer> tracksInPlayers(bool playing); // below
} // namespace

void QmlPcSyncProxy::watchListCues(const TrackPointer& pTrack) {
    if (!pTrack) {
        return;
    }
    const QString url = QUrl::fromLocalFile(pTrack->getLocation()).toString();
    disconnect(pTrack.get(), &Track::cuesUpdated, this, nullptr);
    connect(
            pTrack.get(),
            &Track::cuesUpdated,
            this,
            [this, url]() { emit listCuesChanged(url); },
            Qt::QueuedConnection);
}

bool QmlPcSyncProxy::prepareListWave(const QString& url, double duration) {
    Library* pLibrary = QmlLibraryProxy::get();
    const QString location = QUrl(url).toLocalFile();
    if (location.isEmpty() || !pLibrary || !pLibrary->trackCollectionManager()) {
        return true;
    }
    if (!m_listCuesWatched) {
        m_listCuesWatched = true;
        connect(&PlayerInfo::instance(),
                &PlayerInfo::trackChanged,
                this,
                [this](const QString&, const TrackPointer& pTrack, const TrackPointer&) {
                    watchListCues(pTrack);
                });
        const auto loaded = PlayerInfo::instance().getLoadedTracks();
        for (const TrackPointer& pTrack : loaded) {
            watchListCues(pTrack);
        }
    }
    if (RekordboxFeature::hasFolderPreview(location)) {
        return true;
    }
    // For the own analysis (tracks rekordbox did not analyse).
    TrackId trackId;
    QSqlQuery query(pLibrary->trackCollectionManager()->internalCollection()->database());
    query.prepare(QStringLiteral(
            "SELECT library.id FROM library JOIN track_locations "
            "ON library.location = track_locations.id WHERE track_locations.location = :l"));
    query.bindValue(QStringLiteral(":l"), location);
    if (query.exec() && query.next()) {
        trackId = TrackId(query.value(0));
    }
    QPointer<QmlPcSyncProxy> pThis(this);
    return RekordboxFeature::prefetchFolderPreview(location,
            trackId,
            duration,
            s_pConfig,
            pLibrary->dbConnectionPool(),
            [pThis, url]() {
                if (pThis) {
                    emit pThis->listWaveReady(url);
                }
            });
}

QmlTrackProxy* QmlPcSyncProxy::listWave(const QString& url) {
    const QString location = QUrl(url).toLocalFile();
    const TrackPointer pTrack = RekordboxFeature::folderPreviewTrack(location);
    if (!pTrack) {
        return nullptr;
    }
    const double sampleRate = pTrack->getSampleRate();
    QList<CuePointer> cues;
    auto add = [&](int index, double from, double to, mixxx::RgbColor color) {
        const bool loop = to > from;
        cues.append(CuePointer(new Cue(DbId(),
                loop ? mixxx::CueType::Loop : mixxx::CueType::HotCue,
                mixxx::audio::FramePos(from * sampleRate),
                loop ? (to - from) * sampleRate : 0.0,
                index,
                QString(),
                color)));
    };
    constexpr int kFirstMemory = 16;
    const QString key = RekordboxFeature::localKey(location);
    const auto local = RekordboxFeature::localTracks();
    const auto known = local.constFind(key);
    const QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    const bool noted = pNotes && pNotes->cuesPending(url);
    // The library of FLXXX3 (samples, two per frame).
    auto addStored = [&]() {
        Library* pLibrary = QmlLibraryProxy::get();
        if (!pLibrary || !pLibrary->trackCollectionManager()) {
            return;
        }
        QSqlQuery query(pLibrary->trackCollectionManager()->internalCollection()->database());
        query.prepare(QStringLiteral(
                "SELECT cues.hotcue, cues.position, cues.length, cues.color, library.samplerate "
                "FROM cues JOIN library ON cues.track_id = library.id "
                "JOIN track_locations ON library.location = track_locations.id "
                "WHERE track_locations.location = :l AND cues.type IN (1, 4) "
                "AND cues.hotcue >= 0 AND cues.position >= 0"));
        query.bindValue(QStringLiteral(":l"), location);
        if (!query.exec()) {
            return;
        }
        while (query.next()) {
            const double rate = query.value(4).toDouble() * 2;
            if (rate > 0) {
                const double from = query.value(1).toDouble() / rate;
                add(query.value(0).toInt(),
                        from,
                        from + query.value(2).toDouble() / rate,
                        mixxx::RgbColor(static_cast<mixxx::RgbColor::code_t>(
                                query.value(3).toLongLong() & 0xffffff)));
            }
        }
    };
    if (known == local.constEnd() && !noted && m_cueLookup.contains(key)) {
        // Phone: the track already has the cues of the computer, so what is stored here counts
        // (also cues set here that were not noted, because the app was ended right after).
        const SyncedCues& synced = m_cueLookup[key];
        if (appliedCues(synced.id).value_or(QString()) == synced.text) {
            addStored();
        }
    }
    if (const TrackPointer pLoaded = tracksInPlayers(false).value(key)) {
        // On a deck: as they are there.
        cues.clear();
        const double rate = pLoaded->getSampleRate();
        const QList<CuePointer> loaded = pLoaded->getCuePoints();
        for (const CuePointer& pCue : loaded) {
            if ((pCue->getType() != mixxx::CueType::HotCue &&
                        pCue->getType() != mixxx::CueType::Loop) ||
                    pCue->getHotCue() < 0 || !pCue->getPosition().isValid() || rate <= 0) {
                continue;
            }
            const double from = pCue->getPosition().value() / rate;
            add(pCue->getHotCue(),
                    from,
                    from + pCue->getLengthFrames() / rate,
                    pCue->getColor());
        }
    } else if (!cues.isEmpty()) {
        // (stored ones, above)
    } else if (known != local.constEnd() || m_cueLookup.contains(key)) {
        QList<RekordboxFeature::LocalCue> list;
        if (known != local.constEnd()) {
            list = known->cues;
        } else {
            // Phone: those of the computer, or changed here and not on the computer yet.
            QString text = m_cueLookup.value(key).text;
            if (noted) {
                text = pNotes->note(url)
                               .value(QStringLiteral("fields"))
                               .toMap()
                               .value(QStringLiteral("cues"))
                               .toString();
            }
            list = RekordboxFeature::cuesFromText(text);
        }
        int memory = kFirstMemory;
        for (const RekordboxFeature::LocalCue& cue : std::as_const(list)) {
            const QVariant color = RekordboxFeature::hotCueColorOfCode(cue.colorCode);
            const int index = cue.kind == 0 ? memory++ : (cue.kind <= 3 ? cue.kind - 1 : cue.kind - 2);
            add(index,
                    cue.inMs / 1000.0,
                    (cue.isLoop() ? cue.outMs : cue.inMs) / 1000.0,
                    mixxx::RgbColor(static_cast<mixxx::RgbColor::code_t>(
                            cue.kind != 0 && color.isValid() ? color.toInt() : 0xff8c00)));
        }
    } else {
        // Not in rekordbox: the library of FLXXX3.
        addStored();
    }
    pTrack->setCuePoints(cues);
    return make_qml_owned<QmlTrackProxy>(pTrack);
}

void QmlPcSyncProxy::mergeMusicFolders(QJsonObject* pLibrary) {
    m_outside = 0;
    m_own = 0;
    m_outsideFolders.clear();
    const QJsonObject analysis = pLibrary->value(QStringLiteral("analysis")).toObject();
    pLibrary->remove(QStringLiteral("analysis"));
    Library* pMixxxLibrary = QmlLibraryProxy::get();
    if (!pMixxxLibrary || !pMixxxLibrary->trackCollectionManager() ||
            !pMixxxLibrary->trackCollectionManager()->internalCollection()) {
        return;
    }
    const QSqlDatabase database =
            pMixxxLibrary->trackCollectionManager()->internalCollection()->database();
    QStringList roots;
    {
        QSqlQuery query(database);
        if (query.exec(QStringLiteral("SELECT directory FROM directories"))) {
            while (query.next()) {
                QString root = RekordboxFeature::localKey(query.value(0).toString());
                if (!root.endsWith(QLatin1Char('/'))) {
                    root += QLatin1Char('/');
                }
                roots.append(root);
            }
        }
    }
    auto inFolders = [&roots](const QString& key) {
        return std::any_of(roots.cbegin(), roots.cend(), [&key](const QString& root) {
            return key.startsWith(root);
        });
    };
    // Files taken out of FLXXX3 (they stay in rekordbox and on the disk).
    QSet<QString> hidden;
    for (const QJsonValue& value :
            readJsonFile(settingsFile(kHiddenFilesFile)).value(QStringLiteral("files")).toArray()) {
        hidden.insert(value.toString());
    }
    // Tracks FLXXX3 analysed itself (its waveform is stored): BPM and key.
    QHash<QString, QPair<double, QString>> analysed;
    {
        QSqlQuery query(database);
        query.setForwardOnly(true);
        if (query.exec(QStringLiteral(
                    "SELECT track_locations.location, library.bpm, library.key FROM library "
                    "JOIN track_locations ON library.location = track_locations.id "
                    "WHERE library.id IN (SELECT track_id FROM track_analysis WHERE type = 1)"))) {
            while (query.next()) {
                analysed.insert(RekordboxFeature::localKey(query.value(0).toString()),
                        {query.value(1).toDouble(), query.value(2).toString()});
            }
        }
    }
    // For tracks without a key in rekordbox: the key from the tags of the file or found by
    // FLXXX3, and whether it is only a guess.
    QHash<QString, QPair<QString, bool>> foundKeys;
    {
        QSqlQuery query(database);
        query.setForwardOnly(true);
        if (query.exec(QStringLiteral(
                    "SELECT track_locations.location, library.key, library.keys_sub_version "
                    "FROM library JOIN track_locations ON library.location = track_locations.id "
                    "WHERE COALESCE(library.key, '') != '' "
                    "OR library.keys_sub_version LIKE '%flxkey%'"))) {
            while (query.next()) {
                foundKeys.insert(RekordboxFeature::localKey(query.value(0).toString()),
                        {query.value(1).toString(),
                                query.value(2).toString().contains(kUnsureKey)});
            }
        }
    }
    // Analysed again or moved by hand in FLXXX3.
    const auto knownOwnGrids = RekordboxFeature::tracksWithOwnGrid();
    const QSet<QString> ownGrids = knownOwnGrids.value_or(QSet<QString>());
    const QHash<QString, RekordboxFeature::Reanalysed> reanalysed =
            RekordboxFeature::reanalysedTracks(settingsFile(kImportStampsFile), knownOwnGrids);
    // A key FLXXX3 found itself ("G#m") as rekordbox writes it ("1A").
    auto keyText = [](const QString& text) {
        const auto key = KeyUtils::guessKeyFromText(text);
        return key == mixxx::track::io::key::INVALID
                ? text
                : KeyUtils::keyToString(key, KeyUtils::KeyNotation::Lancelot);
    };
    // rekordbox colours 1..8 (Pink, Red, Orange, Yellow, Green, Aqua, Blue, Purple).
    static const int kColors[] = {
            0xf870f8, 0xf02828, 0xff8c00, 0xf0dc00, 0x30d040, 0x20d0d0, 0x3070ff, 0x9640e0};

    // rekordbox tracks: inside the music folders or not; their analysis for the import.
    QJsonArray tracks = pLibrary->value(QStringLiteral("tracks")).toArray();
    QSet<QString> known;
    QHash<QString, RekordboxFeature::LocalTrack> local;
    QHash<QString, int> outsideDirs;
    for (int i = 0; i < tracks.size(); ++i) {
        QJsonObject track = tracks.at(i).toObject();
        const QString path = track.value(QStringLiteral("path")).toString();
        if (path.isEmpty()) {
            continue;
        }
        const QString key = RekordboxFeature::localKey(path);
        known.insert(key);
        track.insert(QStringLiteral("created"), createdText(path));
        tracks[i] = track;
        if (!inFolders(key)) {
            track.insert(QStringLiteral("outside"), true);
            tracks[i] = track;
            if (QFileInfo::exists(path)) {
                ++m_outside;
                ++outsideDirs[QFileInfo(path).absolutePath()];
            }
        }
        const QJsonObject info = analysis.value(track.value(QStringLiteral("id")).toString())
                                         .toObject();
        RekordboxFeature::LocalTrack entry;
        entry.anlzPath = info.value(QStringLiteral("anlz")).toString();
        entry.keyText = track.value(QStringLiteral("key")).toString();
        const int color = info.value(QStringLiteral("color")).toInt();
        if (color >= 1 && color <= 8) {
            entry.color = kColors[color - 1];
        }
        entry.stamp = info.value(QStringLiteral("stamp")).toString();
        entry.contentId = track.value(QStringLiteral("id")).toString();
        for (const QJsonValue& value : info.value(QStringLiteral("cues")).toArray()) {
            const QJsonArray cue = value.toArray();
            entry.cues.append(RekordboxFeature::LocalCue{cue.at(0).toInt(),
                    cue.at(1).toInt(),
                    cue.at(2).toInt(),
                    cue.at(3).toString(),
                    cue.at(4).toInt()});
        }
        local.insert(key, entry);
        // Shown in the lists of this computer (playlistTracks()), not sent to the phone.
        if (ownGrids.contains(entry.contentId)) {
            track.insert(QStringLiteral("ownGrid"), true);
            tracks[i] = track;
        }
        const auto again = reanalysed.constFind(entry.contentId);
        if (again != reanalysed.constEnd()) {
            track.insert(QStringLiteral("ownBpm"), again->bpm);
            // A key of rekordbox (Mixed In Key) always stays.
            if (entry.keyText.isEmpty()) {
                track.insert(QStringLiteral("ownKey"), again->keyText);
            }
            tracks[i] = track;
        }
        // Neither rekordbox nor FLXXX3 analysed it.
        if (entry.anlzPath.isEmpty() || !QFileInfo::exists(entry.anlzPath)) {
            const auto own = analysed.constFind(key);
            if (own == analysed.constEnd()) {
                track.insert(QStringLiteral("unanalysed"), true);
            } else {
                if (track.value(QStringLiteral("bpm")).toDouble() <= 0) {
                    track.insert(QStringLiteral("bpm"), own->first);
                }
                if (entry.keyText.isEmpty()) {
                    track.insert(QStringLiteral("key"), keyText(own->second));
                }
            }
            tracks[i] = track;
        }
        if (entry.keyText.isEmpty()) {
            const auto found = foundKeys.constFind(key);
            if (found != foundKeys.constEnd()) {
                track.insert(QStringLiteral("key"), keyText(found->first));
                track.insert(QStringLiteral("keyUnsure"), found->second);
            } else if (track.value(QStringLiteral("ownKey")).toString().isEmpty()) {
                // rekordbox analysed it, but there is no key: the analysis finds one.
                track.insert(QStringLiteral("unanalysed"), true);
            }
            tracks[i] = track;
        }
    }
    RekordboxFeature::setLocalTracks(std::move(local), settingsFile(kImportStampsFile));

    // Files of the music folders that rekordbox does not know: with what FLXXX3 knows.
    QSqlQuery query(database);
    query.setForwardOnly(true);
    if (query.exec(QStringLiteral(
                "SELECT library.id, library.title, library.artist, library.album, "
                "library.genre, library.duration, library.bpm, library.key, library.rating, "
                "library.comment, track_locations.location, library.datetime_added, "
                "library.year, library.keys_sub_version FROM library JOIN track_locations "
                "ON library.location = track_locations.id "
                "WHERE COALESCE(library.mixxx_deleted, 0) = 0 "
                "AND COALESCE(track_locations.fs_deleted, 0) = 0"))) {
        while (query.next()) {
            const QString path = query.value(10).toString();
            if (known.contains(RekordboxFeature::localKey(path))) {
                continue;
            }
            QJsonObject track;
            track.insert(QStringLiteral("id"), QStringLiteral("fx:") + query.value(0).toString());
            const QString title = query.value(1).toString();
            track.insert(QStringLiteral("title"),
                    title.isEmpty() ? QFileInfo(path).completeBaseName() : title);
            track.insert(QStringLiteral("artist"), query.value(2).toString());
            track.insert(QStringLiteral("album"), query.value(3).toString());
            track.insert(QStringLiteral("genre"), query.value(4).toString());
            track.insert(QStringLiteral("duration"),
                    static_cast<qint64>(std::lround(query.value(5).toDouble())));
            track.insert(QStringLiteral("bpm"), query.value(6).toDouble());
            track.insert(QStringLiteral("key"), keyText(query.value(7).toString()));
            if (query.value(13).toString().contains(kUnsureKey)) {
                track.insert(QStringLiteral("keyUnsure"), true);
            }
            track.insert(QStringLiteral("rating"), std::clamp(query.value(8).toInt(), 0, 5));
            track.insert(QStringLiteral("comment"), query.value(9).toString());
            track.insert(QStringLiteral("path"), QDir::toNativeSeparators(path));
            track.insert(QStringLiteral("file"), QFileInfo(path).fileName());
            track.insert(QStringLiteral("added"), query.value(11).toString());
            track.insert(QStringLiteral("year"), yearOf(query.value(12).toString()));
            track.insert(QStringLiteral("created"), createdText(path));
            track.insert(QStringLiteral("own"), true);
            if (!analysed.contains(RekordboxFeature::localKey(path))) {
                track.insert(QStringLiteral("unanalysed"), true);
            }
            tracks.append(track);
            ++m_own;
        }
    } else {
        kLogger.warning() << "Music folders cannot be read" << query.lastError().text();
    }
    if (!hidden.isEmpty()) {
        QJsonArray shown;
        for (const QJsonValue& value : std::as_const(tracks)) {
            const QString path = value.toObject().value(QStringLiteral("path")).toString();
            if (path.isEmpty() || !hidden.contains(RekordboxFeature::localKey(path))) {
                shown.append(value);
            }
        }
        tracks = shown;
    }
    pLibrary->insert(QStringLiteral("tracks"), tracks);

    // The folders of the rekordbox tracks outside (the biggest first): each as high up as it
    // goes without holding one of the music folders ("Music/Anderes", not every sub folder).
    auto topFolder = [&roots](QString dir) {
        while (true) {
            const int slash = dir.lastIndexOf(QLatin1Char('/'));
            if (slash <= 2) {
                return dir; // the drive
            }
            const QString parent = dir.left(slash);
            const QString parentKey = RekordboxFeature::localKey(parent) + QLatin1Char('/');
            const bool holdsRoot = std::any_of(roots.cbegin(), roots.cend(),
                    [&parentKey](const QString& root) { return root.startsWith(parentKey); });
            if (holdsRoot) {
                return dir;
            }
            dir = parent;
        }
    };
    QHash<QString, int> grouped;
    for (auto it = outsideDirs.cbegin(); it != outsideDirs.cend(); ++it) {
        grouped[topFolder(QDir::fromNativeSeparators(it.key()))] += it.value();
    }
    QList<QPair<int, QString>> dirs;
    for (auto it = grouped.cbegin(); it != grouped.cend(); ++it) {
        dirs.append({it.value(), QDir::toNativeSeparators(it.key())});
    }
    std::sort(dirs.begin(), dirs.end(), [](const auto& a, const auto& b) {
        return a.first > b.first;
    });
    for (const auto& dir : std::as_const(dirs)) {
        m_outsideFolders.append(dir.second + QStringLiteral("  (") +
                QString::number(dir.first) + QLatin1Char(')'));
    }
}

// ---- computer: changes before they go into master.db ----

QString QmlPcSyncProxy::describeChange(const QJsonObject& change) const {
    const QString op = change.value(QStringLiteral("op")).toString();
    const QJsonArray playlists = m_library.value(QStringLiteral("playlists")).toArray();
    auto nodeOf = [&](const QString& id) {
        QJsonArray copy = playlists;
        QJsonObject node;
        editPlaylistNode(copy, resolvePlaylistId(id), [&](QJsonArray& nodes, int index) {
            node = nodes.at(index).toObject();
        });
        return node;
    };
    auto nameOf = [&](const QString& id) {
        if (id.isEmpty() || id == QLatin1String("root")) {
            return QStringLiteral("top level");
        }
        const QJsonObject node = nodeOf(id);
        const QString name = node.value(QStringLiteral("name")).toString();
        return QLatin1Char('"') + (name.isEmpty() ? id : name) + QLatin1Char('"');
    };
    auto trackOf = [&](const QString& id) {
        for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
            const QJsonObject track = value.toObject();
            if (track.value(QStringLiteral("id")).toString() == id) {
                const QString artist = track.value(QStringLiteral("artist")).toString();
                return QLatin1Char('"') + track.value(QStringLiteral("title")).toString() +
                        (artist.isEmpty() ? QString() : QStringLiteral(" – ") + artist) +
                        QLatin1Char('"');
            }
        }
        return QLatin1Char('"') + id + QLatin1Char('"');
    };
    const QString playlist = change.value(QStringLiteral("playlist")).toString();
    if (op == QLatin1String("add")) {
        return QStringLiteral("Add ") + trackOf(change.value(QStringLiteral("track")).toString()) +
                QStringLiteral(" to ") + nameOf(playlist);
    }
    if (op == QLatin1String("remove")) {
        return QStringLiteral("Remove ") +
                trackOf(change.value(QStringLiteral("track")).toString()) +
                QStringLiteral(" from ") + nameOf(playlist);
    }
    if (op == QLatin1String("moveTrack")) {
        return QStringLiteral("Move ") +
                trackOf(change.value(QStringLiteral("track")).toString()) +
                QStringLiteral(" in ") + nameOf(playlist);
    }
    if (op == QLatin1String("create")) {
        const QString parent = change.value(QStringLiteral("parent")).toString();
        return (change.value(QStringLiteral("folder")).toBool() ? QStringLiteral("New folder \"")
                                                                 : QStringLiteral("New playlist \"")) +
                change.value(QStringLiteral("name")).toString() + QStringLiteral("\" in ") +
                nameOf(parent);
    }
    if (op == QLatin1String("rename")) {
        return QStringLiteral("Rename ") + nameOf(playlist) + QStringLiteral(" to \"") +
                change.value(QStringLiteral("name")).toString() + QLatin1Char('"');
    }
    if (op == QLatin1String("move")) {
        return QStringLiteral("Move ") + nameOf(playlist) + QStringLiteral(" to ") +
                nameOf(change.value(QStringLiteral("parent")).toString());
    }
    if (op == QLatin1String("field")) {
        const QString field = change.value(QStringLiteral("field")).toString();
        const QJsonValue value = change.value(QStringLiteral("value"));
        if (field == QLatin1String("rating")) {
            return QStringLiteral("Set %1 star(s) on ").arg(value.toInt()) +
                    trackOf(change.value(QStringLiteral("track")).toString());
        }
        return QStringLiteral("Set the %1 of ").arg(field) +
                trackOf(change.value(QStringLiteral("track")).toString()) + QStringLiteral(" to \"") +
                value.toVariant().toString() + QLatin1Char('"');
    }
    if (op == QLatin1String("cues")) {
        return QStringLiteral("Set the cues of ") +
                trackOf(change.value(QStringLiteral("track")).toString()) + QStringLiteral(" (") +
                QString::number(change.value(QStringLiteral("cues")).toArray().size()) +
                QStringLiteral(")");
    }
    if (op == QLatin1String("moveFile")) {
        return QStringLiteral("The file of ") +
                trackOf(change.value(QStringLiteral("track")).toString()) +
                QStringLiteral(" is now \"") +
                QFileInfo(change.value(QStringLiteral("to")).toString()).fileName() +
                QLatin1Char('"');
    }
    if (op == QLatin1String("deleteTrack")) {
        return QStringLiteral("Delete ") +
                trackOf(change.value(QStringLiteral("track")).toString()) +
                QStringLiteral(" from the rekordbox collection (and all playlists)");
    }
    if (op == QLatin1String("delete")) {
        const QJsonObject node = nodeOf(playlist);
        QStringList ids;
        collectTracks(node, &ids);
        return (node.value(QStringLiteral("folder")).toBool() ? QStringLiteral("Delete folder ")
                                                               : QStringLiteral("Delete playlist ")) +
                nameOf(playlist) + QStringLiteral(" (") + QString::number(ids.size()) +
                QStringLiteral(" tracks)");
    }
    return op;
}

// A deleted playlist or folder counts with its tracks, each other change once.
int QmlPcSyncProxy::changesWeight() const {
    int weight = 0;
    for (const QJsonValue& value : m_changes) {
        const QJsonObject change = value.toObject();
        // Stars / comments / texts and the order of a playlist (nothing gets lost): no
        // confirmation (master.db is backed up before writing).
        const QString op = change.value(QStringLiteral("op")).toString();
        if (op == QLatin1String("field") || op == QLatin1String("cues") ||
                op == QLatin1String("moveTrack") || op == QLatin1String("moveFile")) {
            continue;
        }
        weight += 1;
        if (change.value(QStringLiteral("op")).toString() == QLatin1String("delete")) {
            const QString text = change.value(QStringLiteral("text")).toString();
            const int open = text.lastIndexOf(QLatin1Char('('));
            weight += open >= 0 ? text.mid(open + 1).section(QLatin1Char(' '), 0, 0).toInt() : 0;
        }
    }
    return weight;
}

QStringList QmlPcSyncProxy::changeDescriptions() const {
    QStringList lines;
    for (const QJsonValue& value : m_changes) {
        const QJsonObject change = value.toObject();
        QString text = change.value(QStringLiteral("text")).toString();
        if (text.isEmpty()) {
            text = describeChange(change);
        }
        lines.append(text);
    }
    return lines;
}

void QmlPcSyncProxy::importFromRekordbox() {
#ifdef FLXXX3_REKORDBOX_DB
    if (!serverAvailable() || !usesMasterDb() || m_prefetchImport) {
        return;
    }
    m_importRequested = true;
    m_dbStamp = 0;
    loadLocalCollection();
#endif
}

QVariantList QmlPcSyncProxy::exportDrives() const {
    QVariantList drives;
    const QString system = QDir::rootPath().toLower();
    const QString home = QDir::homePath().left(3).toLower();
    for (const QStorageInfo& volume : QStorageInfo::mountedVolumes()) {
        if (!volume.isValid() || !volume.isReady() || volume.isReadOnly()) {
            continue;
        }
        const QString root = volume.rootPath();
        if (root.toLower() == system || root.toLower() == home || volume.bytesTotal() <= 0) {
            continue;
        }
#ifndef Q_OS_WIN
        // Linux / macOS: only what is mounted below /media, /run/media, /mnt or /Volumes.
        if (!root.startsWith(QLatin1String("/media")) && !root.startsWith(QLatin1String("/run/media")) &&
                !root.startsWith(QLatin1String("/mnt")) && !root.startsWith(QLatin1String("/Volumes"))) {
            continue;
        }
#endif
        QVariantMap drive;
        drive.insert(QStringLiteral("root"), root);
        drive.insert(QStringLiteral("name"), volume.displayName());
        drive.insert(QStringLiteral("sizeGb"), volume.bytesTotal() / 1e9);
        drive.insert(QStringLiteral("freeGb"), volume.bytesAvailable() / 1e9);
        drive.insert(QStringLiteral("kind"), exportTargetKind(root));
        drives.append(drive);
    }
    return drives;
}

QString QmlPcSyncProxy::exportTargetKind(const QString& root) const {
    switch (mixxx::flxxx3db::CdjExport::targetKind(root)) {
    case mixxx::flxxx3db::CdjExport::Target::Flxxx3:
        return QStringLiteral("flxxx3");
    case mixxx::flxxx3db::CdjExport::Target::Rekordbox:
        return QStringLiteral("rekordbox");
    default:
        return QStringLiteral("empty");
    }
}

mixxx::flxxx3db::CdjExport::ListContents QmlPcSyncProxy::cdjListContents(
        mixxx::flxxx3db::Database* pDb) const {
    using mixxx::flxxx3db::CdjExport;
    using mixxx::flxxx3db::Database;
    CdjExport::ListContents contents;
    // The lists of flxxx3.db that came from rekordbox: the library shows them with the changes
    // made since (songs added in FLXXX3, also ones only in the music folders).
    QHash<qint64, QString> rekordboxIds;
    {
        QSqlQuery query(pDb->database());
        if (query.exec(QStringLiteral(
                    "SELECT playlist_id, source_id FROM playlist_sources WHERE source = 'rekordbox'"))) {
            while (query.next()) {
                rekordboxIds.insert(query.value(0).toLongLong(), query.value(1).toString());
            }
        }
    }
    const QJsonArray tracks = m_library.value(QStringLiteral("tracks")).toArray();
    QHash<QString, QString> pathOfId;
    for (const QJsonValue& value : tracks) {
        const QJsonObject track = value.toObject();
        pathOfId.insert(track.value(QStringLiteral("id")).toString(),
                track.value(QStringLiteral("path")).toString());
    }
    QSet<qint64> mixxxIds;
    for (auto it = rekordboxIds.constBegin(); it != rekordboxIds.constEnd(); ++it) {
        QJsonArray playlists = m_library.value(QStringLiteral("playlists")).toArray();
        QJsonObject node;
        editPlaylistNode(playlists, resolvePlaylistId(it.value()), [&](QJsonArray& nodes, int index) {
            node = nodes.at(index).toObject();
        });
        if (node.isEmpty() || node.value(QStringLiteral("folder")).toBool()) {
            continue;
        }
        QStringList ids;
        collectTracks(node, &ids);
        QStringList paths;
        for (const QString& id : std::as_const(ids)) {
            const QString path = pathOfId.value(id);
            if (!path.isEmpty()) {
                paths.append(path);
            }
            if (id.startsWith(QLatin1String("fx:"))) {
                mixxxIds.insert(id.mid(3).toLongLong());
            }
        }
        contents.paths.insert(it.key(), paths);
    }
    Library* pMixxxLibrary = QmlLibraryProxy::get();
    if (!pMixxxLibrary || !pMixxxLibrary->trackCollectionManager() ||
            !pMixxxLibrary->trackCollectionManager()->internalCollection()) {
        return contents;
    }
    const QSqlDatabase database =
            pMixxxLibrary->trackCollectionManager()->internalCollection()->database();
    // The waveforms of FLXXX3 (for songs that rekordbox did not analyse): read by the export.
    if (s_pConfig) {
        const QDir analysis(s_pConfig->getSettingsPath() + QStringLiteral("/analysis"));
        QSqlQuery waveforms(database);
        waveforms.setForwardOnly(true);
        waveforms.prepare(QStringLiteral(
                "SELECT track_locations.location, track_analysis.id FROM track_analysis "
                "JOIN library ON library.id = track_analysis.track_id "
                "JOIN track_locations ON track_locations.id = library.location "
                "WHERE track_analysis.type = 1 AND track_analysis.version = ?"));
        waveforms.addBindValue(QStringLiteral(WAVEFORM_FLXXX3_VERSION));
        if (waveforms.exec()) {
            while (waveforms.next()) {
                contents.waveformFiles.insert(CdjExport::looseKey(waveforms.value(0).toString()),
                        analysis.absoluteFilePath(waveforms.value(1).toString()));
            }
        }
    }
    if (mixxxIds.isEmpty()) {
        return contents;
    }
    // Songs only in the music folders: what Mixxx knows about them (tags, grid, cues).
    QSqlQuery query(database);
    query.setForwardOnly(true);
    if (!query.exec(QStringLiteral(
                "SELECT library.id, library.title, library.artist, library.album, library.genre, "
                "library.composer, library.year, library.bpm, library.key, library.duration, "
                "library.rating, library.comment, library.color, library.bitrate, "
                "library.samplerate, library.datetime_added, library.timesplayed, library.beats, "
                "library.beats_version, track_locations.location FROM library JOIN "
                "track_locations ON library.location = track_locations.id"))) {
        return contents;
    }
    while (query.next()) {
        const qint64 id = query.value(0).toLongLong();
        if (!mixxxIds.contains(id)) {
            continue;
        }
        CdjExport::LooseTrack loose;
        loose.path = QDir::toNativeSeparators(query.value(19).toString());
        Database::Track& t = loose.track;
        t.uuid = QStringLiteral("file-") +
                QString::fromLatin1(QCryptographicHash::hash(
                        CdjExport::looseKey(loose.path).toUtf8(), QCryptographicHash::Md5)
                                .toHex());
        t.title = query.value(1).toString();
        if (t.title.isEmpty()) {
            t.title = QFileInfo(loose.path).completeBaseName();
        }
        t.artist = query.value(2).toString();
        t.album = query.value(3).toString();
        t.genre = query.value(4).toString();
        t.composer = query.value(5).toString();
        t.year = query.value(6).toString().left(4).toInt();
        t.bpm = query.value(7).toDouble();
        {
            const QString text = query.value(8).toString();
            const auto key = KeyUtils::guessKeyFromText(text);
            t.keyText = key == mixxx::track::io::key::INVALID
                    ? text
                    : KeyUtils::keyToString(key, KeyUtils::KeyNotation::Lancelot);
        }
        t.durationMs = static_cast<qint64>(std::llround(query.value(9).toDouble() * 1000));
        t.rating = std::clamp(query.value(10).toInt(), 0, 5);
        t.comment = query.value(11).toString();
        if (!query.value(12).isNull()) {
            t.color = query.value(12).toInt();
        }
        t.bitrate = query.value(13).toInt();
        t.sampleRate = query.value(14).toInt();
        t.dateAdded = query.value(15).toString().left(10);
        t.playCount = query.value(16).toInt();
        loose.grid = query.value(17).toByteArray();
        loose.gridVersion = query.value(18).toString();
        // Cues of Mixxx: positions in samples (two channels). Hot cues 0..7 = A..H, from 16 on
        // the memory cues of FLXXX3.
        QSqlQuery cues(database);
        cues.prepare(QStringLiteral(
                "SELECT type, position, length, hotcue, label, color FROM cues WHERE track_id = ?"));
        cues.addBindValue(id);
        const double samplesPerMs = t.sampleRate > 0 ? t.sampleRate * 2 / 1000.0 : 0.0;
        if (samplesPerMs > 0 && cues.exec()) {
            while (cues.next()) {
                const int type = cues.value(0).toInt();
                const int hot = cues.value(3).toInt();
                if ((type != 1 && type != 4) || hot < 0) {
                    continue; // main cue, intro, outro, ...
                }
                Database::Cue cue;
                cue.positionMs = cues.value(1).toDouble() / samplesPerMs;
                cue.lengthMs = type == 4 ? cues.value(2).toDouble() / samplesPerMs : 0.0;
                cue.name = cues.value(4).toString();
                if (!cues.value(5).isNull()) {
                    cue.color = cues.value(5).toInt();
                }
                if (hot < 8) {
                    cue.kind = Database::Cue::Kind::Hot;
                    cue.slot = hot;
                } else {
                    cue.kind = cue.lengthMs > 0 ? Database::Cue::Kind::Loop : Database::Cue::Kind::Memory;
                }
                loose.cues.append(cue);
            }
        }
        contents.loose.insert(CdjExport::looseKey(loose.path), loose);
    }
    return contents;
}

QVariantList QmlPcSyncProxy::exportPlaylists() const {
    QVariantList out;
    if (!s_pConfig) {
        return out;
    }
    mixxx::flxxx3db::Database db;
    if (!db.open(mixxx::flxxx3db::Database::defaultPath(s_pConfig))) {
        return out;
    }
    const auto all = db.playlists();
    const auto contents = cdjListContents(&db);
    QHash<qint64, QList<mixxx::flxxx3db::Database::Playlist>> children;
    for (const auto& p : all) {
        children[p.parentId].append(p);
    }
    for (auto& list : children) {
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
            return a.seq < b.seq;
        });
    }
    std::function<void(qint64, int)> add = [&](qint64 parent, int depth) {
        for (const auto& p : children.value(parent)) {
            if (!p.folder && !p.smartRules.isEmpty()) {
                continue;
            }
            QVariantMap entry;
            entry.insert(QStringLiteral("id"), p.id);
            entry.insert(QStringLiteral("name"), p.name);
            entry.insert(QStringLiteral("depth"), depth);
            entry.insert(QStringLiteral("folder"), p.folder);
            entry.insert(QStringLiteral("parent"), p.parentId);
            entry.insert(QStringLiteral("count"),
                    p.folder                          ? 0
                            : contents.paths.contains(p.id) ? contents.paths.value(p.id).size()
                                                            : db.playlistTracks(p.id).size());
            out.append(entry);
            if (p.folder) {
                add(p.id, depth + 1);
            }
        }
    };
    add(0, 0);
    return out;
}

void QmlPcSyncProxy::startCdjExport(const QString& root, const QVariantList& playlistIds) {
    if (m_exportState == QLatin1String("running") || !s_pConfig) {
        return;
    }
    QList<qint64> ids;
    for (const auto& id : playlistIds) {
        ids.append(id.toLongLong());
    }
    const QString dbPath = mixxx::flxxx3db::Database::defaultPath(s_pConfig);
    // The lists as the library shows them (also songs added since the last import).
    mixxx::flxxx3db::CdjExport::ListContents contents;
    {
        mixxx::flxxx3db::Database db;
        if (db.open(dbPath)) {
            contents = cdjListContents(&db);
        }
    }
    m_exportCancel = std::make_shared<std::atomic_bool>(false);
    m_exportState = QStringLiteral("running");
    m_exportText = QStringLiteral("Preparing …");
    m_exportProgress = 0.0;
    emit exportChanged();
    const auto cancel = m_exportCancel;
    QPointer<QmlPcSyncProxy> self(this);
    auto future = QtConcurrent::run([dbPath, root, ids, contents, cancel, self]() {
        return mixxx::flxxx3db::CdjExport::run(dbPath,
                root,
                ids,
                [cancel, self](int done, int total, const QString& what) {
                    QMetaObject::invokeMethod(
                            qApp,
                            [self, done, total, what]() {
                                if (!self || self->m_exportState != QLatin1String("running")) {
                                    return;
                                }
                                self->m_exportProgress = total > 0 ? double(done) / total : 0.0;
                                if (!what.isEmpty()) {
                                    self->m_exportText = QStringLiteral("%1 / %2  ·  %3").arg(done).arg(total).arg(what);
                                }
                                emit self->exportChanged();
                            },
                            Qt::QueuedConnection);
                    return !cancel->load();
                },
                contents);
    });
    auto* pWatcher = new QFutureWatcher<mixxx::flxxx3db::CdjExport::Result>(this);
    connect(pWatcher, &QFutureWatcherBase::finished, this, [this, pWatcher]() {
        const auto result = pWatcher->result();
        pWatcher->deleteLater();
        m_exportProgress = 1.0;
        if (!result.error.isEmpty()) {
            m_exportState = QStringLiteral("error");
            m_exportText = result.error;
        } else {
            m_exportState = QStringLiteral("done");
            QStringList lines;
            lines.append(QStringLiteral("%1 playlists, %2 songs (%3 copied), %4 covers.")
                                 .arg(result.playlists)
                                 .arg(result.tracks)
                                 .arg(result.copied)
                                 .arg(result.withArtwork));
            if (result.withoutWaveform > 0) {
                lines.append(QStringLiteral("%1 songs without waveform (not analysed in rekordbox).")
                                     .arg(result.withoutWaveform));
            }
            if (!result.movedAside.isEmpty()) {
                lines.append(QStringLiteral("The rekordbox library there was moved to %1.").arg(result.movedAside));
            }
            if (!result.warnings.isEmpty()) {
                lines.append(QStringLiteral("%1 problems: %2").arg(result.warnings.size()).arg(result.warnings.mid(0, 3).join(QStringLiteral("; "))));
            }
            m_exportText = lines.join(QLatin1Char('\n'));
        }
        kLogger.warning() << "CDJ export:" << m_exportState << m_exportText;
        emit exportChanged();
    });
    pWatcher->setFuture(future);
}

void QmlPcSyncProxy::cancelCdjExport() {
    if (m_exportCancel) {
        m_exportCancel->store(true);
    }
}

void QmlPcSyncProxy::setImportState(const QString& state) {
    if (m_importState != state) {
        m_importState = state;
        emit importStateChanged();
    }
}

void QmlPcSyncProxy::confirmChanges() {
    m_changesConfirmed = true;
    writeChanges();
}

void QmlPcSyncProxy::discardChanges() {
    m_changes = QJsonArray();
    m_changesConfirmed = false;
    saveChanges();
    setChangesState(QString());
    emit changesChanged();
    // The library as it is in master.db again.
    m_dbStamp = 0;
    loadLocalCollection();
    kLogger.warning() << "waiting playlist changes thrown away";
}

bool QmlPcSyncProxy::usesMasterDb() const {
#ifdef FLXXX3_REKORDBOX_DB
    return serverAvailable() && QFileInfo::exists(dbPath());
#else
    return false;
#endif
}

QString QmlPcSyncProxy::dbPath() const {
    QString path;
    if (s_pConfig) {
        path = s_pConfig->getValueString(kDbKey);
    }
#ifdef FLXXX3_REKORDBOX_DB
    if (path.isEmpty()) {
        path = RekordboxMasterDb::defaultPath();
    }
#endif
    return QDir::fromNativeSeparators(path);
}

void QmlPcSyncProxy::setDbPath(const QString& path) {
    if (!s_pConfig) {
        return;
    }
    QString clean = path;
    if (clean.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
        clean = QUrl(clean).toLocalFile();
    }
    s_pConfig->setValue(kDbKey, QDir::fromNativeSeparators(clean));
    m_dbStamp = 0;
    emit serverChanged();
    loadLocalCollection();
}

bool QmlPcSyncProxy::playlistsEditable() const {
    return m_library.value(QStringLiteral("editable")).toBool();
}

QVariantList QmlPcSyncProxy::playlistList() const {
    QVariantList list;
    const QSet<QString> known = knownTrackIds(m_library);
    std::function<void(const QJsonArray&, int)> walk = [&](const QJsonArray& nodes, int depth) {
        for (const QJsonValue& value : nodes) {
            const QJsonObject node = value.toObject();
            const bool folder = node.value(QStringLiteral("folder")).toBool();
            QVariantMap entry;
            entry.insert(QStringLiteral("id"), node.value(QStringLiteral("id")).toString());
            entry.insert(QStringLiteral("name"), node.value(QStringLiteral("name")).toString());
            entry.insert(QStringLiteral("folder"), folder);
            entry.insert(QStringLiteral("depth"), depth);
            entry.insert(QStringLiteral("count"),
                    folder ? static_cast<int>(
                                     node.value(QStringLiteral("children")).toArray().size())
                           : shownTrackCount(node, known));
            list.append(entry);
            if (folder) {
                walk(node.value(QStringLiteral("children")).toArray(), depth + 1);
            }
        }
    };
    walk(m_library.value(QStringLiteral("playlists")).toArray(), 0);
    return list;
}

QStringList QmlPcSyncProxy::playlistsOfTrack(const QString& trackId) const {
    QStringList ids;
    if (trackId.isEmpty()) {
        return ids;
    }
    std::function<void(const QJsonArray&)> walk = [&](const QJsonArray& nodes) {
        for (const QJsonValue& value : nodes) {
            const QJsonObject node = value.toObject();
            if (node.value(QStringLiteral("folder")).toBool()) {
                walk(node.value(QStringLiteral("children")).toArray());
            } else if (node.value(QStringLiteral("tracks")).toArray().contains(trackId)) {
                ids.append(node.value(QStringLiteral("id")).toString());
            }
        }
    };
    walk(m_library.value(QStringLiteral("playlists")).toArray());
    return ids;
}

QVariantList QmlPcSyncProxy::missingFiles() const {
    QVariantList list;
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        const QString id = track.value(QStringLiteral("id")).toString();
        if (m_matches.value(id).value(QStringLiteral("match")).toString() != QLatin1String("missing")) {
            continue;
        }
        QVariantMap entry;
        entry.insert(QStringLiteral("title"), track.value(QStringLiteral("title")).toString());
        entry.insert(QStringLiteral("artist"), track.value(QStringLiteral("artist")).toString());
        entry.insert(QStringLiteral("path"),
                QDir::toNativeSeparators(track.value(QStringLiteral("path")).toString()));
        list.append(entry);
    }
    return list;
}

QVariantList QmlPcSyncProxy::checkList(const QString& kind) const {
    QVariantList list;
    if (kind == QLatin1String("removed")) {
        QSet<QString> hidden;
        for (const QJsonValue& value : readJsonFile(settingsFile(kHiddenFilesFile))
                                               .value(QStringLiteral("files"))
                                               .toArray()) {
            hidden.insert(value.toString());
        }
        const auto add = [&list](const QString& title, const QString& artist, const QString& path) {
            // In the recycle bin or moved away: nothing that could come back.
            if (!QFileInfo::exists(path)) {
                return;
            }
            QVariantMap entry;
            entry.insert(QStringLiteral("title"),
                    title.isEmpty() ? QFileInfo(path).completeBaseName() : title);
            entry.insert(QStringLiteral("artist"), artist);
            entry.insert(QStringLiteral("path"), QDir::toNativeSeparators(path));
            list.append(entry);
        };
        // Title, artist and the spelling of the path from the Mixxx library.
        Library* pLibrary = QmlLibraryProxy::get();
        if (!hidden.isEmpty() && pLibrary && pLibrary->trackCollectionManager() &&
                pLibrary->trackCollectionManager()->internalCollection()) {
            QSqlQuery query(pLibrary->trackCollectionManager()->internalCollection()->database());
            query.setForwardOnly(true);
            if (query.exec(QStringLiteral(
                        "SELECT library.title, library.artist, track_locations.location "
                        "FROM library JOIN track_locations "
                        "ON library.location = track_locations.id"))) {
                while (query.next()) {
                    const QString path = query.value(2).toString();
                    if (hidden.remove(RekordboxFeature::localKey(path))) {
                        add(query.value(0).toString(), query.value(1).toString(), path);
                    }
                }
            }
        }
#ifdef FLXXX3_REKORDBOX_DB
        // Files outside the music folders: what rekordbox knows of them.
        mixxx::flxxx3db::Database db;
        const QString ownDb = s_pConfig ? mixxx::flxxx3db::Database::defaultPath(s_pConfig)
                                        : QString();
        if (!hidden.isEmpty() && QFileInfo::exists(ownDb) && db.open(ownDb)) {
            QSqlQuery query(db.database());
            query.setForwardOnly(true);
            if (query.exec(QStringLiteral(
                        "SELECT tracks.title, tracks.artist, track_files.path FROM tracks "
                        "JOIN track_files ON track_files.track_id = tracks.id "
                        "WHERE track_files.device = 'pc'"))) {
                while (query.next()) {
                    const QString path = query.value(2).toString();
                    if (hidden.remove(RekordboxFeature::localKey(path))) {
                        add(query.value(0).toString(), query.value(1).toString(), path);
                    }
                }
            }
        }
#endif
        for (const QString& key : std::as_const(hidden)) {
            add(QString(), QString(), key);
        }
        std::sort(list.begin(), list.end(), [](const QVariant& a, const QVariant& b) {
            return a.toMap().value(QStringLiteral("path")).toString().compare(
                           b.toMap().value(QStringLiteral("path")).toString(),
                           Qt::CaseInsensitive) < 0;
        });
        return list;
    }
    if (!serverAvailable()) {
        // Phone: "missing" = tracks of the computer that are not on this device, "own" =
        // files of this device the computer does not know; "outside" does not exist here.
        if (kind == QLatin1String("missing")) {
            for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
                const QJsonObject track = value.toObject();
                const QString id = track.value(QStringLiteral("id")).toString();
                if (track.value(QStringLiteral("outside")).toBool() ||
                        m_matches.value(id).value(QStringLiteral("match")).toString() !=
                                QLatin1String("missing")) {
                    continue;
                }
                QVariantMap entry;
                entry.insert(QStringLiteral("title"), track.value(QStringLiteral("title")).toString());
                entry.insert(QStringLiteral("artist"), track.value(QStringLiteral("artist")).toString());
                entry.insert(QStringLiteral("path"), track.value(QStringLiteral("path")).toString());
                entry.insert(QStringLiteral("id"), id);
                entry.insert(QStringLiteral("rekordbox"), !track.value(QStringLiteral("own")).toBool());
                list.append(entry);
            }
        } else if (kind == QLatin1String("own")) {
            for (const QJsonValue& value : std::as_const(m_phoneOnly)) {
                const QJsonObject track = value.toObject();
                QVariantMap entry;
                entry.insert(QStringLiteral("title"), track.value(QStringLiteral("title")).toString());
                entry.insert(QStringLiteral("artist"), track.value(QStringLiteral("artist")).toString());
                entry.insert(QStringLiteral("path"), track.value(QStringLiteral("path")).toString());
                entry.insert(QStringLiteral("id"), track.value(QStringLiteral("id")).toString());
                entry.insert(QStringLiteral("rekordbox"), false);
                list.append(entry);
            }
        }
        std::sort(list.begin(), list.end(), [](const QVariant& a, const QVariant& b) {
            return a.toMap().value(QStringLiteral("path")).toString().compare(
                           b.toMap().value(QStringLiteral("path")).toString(),
                           Qt::CaseInsensitive) < 0;
        });
        return list;
    }
    // Not in rekordbox: is a file of the same name in rekordbox somewhere else (a copy)?
    QHash<QString, QString> rekordboxByName;
    if (kind == QLatin1String("own")) {
        for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
            const QJsonObject track = value.toObject();
            if (track.value(QStringLiteral("own")).toBool()) {
                continue;
            }
            const QString path = track.value(QStringLiteral("path")).toString();
            if (!path.isEmpty()) {
                rekordboxByName.insert(QFileInfo(path).fileName().toLower(), path);
            }
        }
    }
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        const QString id = track.value(QStringLiteral("id")).toString();
        const QString path = track.value(QStringLiteral("path")).toString();
        const bool missing = m_matches.value(id).value(QStringLiteral("match")).toString() ==
                QLatin1String("missing");
        bool wanted = false;
        if (kind == QLatin1String("missing")) {
            wanted = missing;
        } else if (kind == QLatin1String("outside")) {
            wanted = track.value(QStringLiteral("outside")).toBool() && !missing;
        } else if (kind == QLatin1String("own")) {
            wanted = track.value(QStringLiteral("own")).toBool();
        }
        if (!wanted) {
            continue;
        }
        QVariantMap entry;
        entry.insert(QStringLiteral("title"), track.value(QStringLiteral("title")).toString());
        entry.insert(QStringLiteral("artist"), track.value(QStringLiteral("artist")).toString());
        entry.insert(QStringLiteral("path"), QDir::toNativeSeparators(path));
        entry.insert(QStringLiteral("id"), id);
        entry.insert(QStringLiteral("rekordbox"), !track.value(QStringLiteral("own")).toBool());
        const QString other = rekordboxByName.value(QFileInfo(path).fileName().toLower());
        if (!other.isEmpty()) {
            entry.insert(QStringLiteral("rekordboxPath"), QDir::toNativeSeparators(other));
        }
        list.append(entry);
    }
    std::sort(list.begin(), list.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap().value(QStringLiteral("path")).toString().compare(
                       b.toMap().value(QStringLiteral("path")).toString(), Qt::CaseInsensitive) < 0;
    });
    return list;
}

QVariantList QmlPcSyncProxy::duplicates() const {
    // Only letters and digits, lower case: "Join Me!" and "join me" are the same.
    auto normalized = [](const QString& text) {
        QString out;
        for (const QChar ch : text.toLower()) {
            if (ch.isLetterOrNumber()) {
                out.append(ch);
            }
        }
        return out;
    };
    struct File {
        QString path;
        QString title;
        QString artist;
        bool rekordbox;
    };
    QList<File> files;
    QSet<QString> seenPaths;
    if (!serverAvailable()) {
        // Phone: the files of this device (the found tracks of the computer and the own ones).
        for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
            const QJsonObject track = value.toObject();
            const QString url = m_matches.value(track.value(QStringLiteral("id")).toString())
                                        .value(QStringLiteral("url"))
                                        .toString();
            const QString path = url.isEmpty() ? QString() : QUrl(url).toLocalFile();
            if (path.isEmpty() || seenPaths.contains(path) || !QFileInfo::exists(path)) {
                continue;
            }
            seenPaths.insert(path);
            files.append({path,
                    track.value(QStringLiteral("title")).toString(),
                    track.value(QStringLiteral("artist")).toString(),
                    !track.value(QStringLiteral("own")).toBool()});
            // The same song more than once on this device: the other files too.
            const QStringList candidates = m_matches.value(track.value(QStringLiteral("id")).toString())
                                                   .value(QStringLiteral("candidates"))
                                                   .toStringList();
            for (const QString& other : candidates) {
                if (other.isEmpty() || seenPaths.contains(other) || !QFileInfo::exists(other)) {
                    continue;
                }
                seenPaths.insert(other);
                files.append({other,
                        track.value(QStringLiteral("title")).toString(),
                        track.value(QStringLiteral("artist")).toString(),
                        false});
            }
        }
        for (const QJsonValue& value : std::as_const(m_phoneOnly)) {
            const QJsonObject track = value.toObject();
            const QString path = track.value(QStringLiteral("path")).toString();
            if (path.isEmpty() || seenPaths.contains(path)) {
                continue;
            }
            seenPaths.insert(path);
            files.append({path,
                    track.value(QStringLiteral("title")).toString(),
                    track.value(QStringLiteral("artist")).toString(),
                    false});
        }
    }
    for (const QJsonValue& value : serverAvailable() ? m_library.value(QStringLiteral("tracks")).toArray()
                                                     : QJsonArray()) {
        const QJsonObject track = value.toObject();
        const QString path = track.value(QStringLiteral("path")).toString();
        // Only the music folders of FLXXX3 (not rekordbox tracks elsewhere on the disk).
        if (path.isEmpty() || track.value(QStringLiteral("outside")).toBool() ||
                !QFileInfo::exists(path)) {
            continue;
        }
        const QString key = RekordboxFeature::localKey(path);
        if (seenPaths.contains(key)) {
            continue;
        }
        seenPaths.insert(key);
        files.append({path,
                track.value(QStringLiteral("title")).toString(),
                track.value(QStringLiteral("artist")).toString(),
                !track.value(QStringLiteral("own")).toBool()});
    }
    // Groups: files with the same name (without the ending) or the same artist and title.
    QList<int> parent(files.size());
    for (int i = 0; i < files.size(); ++i) {
        parent[i] = i;
    }
    std::function<int(int)> find = [&](int i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    QHash<QString, int> firstWith;
    auto join = [&](const QString& key, int i) {
        if (key.isEmpty()) {
            return;
        }
        auto it = firstWith.constFind(key);
        if (it == firstWith.constEnd()) {
            firstWith.insert(key, i);
        } else {
            parent[find(i)] = find(it.value());
        }
    };
    for (int i = 0; i < files.size(); ++i) {
        const File& file = files.at(i);
        join(QStringLiteral("f:") + normalized(QFileInfo(file.path).completeBaseName()), i);
        const QString artist = normalized(file.artist);
        const QString title = normalized(file.title);
        if (!artist.isEmpty() && !title.isEmpty()) {
            join(QStringLiteral("t:") + artist + QLatin1Char('|') + title, i);
        }
    }
    QHash<int, QList<int>> groups;
    for (int i = 0; i < files.size(); ++i) {
        groups[find(i)].append(i);
    }
    QVariantList list;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        if (it.value().size() < 2) {
            continue;
        }
        QVariantList members;
        QString title;
        QString artist;
        for (const int i : it.value()) {
            const File& file = files.at(i);
            if (title.isEmpty() || (file.rekordbox && !file.title.isEmpty())) {
                title = file.title;
                artist = file.artist;
            }
            QVariantMap entry;
            entry.insert(QStringLiteral("path"), QDir::toNativeSeparators(file.path));
            entry.insert(QStringLiteral("size"), QFileInfo(file.path).size());
            entry.insert(QStringLiteral("rekordbox"), file.rekordbox);
            members.append(entry);
        }
        QVariantMap group;
        group.insert(QStringLiteral("title"), title);
        group.insert(QStringLiteral("artist"), artist);
        group.insert(QStringLiteral("files"), members);
        list.append(group);
    }
    std::sort(list.begin(), list.end(), [](const QVariant& a, const QVariant& b) {
        const QVariantMap x = a.toMap();
        const QVariantMap y = b.toMap();
        const int byArtist = x.value(QStringLiteral("artist")).toString().compare(
                y.value(QStringLiteral("artist")).toString(), Qt::CaseInsensitive);
        if (byArtist != 0) {
            return byArtist < 0;
        }
        return x.value(QStringLiteral("title")).toString().compare(
                       y.value(QStringLiteral("title")).toString(), Qt::CaseInsensitive) < 0;
    });
    return list;
}

int QmlPcSyncProxy::deleteTracks(const QStringList& trackIds) {
    const int before = m_changes.size();
    kLogger.warning() << "Delete from the rekordbox collection:" << trackIds;
    QStringList ownPaths;
    for (const QString& id : trackIds) {
        if (id.startsWith(QLatin1String("fx:"))) {
            // Only in the library of FLXXX3 (not in rekordbox): taken out of FLXXX3.
            for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
                const QJsonObject track = value.toObject();
                if (track.value(QStringLiteral("id")).toString() == id) {
                    ownPaths.append(track.value(QStringLiteral("path")).toString());
                }
            }
        } else if (!id.isEmpty() && playlistsEditable()) {
            addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("deleteTrack")},
                    {QStringLiteral("track"), id}});
        }
    }
    for (const QString& path : std::as_const(ownPaths)) {
        removeFile(path, false);
    }
    return static_cast<int>(m_changes.size() - before) + static_cast<int>(ownPaths.size());
}

static QStringList askForFolders(const QString& title, const QString& start, bool several) {
    QStringList result;
#ifdef Q_OS_WIN
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IFileOpenDialog* pDialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,
                nullptr,
                CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(&pDialog)))) {
        DWORD options = 0;
        pDialog->GetOptions(&options);
        pDialog->SetOptions(
                options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                (several ? FOS_ALLOWMULTISELECT : 0));
        pDialog->SetTitle(reinterpret_cast<const wchar_t*>(title.utf16()));
        if (!start.isEmpty()) {
            IShellItem* pStart = nullptr;
            const QString native = QDir::toNativeSeparators(start);
            if (SUCCEEDED(SHCreateItemFromParsingName(
                        reinterpret_cast<const wchar_t*>(native.utf16()),
                        nullptr,
                        IID_PPV_ARGS(&pStart)))) {
                pDialog->SetFolder(pStart);
                pStart->Release();
            }
        }
        if (SUCCEEDED(pDialog->Show(GetActiveWindow()))) {
            IShellItemArray* pItems = nullptr;
            if (SUCCEEDED(pDialog->GetResults(&pItems))) {
                DWORD count = 0;
                pItems->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* pItem = nullptr;
                    if (FAILED(pItems->GetItemAt(i, &pItem))) {
                        continue;
                    }
                    PWSTR pPath = nullptr;
                    if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pPath))) {
                        result.append(QDir::fromNativeSeparators(QString::fromWCharArray(pPath)));
                        CoTaskMemFree(pPath);
                    }
                    pItem->Release();
                }
                pItems->Release();
            }
        }
        pDialog->Release();
    }
    if (SUCCEEDED(init)) {
        CoUninitialize();
    }
#else
    Q_UNUSED(title);
    Q_UNUSED(start);
    Q_UNUSED(several);
#endif
    return result;
}

QStringList QmlPcSyncProxy::pickFolders() const {
    return askForFolders(
            QStringLiteral("Choose music folders (several with Ctrl)"), QString(), true);
}

QString QmlPcSyncProxy::pickFolder(const QString& title, const QString& start) const {
    return askForFolders(title, start, false).value(0);
}

// ---- Sort into folders ----

QVariantMap QmlPcSyncProxy::folderRules() const {
    return readJsonFile(settingsFile(kFolderRulesFile)).toVariantMap();
}

void QmlPcSyncProxy::saveFolderRules(const QVariantMap& setup) {
    writeJsonFile(settingsFile(kFolderRulesFile), QJsonObject::fromVariantMap(setup));
}

namespace {

// Does a track fit a condition? A condition without a value fits nothing.
// BPM and key as the lists show them (analysed again in FLXXX3).
QJsonObject withOwnValues(QJsonObject track) {
    const double bpm = track.value(QStringLiteral("ownBpm")).toDouble();
    const QString key = track.value(QStringLiteral("ownKey")).toString();
    if (bpm > 0) {
        track.insert(QStringLiteral("bpm"), bpm);
    }
    if (!key.isEmpty()) {
        track.insert(QStringLiteral("key"), key);
    }
    return track;
}

bool conditionFits(const QVariantMap& condition, const QJsonObject& track) {
    const QString field = condition.value(QStringLiteral("field")).toString();
    const QString op = condition.value(QStringLiteral("op")).toString();
    const QString value = condition.value(QStringLiteral("value")).toString().trimmed();
    if (field == QLatin1String("rating")) {
        bool ok = false;
        const int wanted = value.toInt(&ok);
        const int rating = track.value(field).toInt();
        if (!ok) {
            return false;
        }
        return op == QLatin1String("min") ? rating >= wanted
                : op == QLatin1String("max") ? rating <= wanted
                                             : rating == wanted;
    }
    if (field == QLatin1String("bpm")) {
        bool okFrom = false;
        bool okTo = false;
        const double from = QString(value).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&okFrom);
        const double to = condition.value(QStringLiteral("value2"))
                                  .toString()
                                  .trimmed()
                                  .replace(QLatin1Char(','), QLatin1Char('.'))
                                  .toDouble(&okTo);
        const double bpm = track.value(field).toDouble();
        return okFrom && okTo && bpm > 0 && bpm >= from - 0.005 && bpm <= to + 0.005;
    }
    static const QStringList kTexts = {QStringLiteral("genre"),
            QStringLiteral("comment"),
            QStringLiteral("artist"),
            QStringLiteral("title"),
            QStringLiteral("album"),
            QStringLiteral("key")};
    if (!kTexts.contains(field)) {
        return false;
    }
    const QString text = track.value(field).toString().trimmed();
    if (op == QLatin1String("empty")) {
        return text.isEmpty();
    }
    if (value.isEmpty()) {
        return false;
    }
    if (op == QLatin1String("is")) {
        return text.compare(value, Qt::CaseInsensitive) == 0;
    }
    const bool contains = text.contains(value, Qt::CaseInsensitive);
    return op == QLatin1String("not") ? !contains : contains;
}

// Can the condition fit anything at all (everything filled in)?
bool conditionComplete(const QVariantMap& condition) {
    const QString field = condition.value(QStringLiteral("field")).toString();
    const QString value = condition.value(QStringLiteral("value")).toString().trimmed();
    if (field == QLatin1String("bpm")) {
        return !value.isEmpty() &&
                !condition.value(QStringLiteral("value2")).toString().trimmed().isEmpty();
    }
    return !field.isEmpty() &&
            (condition.value(QStringLiteral("op")).toString() == QLatin1String("empty") ||
                    !value.isEmpty());
}

QString folderKey(const QString& folder) {
    QString key = RekordboxFeature::localKey(folder);
    if (!key.endsWith(QLatin1Char('/'))) {
        key += QLatin1Char('/');
    }
    return key;
}

} // namespace

QVariantMap QmlPcSyncProxy::folderPlan(const QVariantMap& setup) const {
    struct Rule {
        QVariantList conditions;
        QString folder;
        QString key;
        QString problem;
        int toMove = 0;
        int there = 0;
    };
    QList<Rule> rules;
    for (const QVariant& value : setup.value(QStringLiteral("rules")).toList()) {
        const QVariantMap map = value.toMap();
        Rule rule;
        rule.conditions = map.value(QStringLiteral("conditions")).toList();
        rule.folder = QDir::cleanPath(QDir::fromNativeSeparators(
                map.value(QStringLiteral("folder")).toString()));
        if (map.value(QStringLiteral("folder")).toString().isEmpty()) {
            rule.problem = QStringLiteral("Choose a folder");
        } else if (!QFileInfo(rule.folder).isDir()) {
            rule.problem = QStringLiteral("The folder is not there");
        }
        rule.key = folderKey(rule.folder);
        if (rule.conditions.isEmpty() ||
                !std::all_of(rule.conditions.cbegin(),
                        rule.conditions.cend(),
                        [](const QVariant& c) { return conditionComplete(c.toMap()); })) {
            rule.problem = QStringLiteral("Fill in the value");
        }
        rules.append(rule);
    }
    QStringList fromKeys;
    for (const QString& folder : setup.value(QStringLiteral("from")).toStringList()) {
        if (!folder.isEmpty()) {
            fromKeys.append(folderKey(folder));
        }
    }
    QStringList musicKeys;
    Library* pMixxxLibrary = QmlLibraryProxy::get();
    if (pMixxxLibrary && pMixxxLibrary->trackCollectionManager() &&
            pMixxxLibrary->trackCollectionManager()->internalCollection()) {
        const auto directories = pMixxxLibrary->trackCollectionManager()
                                         ->internalCollection()
                                         ->getRootDirectories();
        for (const auto& directory : directories) {
            musicKeys.append(folderKey(directory.path));
        }
    }
    const auto insideOf = [](const QStringList& keys, const QString& key) {
        return std::any_of(keys.cbegin(), keys.cend(), [&key](const QString& folder) {
            return key.startsWith(folder);
        });
    };
    QSet<QString> loaded;
    const auto loadedTracks = PlayerInfo::instance().getLoadedTracks();
    for (const TrackPointer& pTrack : loadedTracks) {
        if (pTrack) {
            loaded.insert(RekordboxFeature::localKey(pTrack->getLocation()));
        }
    }

    QVariantList moves;
    QHash<QString, int> moveOfFile; // a file that is in the collection twice moves once
    QSet<QString> seenThere;
    QSet<QString> targets;
    int unmatched = 0;
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = withOwnValues(value.toObject());
        const QString id = track.value(QStringLiteral("id")).toString();
        const QString path = QDir::cleanPath(QDir::fromNativeSeparators(
                track.value(QStringLiteral("path")).toString()));
        if (track.value(QStringLiteral("path")).toString().isEmpty() ||
                m_matches.value(id).value(QStringLiteral("url")).toString().isEmpty()) {
            continue; // the file is not there
        }
        const QString key = RekordboxFeature::localKey(path);
        const auto known = moveOfFile.constFind(key);
        if (known != moveOfFile.constEnd()) {
            if (known.value() >= 0) {
                QVariantMap move = moves.at(known.value()).toMap();
                move.insert(QStringLiteral("ids"),
                        move.value(QStringLiteral("ids")).toStringList() << id);
                moves[known.value()] = move;
            }
            continue;
        }
        moveOfFile.insert(key, -1);
        const bool inFrom = fromKeys.isEmpty() ? !track.value(QStringLiteral("outside")).toBool()
                                               : insideOf(fromKeys, key);
        int fits = -1;
        for (int i = 0; i < rules.size() && fits < 0; ++i) {
            const QVariantList& conditions = rules.at(i).conditions;
            if (rules.at(i).problem.isEmpty() &&
                    std::all_of(conditions.cbegin(), conditions.cend(), [&track](const QVariant& c) {
                        return conditionFits(c.toMap(), track);
                    })) {
                fits = i;
            }
        }
        if (fits < 0) {
            unmatched += inFrom ? 1 : 0;
            continue;
        }
        Rule& rule = rules[fits];
        if (key.startsWith(rule.key)) {
            ++rule.there; // skipped
            continue;
        }
        if (!inFrom) {
            continue;
        }
        const QString to = rule.folder + (rule.folder.endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) +
                QFileInfo(path).fileName();
        QString problem;
        if (loaded.contains(key)) {
            problem = QStringLiteral("loaded in a deck");
        } else if (QFileInfo::exists(to) || targets.contains(RekordboxFeature::localKey(to))) {
            problem = QStringLiteral("a file of this name is there already");
        } else if (QStorageInfo(path).rootPath() != QStorageInfo(rule.folder).rootPath()) {
            problem = QStringLiteral("the folder is on another drive");
        }
        if (problem.isEmpty()) {
            targets.insert(RekordboxFeature::localKey(to));
            ++rule.toMove;
        }
        moveOfFile.insert(key, static_cast<int>(moves.size()));
        moves.append(QVariantMap{{QStringLiteral("ids"), QStringList{id}},
                {QStringLiteral("title"), track.value(QStringLiteral("title")).toString()},
                {QStringLiteral("artist"), track.value(QStringLiteral("artist")).toString()},
                {QStringLiteral("rating"), track.value(QStringLiteral("rating")).toInt()},
                {QStringLiteral("from"), path},
                {QStringLiteral("to"), to},
                {QStringLiteral("rule"), fits},
                {QStringLiteral("problem"), problem}});
    }
    QVariantList ruleInfos;
    for (const Rule& rule : std::as_const(rules)) {
        ruleInfos.append(QVariantMap{{QStringLiteral("toMove"), rule.toMove},
                {QStringLiteral("there"), rule.there},
                {QStringLiteral("outside"),
                        rule.problem.isEmpty() && !insideOf(musicKeys, rule.key)},
                {QStringLiteral("problem"), rule.problem}});
    }
    return {{QStringLiteral("rules"), ruleInfos},
            {QStringLiteral("moves"), moves},
            {QStringLiteral("unmatched"), unmatched}};
}

QVariantMap QmlPcSyncProxy::moveFiles(const QVariantList& moves) {
    QList<FileMove> list;
    for (const QVariant& value : moves) {
        const QVariantMap map = value.toMap();
        const FileMove move{map.value(QStringLiteral("ids")).toStringList(),
                map.value(QStringLiteral("title")).toString(),
                map.value(QStringLiteral("from")).toString(),
                map.value(QStringLiteral("to")).toString()};
        if (!move.ids.isEmpty() && !move.from.isEmpty() && !move.to.isEmpty() &&
                map.value(QStringLiteral("problem")).toString().isEmpty()) {
            list.append(move);
        }
    }
    return runFileMoves(list, false);
}

QVariantMap QmlPcSyncProxy::lastMove() const {
    QString state;
    QString time;
    const QList<FileMove> moves = loadFileMoves(&state, &time);
    return {{QStringLiteral("count"),
                    state == QLatin1String("done") ? static_cast<int>(moves.size()) : 0},
            {QStringLiteral("time"), time}};
}

QVariantMap QmlPcSyncProxy::undoLastMove() {
    QString state;
    QString time;
    QList<FileMove> moves = loadFileMoves(&state, &time);
    if (state != QLatin1String("done")) {
        moves.clear();
    }
    for (FileMove& move : moves) {
        std::swap(move.from, move.to);
    }
    return runFileMoves(moves, true);
}

void QmlPcSyncProxy::saveFileMoves(const QList<FileMove>& moves, const QString& state) {
    QJsonArray list;
    for (const FileMove& move : moves) {
        list.append(QJsonObject{{QStringLiteral("ids"), QJsonArray::fromStringList(move.ids)},
                {QStringLiteral("title"), move.title},
                {QStringLiteral("from"), move.from},
                {QStringLiteral("to"), move.to}});
    }
    writeJsonFile(settingsFile(kFileMovesFile),
            QJsonObject{{QStringLiteral("state"), state},
                    {QStringLiteral("time"),
                            QDateTime::currentDateTime().toString(
                                    QStringLiteral("yyyy-MM-dd HH:mm"))},
                    {QStringLiteral("moves"), list}});
}

QList<QmlPcSyncProxy::FileMove> QmlPcSyncProxy::loadFileMoves(
        QString* pState, QString* pTime) const {
    const QJsonObject root = readJsonFile(settingsFile(kFileMovesFile));
    *pState = root.value(QStringLiteral("state")).toString();
    *pTime = root.value(QStringLiteral("time")).toString();
    QList<FileMove> moves;
    for (const QJsonValue& value : root.value(QStringLiteral("moves")).toArray()) {
        const QJsonObject move = value.toObject();
        moves.append({move.value(QStringLiteral("ids")).toVariant().toStringList(),
                move.value(QStringLiteral("title")).toString(),
                move.value(QStringLiteral("from")).toString(),
                move.value(QStringLiteral("to")).toString()});
    }
    return moves;
}

QVariantMap QmlPcSyncProxy::runFileMoves(const QList<FileMove>& moves, bool undo) {
    QStringList errors;
    const auto result = [&errors](int moved) {
        return QVariantMap{{QStringLiteral("moved"), moved}, {QStringLiteral("errors"), errors}};
    };
#ifdef FLXXX3_REKORDBOX_DB
    if (moves.isEmpty()) {
        return result(0);
    }
    const bool withRekordbox = usesMasterDb();
    if (withRekordbox) {
        // rekordbox only has its own master.db open (a copy for a test can be written).
        const bool ownDb = QFileInfo(dbPath()).absoluteFilePath().compare(
                                   QFileInfo(RekordboxMasterDb::defaultPath()).absoluteFilePath(),
                                   Qt::CaseInsensitive) == 0;
        if (ownDb && RekordboxMasterDb::rekordboxRunning()) {
            errors.append(QStringLiteral("rekordbox is open. Close it first."));
            return result(0);
        }
    }
    Library* pMixxxLibrary = QmlLibraryProxy::get();
    if ((m_prefetch.isValid() && !m_prefetch.isFinished()) ||
            (pMixxxLibrary && pMixxxLibrary->trackCollectionManager() &&
                    pMixxxLibrary->trackCollectionManager()->isLibraryScanActive())) {
        errors.append(QStringLiteral("The library is being read. Try again in a moment."));
        return result(0);
    }
    if (withRekordbox && RekordboxMasterDb::changeStamp(dbPath()) != m_dbStamp) {
        loadLocalCollection();
        errors.append(QStringLiteral("rekordbox changed something meanwhile. Look at the list again."));
        return result(0);
    }

    // First the note what is going to happen (recoverFileMoves), then the files.
    // If nothing is moved in the end, the run before can still be undone.
    const QJsonObject before = readJsonFile(settingsFile(kFileMovesFile));
    saveFileMoves(moves, QStringLiteral("moving"));
    QList<FileMove> done;
    for (const FileMove& move : moves) {
        const QString name = QFileInfo(move.from).fileName();
        if (!QFileInfo::exists(move.from)) {
            errors.append(name + QStringLiteral(": the file is not there"));
            continue;
        }
        if (QFileInfo::exists(move.to)) {
            errors.append(name + QStringLiteral(": a file of this name is there already"));
            continue;
        }
        if (undo) {
            QDir().mkpath(QFileInfo(move.to).absolutePath());
        }
        QFile file(move.from);
        if (!file.rename(move.to)) {
            errors.append(name + QStringLiteral(": ") + file.errorString());
            continue;
        }
        done.append(move);
    }
    const auto putBack = [&done, &errors]() {
        for (const FileMove& move : std::as_const(done)) {
            if (!QFile::rename(move.to, move.from)) {
                errors.append(QStringLiteral("Not put back: ") +
                        QDir::toNativeSeparators(move.to));
            }
        }
    };
    if (withRekordbox && !done.isEmpty()) {
        QJsonArray changes;
        for (const FileMove& move : std::as_const(done)) {
            for (const QString& id : move.ids) {
                if (!id.startsWith(QLatin1String("fx:"))) {
                    changes.append(QJsonObject{{QStringLiteral("op"), QStringLiteral("moveFile")},
                            {QStringLiteral("track"), id},
                            {QStringLiteral("from"), move.from},
                            {QStringLiteral("to"), move.to}});
                }
            }
        }
        QString error;
        if (!changes.isEmpty() &&
                !RekordboxMasterDb::applyChanges(dbPath(), changes, true, &m_newIds, &error)) {
            // All or nothing: the files go back to where rekordbox looks for them.
            putBack();
            errors.prepend(QStringLiteral("Nothing was moved, rekordbox cannot be written: ") + error);
            writeJsonFile(settingsFile(kFileMovesFile), before);
            return result(0);
        }
        m_lastBackup = QDateTime::currentDateTimeUtc();
        m_writtenStamp = RekordboxMasterDb::changeStamp(dbPath());
    }
    if (done.isEmpty()) {
        writeJsonFile(settingsFile(kFileMovesFile), before);
        return result(0);
    }
    fileMovesDone(done);
    // Undo: what could not be put back can be tried again.
    if (undo) {
        QList<FileMove> left;
        for (const FileMove& move : moves) {
            if (QFileInfo::exists(move.from)) {
                left.append({move.ids, move.title, move.to, move.from});
            }
        }
        saveFileMoves(left, QStringLiteral("done"));
    } else {
        saveFileMoves(done, QStringLiteral("done"));
    }
    kLogger.warning() << done.size() << "of" << moves.size()
                      << (undo ? "files put back" : "files moved into folders") << errors;
    m_dbStamp = 0;
    m_foldersStamp = 0;
    loadLocalCollection();
    return result(static_cast<int>(done.size()));
#else
    Q_UNUSED(moves);
    Q_UNUSED(undo);
    return result(0);
#endif
}

void QmlPcSyncProxy::fileMovesDone(const QList<FileMove>& moves) {
#ifdef FLXXX3_REKORDBOX_DB
    if (moves.isEmpty()) {
        return;
    }
    QList<QPair<QString, QString>> paths;
    QHash<QString, QString> newPaths;
    QVariantMap urls;
    for (const FileMove& move : moves) {
        paths.append({move.from, move.to});
        newPaths.insert(RekordboxFeature::localKey(move.from), move.to);
        urls.insert(QUrl::fromLocalFile(move.from).toString(),
                QUrl::fromLocalFile(move.to).toString());
    }
    Library* pMixxxLibrary = QmlLibraryProxy::get();
    if (pMixxxLibrary && pMixxxLibrary->trackCollectionManager() &&
            pMixxxLibrary->trackCollectionManager()->internalCollection()) {
        pMixxxLibrary->trackCollectionManager()->internalCollection()->relocateFiles(paths);
    }
    mixxx::flxxx3db::Database db;
    if (s_pConfig && db.open(mixxx::flxxx3db::Database::defaultPath(s_pConfig)) && db.begin()) {
        QHash<QString, QString> stored; // key -> the path as it is stored
        QSqlQuery query(db.database());
        query.exec(QStringLiteral("SELECT path FROM track_files WHERE device = 'pc'"));
        while (query.next()) {
            const QString path = query.value(0).toString();
            stored.insert(RekordboxFeature::localKey(path), path);
        }
        query.prepare(QStringLiteral(
                "UPDATE OR REPLACE track_files SET path = :to WHERE device = 'pc' AND path = :from"));
        for (auto it = newPaths.cbegin(); it != newPaths.cend(); ++it) {
            if (stored.contains(it.key())) {
                query.bindValue(QStringLiteral(":to"), it.value());
                query.bindValue(QStringLiteral(":from"), stored.value(it.key()));
                query.exec();
            }
        }
        db.commit();
    }
    RekordboxFeature::moveLocalStamps(paths);
    // A file that was taken out of FLXXX3 once lay at the new place: the one moved there now
    // must not be hidden with it.
    {
        QSet<QString> places;
        for (const FileMove& move : moves) {
            places.insert(RekordboxFeature::localKey(move.to));
        }
        QJsonObject root = readJsonFile(settingsFile(kHiddenFilesFile));
        const QJsonArray files = root.value(QStringLiteral("files")).toArray();
        QJsonArray left;
        for (const QJsonValue& value : files) {
            if (!places.contains(value.toString())) {
                left.append(value);
            }
        }
        if (left.size() != files.size()) {
            root.insert(QStringLiteral("files"), left);
            writeJsonFile(settingsFile(kHiddenFilesFile), root);
        }
    }
    if (QmlTrackNotesProxy::instance()) {
        QmlTrackNotesProxy::instance()->moveFiles(paths);
    }
    // The edits of the tag view and the earlier names of a file follow it.
    bool tagEdits = false;
    for (TagJob& job : m_tagJobs) {
        const auto it = newPaths.constFind(RekordboxFeature::localKey(job.path));
        if (it != newPaths.constEnd()) {
            job.path = it.value();
            tagEdits = true;
        }
    }
    for (int i = 0; i < m_tagsDone.size(); ++i) {
        QJsonObject edit = m_tagsDone.at(i).toObject();
        const auto it = newPaths.constFind(
                RekordboxFeature::localKey(edit.value(QStringLiteral("path")).toString()));
        if (it != newPaths.constEnd()) {
            edit.insert(QStringLiteral("path"), it.value());
            m_tagsDone[i] = edit;
            tagEdits = true;
        }
    }
    for (auto it = newPaths.cbegin(); it != newPaths.cend(); ++it) {
        const QJsonValue names = m_oldNames.take(it.key());
        if (names.isArray()) {
            m_oldNames.insert(RekordboxFeature::localKey(it.value()), names);
            tagEdits = true;
        }
    }
    if (tagEdits) {
        saveTagEdits();
    }
    for (QJsonArray* pPending : {&m_pendingTracks, &m_pendingFields}) {
        for (int i = 0; i < pPending->size(); ++i) {
            QJsonObject pending = pPending->at(i).toObject();
            const auto it = newPaths.constFind(RekordboxFeature::localKey(
                    pending.value(QStringLiteral("path")).toString()));
            if (it != newPaths.constEnd()) {
                pending.insert(QStringLiteral("path"), QDir::toNativeSeparators(it.value()));
                (*pPending)[i] = pending;
            }
        }
    }
    saveChanges();
    // Shown at once (the library is read again in the background).
    QJsonArray tracks = m_library.value(QStringLiteral("tracks")).toArray();
    for (int i = 0; i < tracks.size(); ++i) {
        QJsonObject track = tracks.at(i).toObject();
        const auto it = newPaths.constFind(
                RekordboxFeature::localKey(track.value(QStringLiteral("path")).toString()));
        if (it == newPaths.constEnd()) {
            continue;
        }
        track.insert(QStringLiteral("path"), it.value());
        track.insert(QStringLiteral("file"), QFileInfo(it.value()).fileName());
        tracks[i] = track;
        QVariantMap match;
        match.insert(QStringLiteral("url"), QUrl::fromLocalFile(it.value()).toString());
        match.insert(QStringLiteral("match"), QStringLiteral("path"));
        m_matches.insert(track.value(QStringLiteral("id")).toString(), match);
    }
    m_library.insert(QStringLiteral("tracks"), tracks);
    emit filesMoved(urls);
    emit libraryChanged();
#else
    Q_UNUSED(moves);
#endif
}

void QmlPcSyncProxy::recoverFileMoves() {
    QString state;
    QString time;
    const QList<FileMove> moves = loadFileMoves(&state, &time);
    if (state != QLatin1String("moving")) {
        return;
    }
    // rekordbox is written in one go: where it has the new place the move is finished, where
    // it has the old one (or does not know the file) the file goes back.
    QHash<QString, QString> pathOf;
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        pathOf.insert(track.value(QStringLiteral("id")).toString(),
                RekordboxFeature::localKey(track.value(QStringLiteral("path")).toString()));
    }
    QList<FileMove> done;
    for (const FileMove& move : moves) {
        if (QFileInfo::exists(move.from) || !QFileInfo::exists(move.to)) {
            continue; // was not moved
        }
        if (pathOf.value(move.ids.value(0)) == RekordboxFeature::localKey(move.to)) {
            done.append(move);
        } else if (!QFile::rename(move.to, move.from)) {
            kLogger.warning() << "Cannot put back" << move.to;
        }
    }
    kLogger.warning() << "FLXXX3 was ended while files were moved:" << done.size() << "of"
                      << moves.size() << "are moved, the others are back";
    fileMovesDone(done);
    saveFileMoves(done, QStringLiteral("done"));
    m_dbStamp = 0;
    m_foldersStamp = 0;
    loadLocalCollection();
}

void QmlPcSyncProxy::restoreFiles(const QStringList& paths) {
    QSet<QString> keys;
    for (const QString& path : paths) {
        keys.insert(RekordboxFeature::localKey(path));
    }
    const QString filePath = settingsFile(kHiddenFilesFile);
    QJsonObject root = readJsonFile(filePath);
    const QJsonArray files = root.value(QStringLiteral("files")).toArray();
    QJsonArray rest;
    for (const QJsonValue& value : files) {
        if (!keys.contains(value.toString())) {
            rest.append(value);
        }
    }
    if (rest.size() == files.size()) {
        return;
    }
    root.insert(QStringLiteral("files"), rest);
    writeJsonFile(filePath, root);
    kLogger.warning() << "Back in FLXXX3:" << (files.size() - rest.size()) << "files";
    if (serverAvailable()) {
        m_dbStamp = 0;
        m_foldersStamp = 0;
        loadLocalCollection();
    } else {
        rematch();
    }
}

QString QmlPcSyncProxy::removeFile(const QString& pathOrUrl, bool fromDisk) {
    return removeFiles(QStringList{pathOrUrl}, fromDisk);
}

QString QmlPcSyncProxy::removeFiles(const QStringList& pathsOrUrls, bool fromDisk) {
    const QString filePath = settingsFile(kHiddenFilesFile);
    QJsonObject root = readJsonFile(filePath);
    QJsonArray files = root.value(QStringLiteral("files")).toArray();
    QStringList errors;
    int done = 0;
    for (const QString& pathOrUrl : pathsOrUrls) {
        QString path = pathOrUrl;
        if (path.startsWith(QLatin1String("file:"))) {
            path = QUrl(path).toLocalFile();
        }
        if (path.isEmpty()) {
            continue;
        }
        if (fromDisk && QFileInfo::exists(path)) {
            QFile file(path);
#ifdef __ANDROID__
            // Phone: there is no recycle bin, the file is deleted.
            const bool done = file.remove();
#else
            // Into the recycle bin (it can be brought back from there).
            const bool done = file.moveToTrash();
#endif
            if (!done) {
                kLogger.warning() << "File cannot be removed:" << path << file.errorString();
                errors.append(QDir::toNativeSeparators(path) + QStringLiteral(": ") +
                        file.errorString());
                continue;
            }
        }
        const QString key = RekordboxFeature::localKey(path);
        if (!files.contains(key)) {
            files.append(key);
        }
        ++done;
        kLogger.warning() << (fromDisk ? "Moved to the recycle bin:" : "Taken out of FLXXX3:")
                          << path;
    }
    if (done > 0) {
        root.insert(QStringLiteral("files"), files);
        writeJsonFile(filePath, root);
        // Read again at once (also when master.db did not change), once for all files.
        if (serverAvailable()) {
            m_dbStamp = 0;
            m_foldersStamp = 0;
            loadLocalCollection();
        } else {
            rematch();
        }
    }
    if (errors.isEmpty()) {
        return QString();
    }
    return (serverAvailable() ? QStringLiteral("Not moved to the recycle bin:\n")
                              : QStringLiteral("Not deleted:\n")) +
            errors.join(QLatin1Char('\n'));
}

void QmlPcSyncProxy::revealFile(const QString& pathOrUrl) const {
    QString path = pathOrUrl;
    if (path.startsWith(QLatin1String("file:"))) {
        path = QUrl(path).toLocalFile();
    }
    if (path.isEmpty()) {
        return;
    }
    const QFileInfo info(path);
#ifdef Q_OS_WIN
    // Explorer with the file marked; if the file is gone, its folder.
    QProcess process;
    process.setProgram(QStringLiteral("explorer.exe"));
    if (info.exists()) {
        process.setNativeArguments(QStringLiteral("/select,\"%1\"")
                                           .arg(QDir::toNativeSeparators(info.absoluteFilePath())));
    } else {
        process.setNativeArguments(QStringLiteral("\"%1\"")
                                           .arg(QDir::toNativeSeparators(info.absolutePath())));
    }
    process.startDetached();
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
#endif
}

QString QmlPcSyncProxy::trackIdForUrl(const QString& url) const {
    if (url.isEmpty()) {
        return QString();
    }
    const QString wanted = localFile(url);
    for (auto it = m_matches.constBegin(); it != m_matches.constEnd(); ++it) {
        const QString matchUrl = it.value().value(QStringLiteral("url")).toString();
        if (!matchUrl.isEmpty() && localFile(matchUrl) == wanted) {
            return it.key();
        }
    }
    return QString();
}

QString QmlPcSyncProxy::resolvePlaylistId(const QString& id) const {
    if (m_newIds.contains(id)) {
        return m_newIds.value(id);
    }
    return m_library.value(QStringLiteral("newIds")).toObject().value(id).toString(id);
}

bool QmlPcSyncProxy::addToPlaylist(const QString& playlistId, const QString& trackId) {
    if (!playlistsEditable() || playlistId.isEmpty() || trackId.isEmpty()) {
        return false;
    }
    addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("add")},
            {QStringLiteral("playlist"), resolvePlaylistId(playlistId)},
            {QStringLiteral("track"), trackId}});
    return true;
}

bool QmlPcSyncProxy::removeFromPlaylist(const QString& playlistId, const QString& trackId) {
    if (!playlistsEditable() || playlistId.isEmpty() || trackId.isEmpty()) {
        return false;
    }
    addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("remove")},
            {QStringLiteral("playlist"), resolvePlaylistId(playlistId)},
            {QStringLiteral("track"), trackId}});
    return true;
}

int QmlPcSyncProxy::addTracksToPlaylist(const QString& playlistId, const QStringList& trackIds) {
    const auto before = m_changes.size();
    m_collectChanges = true;
    for (const QString& trackId : trackIds) {
        addToPlaylist(playlistId, trackId);
    }
    m_collectChanges = false;
    const int count = static_cast<int>(m_changes.size() - before);
    if (count > 0) {
        changesAdded();
    }
    return count;
}

int QmlPcSyncProxy::removeTracksFromPlaylist(
        const QString& playlistId, const QStringList& trackIds) {
    const auto before = m_changes.size();
    m_collectChanges = true;
    for (const QString& trackId : trackIds) {
        removeFromPlaylist(playlistId, trackId);
    }
    m_collectChanges = false;
    const int count = static_cast<int>(m_changes.size() - before);
    if (count > 0) {
        changesAdded();
    }
    return count;
}

void QmlPcSyncProxy::moveTracksInPlaylist(const QString& playlistId, const QVariantList& moves) {
    const auto before = m_changes.size();
    m_collectChanges = true;
    for (const QVariant& value : moves) {
        const QVariantMap move = value.toMap();
        moveInPlaylist(playlistId,
                move.value(QStringLiteral("track")).toString(),
                move.value(QStringLiteral("nth")).toInt(),
                move.value(QStringLiteral("before")).toString(),
                move.value(QStringLiteral("beforeNth")).toInt());
    }
    m_collectChanges = false;
    if (m_changes.size() != before) {
        changesAdded();
    }
}

bool QmlPcSyncProxy::isPlaylist(const QString& playlistId) const {
    QJsonArray playlists = m_library.value(QStringLiteral("playlists")).toArray();
    bool normal = false;
    editPlaylistNode(playlists, resolvePlaylistId(playlistId), [&](QJsonArray& nodes, int index) {
        normal = !nodes.at(index).toObject().value(QStringLiteral("folder")).toBool();
    });
    return normal;
}

bool QmlPcSyncProxy::moveInPlaylist(const QString& playlistId,
        const QString& trackId,
        int nth,
        const QString& beforeId,
        int beforeNth) {
    // Files only the phone has are in no playlist of the computer: they stay at the end.
    // (Tracks rekordbox does not know yet, "fx:", keep their place in m_pendingTracks.)
    const auto unknown = [](const QString& id) {
        return id.startsWith(QLatin1String("ph:"));
    };
    if (!playlistsEditable() || playlistId.isEmpty() || trackId.isEmpty() || unknown(trackId)) {
        return false;
    }
    addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("moveTrack")},
            {QStringLiteral("playlist"), resolvePlaylistId(playlistId)},
            {QStringLiteral("track"), trackId},
            {QStringLiteral("nth"), nth},
            {QStringLiteral("before"), unknown(beforeId) ? QString() : beforeId},
            {QStringLiteral("beforeNth"), beforeNth}});
    return true;
}

QString QmlPcSyncProxy::createPlaylist(const QString& parentId, const QString& name, bool folder) {
    if (!playlistsEditable() || name.trimmed().isEmpty()) {
        return QString();
    }
    const QString id = QStringLiteral("new-") + randomHex(8);
    addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("create")},
            {QStringLiteral("id"), id},
            {QStringLiteral("parent"), parentId.isEmpty() ? QString() : resolvePlaylistId(parentId)},
            {QStringLiteral("name"), name.trimmed()},
            {QStringLiteral("folder"), folder}});
    return id;
}

bool QmlPcSyncProxy::renamePlaylist(const QString& playlistId, const QString& name) {
    if (!playlistsEditable() || playlistId.isEmpty() || name.trimmed().isEmpty()) {
        return false;
    }
    addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("rename")},
            {QStringLiteral("playlist"), resolvePlaylistId(playlistId)},
            {QStringLiteral("name"), name.trimmed()}});
    return true;
}

bool QmlPcSyncProxy::movePlaylist(
        const QString& playlistId, const QString& parentId, const QString& beforeId) {
    if (!playlistsEditable() || playlistId.isEmpty()) {
        return false;
    }
    addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("move")},
            {QStringLiteral("playlist"), resolvePlaylistId(playlistId)},
            {QStringLiteral("parent"), parentId.isEmpty() ? QString() : resolvePlaylistId(parentId)},
            {QStringLiteral("before"), beforeId.isEmpty() ? QString() : resolvePlaylistId(beforeId)}});
    return true;
}

bool QmlPcSyncProxy::deletePlaylist(const QString& playlistId) {
    if (!playlistsEditable() || playlistId.isEmpty()) {
        return false;
    }
    addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("delete")},
            {QStringLiteral("playlist"), resolvePlaylistId(playlistId)}});
    return true;
}

void QmlPcSyncProxy::writeChangesNow() {
    if (serverAvailable()) {
        writeChanges();
    } else {
        sendChanges();
    }
}

void QmlPcSyncProxy::addChange(QJsonObject change) {
    if (!change.contains(QStringLiteral("uid"))) {
        change.insert(QStringLiteral("uid"), randomHex(8));
    }
    // In words, with the names as they are now (before the change).
    change.insert(QStringLiteral("text"), describeChange(change));
    if (serverAvailable()) {
        addRekordboxPlace(&change);
    }
    if (!applyToLibrary(change)) {
        return; // nothing changes (already in the playlist, playlist gone, ...)
    }
    m_changes.append(change);
    const QString op = change.value(QStringLiteral("op")).toString();
    if (op != QLatin1String("field") && op != QLatin1String("moveFile")) {
        m_listsChanged = true;
    }
    if (serverAvailable()) {
        m_seenUids.append(change.value(QStringLiteral("uid")).toString());
    }
    if (!m_collectChanges) {
        changesAdded();
    }
}

void QmlPcSyncProxy::changesAdded() {
    if (serverAvailable()) {
        takeOwnTrackChanges();
    } else {
        saveLibrary();
    }
    saveChanges();
    emit changesChanged();
    // Only values of tracks (stars, comment, title ...): the lists stay as they are, the rows
    // show the new value through the notes (building all rows again makes the list twitch).
    if (m_listsChanged || !serverAvailable()) {
        emit libraryChanged();
    }
    m_listsChanged = false;
    // Computer: written into master.db only with EXPORT TO REKORDBOX.
    if (!serverAvailable() && m_pcOnline) {
        sendChanges();
    }
}

// The change in the collection in memory (shows at once). False: nothing to change.
bool QmlPcSyncProxy::applyToLibrary(const QJsonObject& change) {
    const QString op = change.value(QStringLiteral("op")).toString();
    QJsonArray playlists = m_library.value(QStringLiteral("playlists")).toArray();
    QString playlist = change.value(QStringLiteral("playlist")).toString();
    // A playlist made earlier may have its rekordbox id by now.
    const QString resolved = resolvePlaylistId(playlist);
    bool changed = false;
    if (op == QLatin1String("field")) {
        // A star rating, comment or text of a track.
        const QString track = change.value(QStringLiteral("track")).toString();
        QJsonArray tracks = m_library.value(QStringLiteral("tracks")).toArray();
        for (int i = 0; i < tracks.size(); ++i) {
            QJsonObject entry = tracks.at(i).toObject();
            if (entry.value(QStringLiteral("id")).toString() == track) {
                entry.insert(change.value(QStringLiteral("field")).toString(),
                        change.value(QStringLiteral("value")));
                tracks[i] = entry;
                m_library.insert(QStringLiteral("tracks"), tracks);
                return true;
            }
        }
        return false;
    }
    if (op == QLatin1String("moveFile")) {
        return true; // a renamed file: fileMovesDone() and applyRenames()
    }
    if (op == QLatin1String("cues")) {
        // Shown at once by the deck; the list of the computer has no cues.
        const QString track = change.value(QStringLiteral("track")).toString();
        for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
            if (value.toObject().value(QStringLiteral("id")).toString() == track) {
                return true;
            }
        }
        return false;
    }
    if (op == QLatin1String("deleteTrack")) {
        // Out of the collection and out of every playlist.
        const QString track = change.value(QStringLiteral("track")).toString();
        QJsonArray tracks = m_library.value(QStringLiteral("tracks")).toArray();
        for (int i = tracks.size() - 1; i >= 0; --i) {
            if (tracks.at(i).toObject().value(QStringLiteral("id")).toString() == track) {
                tracks.removeAt(i);
                changed = true;
            }
        }
        if (!changed) {
            return false;
        }
        m_library.insert(QStringLiteral("tracks"), tracks);
        std::function<void(QJsonArray&)> strip = [&](QJsonArray& nodes) {
            for (int i = 0; i < nodes.size(); ++i) {
                QJsonObject node = nodes.at(i).toObject();
                QJsonArray children = node.value(QStringLiteral("children")).toArray();
                if (!children.isEmpty()) {
                    strip(children);
                    node.insert(QStringLiteral("children"), children);
                }
                if (node.contains(QStringLiteral("tracks"))) {
                    QJsonArray list = node.value(QStringLiteral("tracks")).toArray();
                    for (int j = list.size() - 1; j >= 0; --j) {
                        if (list.at(j).toString() == track) {
                            list.removeAt(j);
                        }
                    }
                    node.insert(QStringLiteral("tracks"), list);
                }
                nodes[i] = node;
            }
        };
        strip(playlists);
        m_library.insert(QStringLiteral("playlists"), playlists);
        return true;
    }
    if (op == QLatin1String("add") || op == QLatin1String("remove")) {
        const QString track = change.value(QStringLiteral("track")).toString();
        auto edit = [&](QJsonArray& nodes, int index) {
            QJsonObject node = nodes.at(index).toObject();
            if (node.value(QStringLiteral("folder")).toBool()) {
                return;
            }
            QJsonArray tracks = node.value(QStringLiteral("tracks")).toArray();
            if (op == QLatin1String("add")) {
                if (tracks.contains(track)) {
                    return;
                }
                tracks.append(track);
            } else {
                for (int i = tracks.size() - 1; i >= 0; --i) {
                    if (tracks.at(i).toString() == track) {
                        tracks.removeAt(i);
                        changed = true;
                    }
                }
                if (!changed) {
                    return;
                }
            }
            changed = true;
            node.insert(QStringLiteral("tracks"), tracks);
            nodes[index] = node;
        };
        if (!editPlaylistNode(playlists, playlist, edit) && resolved != playlist) {
            editPlaylistNode(playlists, resolved, edit);
        }
    } else if (op == QLatin1String("moveTrack")) {
        const QString track = change.value(QStringLiteral("track")).toString();
        const QString before = change.value(QStringLiteral("before")).toString();
        auto edit = [&](QJsonArray& nodes, int index) {
            QJsonObject node = nodes.at(index).toObject();
            QJsonArray tracks = node.value(QStringLiteral("tracks")).toArray();
            const int from = indexOfTrack(tracks, track, change.value(QStringLiteral("nth")).toInt());
            if (node.value(QStringLiteral("folder")).toBool() || from < 0) {
                return;
            }
            int to = before.isEmpty()
                    ? -1
                    : indexOfTrack(tracks, before, change.value(QStringLiteral("beforeNth")).toInt());
            const QString known = change.value(QStringLiteral("rbBefore")).toString();
            if (to < 0 && !known.isEmpty()) {
                // (The marked tracks come in later, see resolvePendingTracks().)
                to = indexOfTrack(tracks, known, change.value(QStringLiteral("rbBeforeNth")).toInt());
            }
            if (to < 0) {
                to = static_cast<int>(tracks.size());
            }
            if (to == from || to == from + 1) {
                return; // there already
            }
            tracks.removeAt(from);
            tracks.insert(to > from ? to - 1 : to, track);
            changed = true;
            node.insert(QStringLiteral("tracks"), tracks);
            nodes[index] = node;
        };
        if (!editPlaylistNode(playlists, playlist, edit) && resolved != playlist) {
            editPlaylistNode(playlists, resolved, edit);
        }
    } else if (op == QLatin1String("create")) {
        QJsonObject node;
        const bool folder = change.value(QStringLiteral("folder")).toBool();
        node.insert(QStringLiteral("id"), change.value(QStringLiteral("id")).toString());
        node.insert(QStringLiteral("name"), change.value(QStringLiteral("name")).toString());
        node.insert(QStringLiteral("folder"), folder);
        node.insert(folder ? QStringLiteral("children") : QStringLiteral("tracks"), QJsonArray());
        const QString parent = change.value(QStringLiteral("parent")).toString();
        if (parent.isEmpty() || parent == QLatin1String("root")) {
            playlists.append(node);
            changed = true;
        } else {
            auto edit = [&](QJsonArray& nodes, int index) {
                QJsonObject folderNode = nodes.at(index).toObject();
                if (!folderNode.value(QStringLiteral("folder")).toBool()) {
                    return;
                }
                QJsonArray children = folderNode.value(QStringLiteral("children")).toArray();
                children.append(node);
                folderNode.insert(QStringLiteral("children"), children);
                nodes[index] = folderNode;
                changed = true;
            };
            if (!editPlaylistNode(playlists, parent, edit)) {
                editPlaylistNode(playlists, resolvePlaylistId(parent), edit);
            }
        }
    } else if (op == QLatin1String("rename")) {
        const QString name = change.value(QStringLiteral("name")).toString();
        auto edit = [&](QJsonArray& nodes, int index) {
            QJsonObject node = nodes.at(index).toObject();
            if (node.value(QStringLiteral("name")).toString() == name) {
                return;
            }
            node.insert(QStringLiteral("name"), name);
            nodes[index] = node;
            changed = true;
        };
        if (!editPlaylistNode(playlists, playlist, edit) && resolved != playlist) {
            editPlaylistNode(playlists, resolved, edit);
        }
    } else if (op == QLatin1String("move")) {
        // Into another folder ("" = top level) and / or to another place: before `before`
        // ("" = at the end).
        const QString id = resolved;
        const QString parent = resolvePlaylistId(change.value(QStringLiteral("parent")).toString());
        const QString before = resolvePlaylistId(change.value(QStringLiteral("before")).toString());
        QJsonObject node;
        editPlaylistNode(playlists, id, [&](QJsonArray& nodes, int index) {
            node = nodes.at(index).toObject();
        });
        const bool toRoot = parent.isEmpty() || parent == QLatin1String("root");
        bool parentOk = toRoot;
        if (!toRoot) {
            editPlaylistNode(playlists, parent, [&](QJsonArray& nodes, int index) {
                parentOk = nodes.at(index).toObject().value(QStringLiteral("folder")).toBool();
            });
        }
        // Not into itself or a folder inside it, not before itself.
        if (node.isEmpty() || !parentOk || (!toRoot && containsPlaylist(node, parent)) ||
                before == id) {
            return false;
        }
        QJsonArray moved = playlists;
        editPlaylistNode(moved, id, [&](QJsonArray& nodes, int index) {
            nodes.removeAt(index);
        });
        auto insertInto = [&](QJsonArray& nodes) {
            int at = nodes.size();
            for (int i = 0; i < nodes.size(); ++i) {
                if (!before.isEmpty() &&
                        nodes.at(i).toObject().value(QStringLiteral("id")).toString() == before) {
                    at = i;
                    break;
                }
            }
            nodes.insert(at, node);
        };
        if (toRoot) {
            insertInto(moved);
        } else {
            editPlaylistNode(moved, parent, [&](QJsonArray& nodes, int index) {
                QJsonObject folderNode = nodes.at(index).toObject();
                QJsonArray children = folderNode.value(QStringLiteral("children")).toArray();
                insertInto(children);
                folderNode.insert(QStringLiteral("children"), children);
                nodes[index] = folderNode;
            });
        }
        if (moved != playlists) {
            playlists = moved;
            changed = true;
        }
    } else if (op == QLatin1String("delete")) {
        auto edit = [&](QJsonArray& nodes, int index) {
            nodes.removeAt(index);
            changed = true;
        };
        if (!editPlaylistNode(playlists, playlist, edit) && resolved != playlist) {
            editPlaylistNode(playlists, resolved, edit);
        }
    }
    if (changed) {
        m_library.insert(QStringLiteral("playlists"), playlists);
    }
    return changed;
}

void QmlPcSyncProxy::loadChanges() {
    const QJsonObject root = readJsonFile(settingsFile(kChangesFile));
    m_changes = root.value(QStringLiteral("changes")).toArray();
    m_newIds.clear();
    const QJsonObject newIds = root.value(QStringLiteral("newIds")).toObject();
    for (auto it = newIds.constBegin(); it != newIds.constEnd(); ++it) {
        m_newIds.insert(it.key(), it.value().toString());
    }
    m_pendingTracks = root.value(QStringLiteral("pending")).toArray();
    m_pendingFields = root.value(QStringLiteral("pendingFields")).toArray();
    m_seenUids.clear();
    for (const QJsonValue& uid : root.value(QStringLiteral("seen")).toArray()) {
        m_seenUids.append(uid.toString());
    }
}

void QmlPcSyncProxy::saveChanges() {
    QJsonObject newIds;
    for (auto it = m_newIds.constBegin(); it != m_newIds.constEnd(); ++it) {
        newIds.insert(it.key(), it.value());
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), kProtocol);
    root.insert(QStringLiteral("changes"), m_changes);
    root.insert(QStringLiteral("newIds"), newIds);
    root.insert(QStringLiteral("pending"), m_pendingTracks);
    root.insert(QStringLiteral("pendingFields"), m_pendingFields);
    root.insert(QStringLiteral("seen"), QJsonArray::fromStringList(m_seenUids));
    writeJsonFile(settingsFile(kChangesFile), root);
}

void QmlPcSyncProxy::setChangesState(const QString& state) {
    if (state == m_changesState) {
        return;
    }
    m_changesState = state;
    emit changesChanged();
}

void QmlPcSyncProxy::addRekordboxPlace(QJsonObject* pChange) const {
    if (pChange->value(QStringLiteral("op")).toString() != QLatin1String("moveTrack") ||
            !pChange->value(QStringLiteral("before"))
                    .toString()
                    .startsWith(QLatin1String("fx:"))) {
        return;
    }
    QJsonArray playlists = m_library.value(QStringLiteral("playlists")).toArray();
    editPlaylistNode(playlists,
            resolvePlaylistId(pChange->value(QStringLiteral("playlist")).toString()),
            [&](QJsonArray& nodes, int index) {
                const QJsonArray tracks =
                        nodes.at(index).toObject().value(QStringLiteral("tracks")).toArray();
                const int at = indexOfTrack(tracks,
                        pChange->value(QStringLiteral("before")).toString(),
                        pChange->value(QStringLiteral("beforeNth")).toInt());
                const auto [id, nth] = nextInRekordbox(tracks, at);
                pChange->insert(QStringLiteral("rbBefore"), id);
                pChange->insert(QStringLiteral("rbBeforeNth"), nth);
            });
}

void QmlPcSyncProxy::savePendingPlaces() {
    if (m_pendingTracks.isEmpty()) {
        return;
    }
    QHash<QString, QString> keys; // "fx:" id -> file
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        const QString id = track.value(QStringLiteral("id")).toString();
        if (id.startsWith(QLatin1String("fx:"))) {
            keys.insert(id, RekordboxFeature::localKey(track.value(QStringLiteral("path")).toString()));
        }
    }
    QStringList order; // the playlists
    QHash<QString, QList<QJsonObject>> entries;
    for (const QJsonValue& value : std::as_const(m_pendingTracks)) {
        const QJsonObject entry = value.toObject();
        const QString playlist = resolvePlaylistId(entry.value(QStringLiteral("playlist")).toString());
        if (!order.contains(playlist)) {
            order.append(playlist);
        }
        entries[playlist].append(entry);
    }
    QJsonArray sorted;
    QJsonArray playlists = m_library.value(QStringLiteral("playlists")).toArray();
    for (const QString& playlist : std::as_const(order)) {
        QList<QJsonObject> rest = entries.value(playlist);
        editPlaylistNode(playlists, playlist, [&](QJsonArray& nodes, int index) {
            const QJsonArray tracks =
                    nodes.at(index).toObject().value(QStringLiteral("tracks")).toArray();
            for (int i = 0; i < tracks.size(); ++i) {
                const QString key = keys.value(tracks.at(i).toString());
                if (key.isEmpty()) {
                    continue;
                }
                for (int k = 0; k < rest.size(); ++k) {
                    QJsonObject entry = rest.at(k);
                    if (RekordboxFeature::localKey(
                                entry.value(QStringLiteral("path")).toString()) != key) {
                        continue;
                    }
                    const auto [id, nth] = nextInRekordbox(tracks, i);
                    entry.insert(QStringLiteral("before"), id);
                    entry.insert(QStringLiteral("beforeNth"), nth);
                    sorted.append(entry);
                    rest.removeAt(k);
                    break;
                }
            }
        });
        // (Files that are not there at the moment.)
        for (const QJsonObject& entry : std::as_const(rest)) {
            sorted.append(entry);
        }
    }
    m_pendingTracks = sorted;
}

bool QmlPcSyncProxy::takeOwnTrackChanges() {
    QHash<QString, QString> paths; // "fx:" id -> file
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        const QString id = track.value(QStringLiteral("id")).toString();
        if (id.startsWith(QLatin1String("fx:"))) {
            paths.insert(id, track.value(QStringLiteral("path")).toString());
        }
    }
    bool any = false;
    QJsonArray rest;
    for (const QJsonValue& value : std::as_const(m_changes)) {
        const QJsonObject change = value.toObject();
        const QString op = change.value(QStringLiteral("op")).toString();
        const QString track = change.value(QStringLiteral("track")).toString();
        if (!track.startsWith(QLatin1String("fx:")) ||
                (op != QLatin1String("add") && op != QLatin1String("remove") &&
                        op != QLatin1String("moveTrack"))) {
            rest.append(change);
            continue;
        }
        any = true;
        if (op == QLatin1String("moveTrack")) {
            continue; // its place: savePendingPlaces()
        }
        const QString path = paths.value(track);
        if (path.isEmpty()) {
            continue;
        }
        const QString playlist = resolvePlaylistId(change.value(QStringLiteral("playlist")).toString());
        const QString key = RekordboxFeature::localKey(path);
        for (int i = m_pendingTracks.size() - 1; i >= 0; --i) {
            const QJsonObject entry = m_pendingTracks.at(i).toObject();
            if (resolvePlaylistId(entry.value(QStringLiteral("playlist")).toString()) == playlist &&
                    RekordboxFeature::localKey(entry.value(QStringLiteral("path")).toString()) == key) {
                m_pendingTracks.removeAt(i);
            }
        }
        if (op == QLatin1String("add")) {
            m_pendingTracks.append(QJsonObject{{QStringLiteral("playlist"), playlist},
                    {QStringLiteral("path"), path}});
        }
    }
    if (any) {
        m_changes = rest;
        kLogger.warning() << "Tracks rekordbox does not know yet, marked for its playlists:"
                          << m_pendingTracks.size();
    }
    savePendingPlaces();
    return any;
}

QList<QJsonObject> QmlPcSyncProxy::resolvePendingTracks() {
    QList<QJsonObject> knownNow;
    if (m_pendingTracks.isEmpty()) {
        return knownNow;
    }
    QHash<QString, QString> rekordboxIds; // file -> id in rekordbox
    QHash<QString, QString> ownIds;       // file -> "fx:" id
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        const QString path = track.value(QStringLiteral("path")).toString();
        if (path.isEmpty()) {
            continue;
        }
        const QString id = track.value(QStringLiteral("id")).toString();
        (id.startsWith(QLatin1String("fx:")) ? ownIds : rekordboxIds)
                .insert(RekordboxFeature::localKey(path), id);
    }
    const auto before = [](const QJsonObject& entry) {
        return entry.value(QStringLiteral("before")).toString() + QLatin1Char('/') +
                QString::number(entry.value(QStringLiteral("beforeNth")).toInt());
    };
    const auto moveTo = [](const QString& playlist,
                                const QString& track,
                                const QString& beforeId,
                                int beforeNth) {
        return QJsonObject{{QStringLiteral("op"), QStringLiteral("moveTrack")},
                {QStringLiteral("playlist"), playlist},
                {QStringLiteral("track"), track},
                {QStringLiteral("nth"), 0},
                {QStringLiteral("before"), beforeId},
                {QStringLiteral("beforeNth"), beforeNth}};
    };
    QJsonArray keep;
    for (int i = 0; i < m_pendingTracks.size(); ++i) {
        QJsonObject entry = m_pendingTracks.at(i).toObject();
        const QString playlist = resolvePlaylistId(entry.value(QStringLiteral("playlist")).toString());
        QJsonArray playlists = m_library.value(QStringLiteral("playlists")).toArray();
        const bool playlistThere = editPlaylistNode(playlists, playlist, [](QJsonArray&, int) {});
        if (!playlistThere) {
            continue; // the playlist was deleted
        }
        const QString key = RekordboxFeature::localKey(entry.value(QStringLiteral("path")).toString());
        if (rekordboxIds.contains(key)) {
            knownNow.append(QJsonObject{{QStringLiteral("op"), QStringLiteral("add")},
                    {QStringLiteral("playlist"), playlist},
                    {QStringLiteral("track"), rekordboxIds.value(key)}});
            // To its place: before the next marked track that stays one, or before the same
            // track of rekordbox.
            QString next = entry.value(QStringLiteral("before")).toString();
            int nextNth = entry.value(QStringLiteral("beforeNth")).toInt();
            for (int k = i + 1; k < m_pendingTracks.size(); ++k) {
                const QJsonObject other = m_pendingTracks.at(k).toObject();
                const QString own = ownIds.value(RekordboxFeature::localKey(
                        other.value(QStringLiteral("path")).toString()));
                if (!own.isEmpty() && before(other) == before(entry) &&
                        resolvePlaylistId(other.value(QStringLiteral("playlist")).toString()) ==
                                playlist) {
                    next = own;
                    nextNth = 0;
                    break;
                }
            }
            if (!next.isEmpty()) {
                knownNow.append(moveTo(playlist, rekordboxIds.value(key), next, nextNth));
            }
            continue;
        }
        entry.insert(QStringLiteral("playlist"), playlist);
        keep.append(entry);
        if (ownIds.contains(key)) {
            applyToLibrary(QJsonObject{{QStringLiteral("op"), QStringLiteral("add")},
                    {QStringLiteral("playlist"), playlist},
                    {QStringLiteral("track"), ownIds.value(key)}});
            const QString next = entry.value(QStringLiteral("before")).toString();
            if (!next.isEmpty()) {
                applyToLibrary(moveTo(playlist,
                        ownIds.value(key),
                        next,
                        entry.value(QStringLiteral("beforeNth")).toInt()));
            }
        }
    }
    if (keep != m_pendingTracks) {
        m_pendingTracks = keep;
        saveChanges();
    }
    if (!knownNow.isEmpty()) {
        kLogger.warning() << knownNow.size()
                          << "marked tracks are in rekordbox now: into its playlists";
    }
    return knownNow;
}

namespace {
TrackPointer ownTrackOfId(const QString& id); // below
} // namespace

// Computer: tracks with stars or texts given in FLXXX3 that rekordbox knows by now.
void QmlPcSyncProxy::resolvePendingFields() {
#ifdef FLXXX3_REKORDBOX_DB
    if (m_pendingFields.isEmpty() || !s_pConfig) {
        return;
    }
    QHash<QString, QString> rekordboxIds; // file -> id in rekordbox
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        const QString path = track.value(QStringLiteral("path")).toString();
        const QString id = track.value(QStringLiteral("id")).toString();
        if (!path.isEmpty() && !id.startsWith(QLatin1String("fx:"))) {
            rekordboxIds.insert(RekordboxFeature::localKey(path), id);
        }
    }
    QJsonArray keep;
    QList<QJsonObject> known;
    for (const QJsonValue& value : std::as_const(m_pendingFields)) {
        const QString key = RekordboxFeature::localKey(
                value.toObject().value(QStringLiteral("path")).toString());
        if (rekordboxIds.contains(key)) {
            known.append(value.toObject());
        } else {
            keep.append(value);
        }
    }
    if (known.isEmpty()) {
        return;
    }
    mixxx::flxxx3db::Database db;
    QString error;
    if (!db.open(mixxx::flxxx3db::Database::defaultPath(s_pConfig), &error)) {
        kLogger.warning() << "stars and texts not handed to rekordbox:" << error;
        return;
    }
    QList<QJsonObject> changes;
    for (const QJsonObject& entry : std::as_const(known)) {
        const QString id = rekordboxIds.value(RekordboxFeature::localKey(
                entry.value(QStringLiteral("path")).toString()));
        const QString field = entry.value(QStringLiteral("field")).toString();
        const QJsonValue value = entry.value(QStringLiteral("value"));
        const qint64 trackId = db.trackIdForSource(QStringLiteral("rekordbox"), id);
        if (trackId <= 0 ||
                !db.setTrackField(
                        trackId, field, value.toVariant(), QStringLiteral("flxxx3"))) {
            keep.append(entry); // the next time
            continue;
        }
        changes.append(QJsonObject{{QStringLiteral("op"), QStringLiteral("field")},
                {QStringLiteral("track"), id},
                {QStringLiteral("field"), field},
                {QStringLiteral("value"), value}});
    }
    m_pendingFields = keep;
    saveChanges();
    for (const QJsonObject& change : std::as_const(changes)) {
        addChange(change);
    }
    kLogger.warning() << changes.size()
                      << "stars / texts of tracks that are in rekordbox now: handed over";
#endif
}

bool QmlPcSyncProxy::setOwnTrackField(
        const QString& id, const QString& field, const QVariant& value) {
#ifdef FLXXX3_REKORDBOX_DB
    const TrackPointer pTrack = ownTrackOfId(id);
    if (!pTrack) {
        return false;
    }
    const QString text = value.toString();
    if (field == QLatin1String("rating")) {
        pTrack->setRating(std::clamp(value.toInt(), 0, 5));
    } else if (field == QLatin1String("comment")) {
        pTrack->setComment(text);
    } else if (field == QLatin1String("title")) {
        pTrack->setTitle(text);
    } else if (field == QLatin1String("artist")) {
        pTrack->setArtist(text);
    } else if (field == QLatin1String("album")) {
        pTrack->setAlbum(text);
    } else if (field == QLatin1String("genre")) {
        pTrack->updateGenre(text);
    } else if (field == QLatin1String("year")) {
        pTrack->setYear(value.toInt() > 0 ? QString::number(value.toInt()) : QString());
    } else {
        return false;
    }
    // At once (the list is read from the database; the track may stay loaded for long).
    QmlLibraryProxy::get()->trackCollectionManager()->saveTrack(pTrack);
    applyToLibrary(QJsonObject{{QStringLiteral("op"), QStringLiteral("field")},
            {QStringLiteral("track"), id},
            {QStringLiteral("field"), field},
            {QStringLiteral("value"), QJsonValue::fromVariant(value)}});
    const QString path = pTrack->getLocation();
    const QString key = RekordboxFeature::localKey(path);
    for (int i = static_cast<int>(m_pendingFields.size()) - 1; i >= 0; --i) {
        const QJsonObject entry = m_pendingFields.at(i).toObject();
        if (entry.value(QStringLiteral("field")).toString() == field &&
                RekordboxFeature::localKey(entry.value(QStringLiteral("path")).toString()) == key) {
            m_pendingFields.removeAt(i);
        }
    }
    m_pendingFields.append(QJsonObject{{QStringLiteral("path"), path},
            {QStringLiteral("field"), field},
            {QStringLiteral("value"), QJsonValue::fromVariant(value)}});
    if (!m_collectChanges) {
        saveChanges();
    }
    return true;
#else
    Q_UNUSED(id);
    Q_UNUSED(field);
    Q_UNUSED(value);
    return false;
#endif
}

// Computer: the waiting changes into master.db (only while rekordbox is closed).
void QmlPcSyncProxy::writeChanges() {
#ifdef FLXXX3_REKORDBOX_DB
    if (m_changes.isEmpty()) {
        setChangesState(QString());
        return;
    }
    if (!usesMasterDb()) {
        setChangesState(QStringLiteral("rekordbox library (master.db) not found"));
        return;
    }
    // Only tracks rekordbox does not know yet: nothing to write into master.db, they are kept
    // as marked tracks.
    if (std::all_of(m_changes.cbegin(), m_changes.cend(), [](const QJsonValue& value) {
            return value.toObject().value(QStringLiteral("track")).toString().startsWith(
                    QLatin1String("fx:"));
        })) {
        takeOwnTrackChanges();
        saveChanges();
        setChangesState(QString());
        emit changesChanged();
        return;
    }
    // Unusually many changes (or a big deletion): only after a look at them.
    if (!m_changesConfirmed && changesWeight() >= kConfirmWeight) {
        setChangesState(QStringLiteral("confirm"));
        return;
    }
    // rekordbox only has its own master.db open (a copy for a test can be written).
    const bool ownDb = QFileInfo(dbPath()).absoluteFilePath().compare(
                               QFileInfo(RekordboxMasterDb::defaultPath()).absoluteFilePath(),
                               Qt::CaseInsensitive) == 0;
    if (ownDb && RekordboxMasterDb::rekordboxRunning()) {
        // Written once rekordbox is closed.
        setChangesState(QStringLiteral("waiting"));
        m_pWriteTimer->start(5000);
        return;
    }
    // A backup when someone else (rekordbox) changed the library since our last write, and at
    // least every few minutes.
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool backup = !m_lastBackup.isValid() ||
            RekordboxMasterDb::changeStamp(dbPath()) != m_writtenStamp ||
            m_lastBackup.secsTo(now) > kBackupMinutes * 60;
    QString error;
    const int count = static_cast<int>(m_changes.size());
    // Only values of tracks (stars, comment, texts): FLXXX3 has them already, the library is not
    // read again afterwards (that builds all rows of the list again: it twitches).
    // ... and only when nobody else (rekordbox) changed master.db since it was read.
    bool onlyFields = RekordboxMasterDb::changeStamp(dbPath()) == m_dbStamp;
    for (const QJsonValue& value : std::as_const(m_changes)) {
        if (value.toObject().value(QStringLiteral("op")).toString() != QLatin1String("field")) {
            onlyFields = false;
        }
    }
    if (!RekordboxMasterDb::applyChanges(dbPath(), m_changes, backup, &m_newIds, &error)) {
        // No new try by itself (each try makes a backup): "write now" in the player.
        setChangesState(error.isEmpty() ? QStringLiteral("cannot write to rekordbox") : error);
        return;
    }
    if (backup) {
        m_lastBackup = now;
    }
    m_writtenStamp = RekordboxMasterDb::changeStamp(dbPath());
    m_changesConfirmed = false;
    // rekordbox skipped the tracks it does not know: kept as marked tracks.
    takeOwnTrackChanges();
    m_changes = QJsonArray();
    saveChanges();
    // The stars / comments / texts (phone, player) and the cues of the decks are in rekordbox
    // now.
    if (s_pConfig) {
        mixxx::flxxx3db::Database db;
        if (db.open(mixxx::flxxx3db::Database::defaultPath(s_pConfig))) {
            QList<qint64> delivered;
            for (const auto& change : db.pendingChanges(QStringLiteral("rekordbox"))) {
                if (change.entity == QLatin1String("track") ||
                        change.entity == QLatin1String("cues")) {
                    delivered.append(change.id);
                }
            }
            if (!delivered.isEmpty()) {
                db.markDelivered(QStringLiteral("rekordbox"), delivered);
            }
        }
    }
    kLogger.warning() << count << "changes written to rekordbox";
    setChangesState(QString());
    emit changesChanged();
    if (onlyFields && m_dbStamp != 0 && !m_library.isEmpty()) {
        m_dbStamp = m_writtenStamp;
        return;
    }
    // The playlists as they are in master.db now are taken into flxxx3.db (the export is a
    // request of the user too).
    m_importRequested = true;
    m_dbStamp = 0;
    loadLocalCollection();
#endif
}

// Computer: the notes of a phone. A field is taken when the PC still has the value the phone
// started from (or has the new value already); otherwise it is a conflict the phone decides.
QJsonObject QmlPcSyncProxy::receiveNotes(const QJsonArray& notes) {
    QJsonArray results;
#ifdef FLXXX3_REKORDBOX_DB
    loadLocalCollection();
    mixxx::flxxx3db::Database db;
    QString error;
    if (!s_pConfig || !db.open(mixxx::flxxx3db::Database::defaultPath(s_pConfig), &error)) {
        return QJsonObject{{QStringLiteral("error"), QStringLiteral("flxxx3.db: ") + error}};
    }
    static const QStringList kFields = {QStringLiteral("rating"),
            QStringLiteral("comment"),
            QStringLiteral("title"),
            QStringLiteral("artist"),
            QStringLiteral("album"),
            QStringLiteral("genre")};
    int taken = 0;
    int conflicts = 0;
    bool ownChanged = false;
    for (const QJsonValue& value : notes) {
        const QJsonObject note = value.toObject();
        QJsonObject result;
        result.insert(QStringLiteral("key"), note.value(QStringLiteral("key")));
        result.insert(QStringLiteral("modified"), note.value(QStringLiteral("modified")));
        const QString id = note.value(QStringLiteral("id")).toString();
        const qint64 trackId = db.trackIdForSource(QStringLiteral("rekordbox"), id);
        const auto track = trackId > 0 ? db.track(trackId) : std::nullopt;
        QJsonArray accepted;
        QJsonObject open;
        const QJsonObject fields = note.value(QStringLiteral("fields")).toObject();
        if (fields.contains(QStringLiteral("cues"))) {
            QString here;
            switch (takePhoneCues(id, fields.value(QStringLiteral("cues")).toObject(), &here)) {
            case CuesResult::Taken:
                ++taken;
                [[fallthrough]];
            case CuesResult::Same:
                accepted.append(QStringLiteral("cues"));
                break;
            case CuesResult::Conflict:
                open.insert(QStringLiteral("cues"), here);
                ++conflicts;
                break;
            case CuesResult::Busy:
            case CuesResult::Unknown:
                break; // the phone keeps them
            }
        }
        // A track that is not in rekordbox: the values of the library of FLXXX3.
        QJsonObject ownTrack;
        if (!track && id.startsWith(QLatin1String("fx:"))) {
            for (const QJsonValue& entry : m_library.value(QStringLiteral("tracks")).toArray()) {
                if (entry.toObject().value(QStringLiteral("id")).toString() == id) {
                    ownTrack = entry.toObject();
                    break;
                }
            }
        }
        if (!track && ownTrack.isEmpty()) {
            result.insert(QStringLiteral("unknown"), true);
            results.append(result);
            continue;
        }
        for (auto it = fields.constBegin(); it != fields.constEnd(); ++it) {
            const QString& field = it.key();
            if (!kFields.contains(field)) {
                continue;
            }
            const QJsonValue wanted = it.value().toObject().value(QStringLiteral("value"));
            const QJsonValue base = it.value().toObject().value(QStringLiteral("base"));
            QJsonValue current;
            if (!track) {
                current = ownTrack.value(field);
            } else if (field == QLatin1String("rating")) {
                current = track->rating;
            } else if (field == QLatin1String("comment")) {
                current = track->comment;
            } else if (field == QLatin1String("title")) {
                current = track->title;
            } else if (field == QLatin1String("artist")) {
                current = track->artist;
            } else if (field == QLatin1String("album")) {
                current = track->album;
            } else {
                current = track->genre;
            }
            const bool isRating = field == QLatin1String("rating");
            auto same = [isRating](const QJsonValue& a, const QJsonValue& b) {
                return isRating ? a.toInt() == b.toInt() : a.toString() == b.toString();
            };
            if (same(current, wanted)) {
                accepted.append(field);
                continue;
            }
            if (!same(current, base)) {
                open.insert(field, current); // changed on the PC / in rekordbox meanwhile
                ++conflicts;
                continue;
            }
            // Emptying a comment / text that has a value is only done when the phone confirmed
            // it (decided "Phone" in a conflict): it may come from a field that was not filled.
            const bool confirmed = it.value().toObject().value(QStringLiteral("confirmed")).toBool();
            if (!isRating && !confirmed && wanted.toString().trimmed().isEmpty() &&
                    !current.toString().trimmed().isEmpty()) {
                open.insert(field, current);
                ++conflicts;
                continue;
            }
            const QVariant newValue = isRating ? QVariant(std::clamp(wanted.toInt(), 0, 5))
                                               : QVariant(wanted.toString());
            if (!track) {
                if (setOwnTrackField(id, field, newValue)) {
                    accepted.append(field);
                    ownChanged = true;
                    ++taken;
                }
                continue;
            }
            if (!db.setTrackField(trackId, field, newValue, QStringLiteral("phone"))) {
                kLogger.warning() << "note not taken:" << db.lastError();
                continue;
            }
            addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("field")},
                    {QStringLiteral("track"), id},
                    {QStringLiteral("field"), field},
                    {QStringLiteral("value"), QJsonValue::fromVariant(newValue)}});
            accepted.append(field);
            ++taken;
        }
        result.insert(QStringLiteral("accepted"), accepted);
        if (!open.isEmpty()) {
            result.insert(QStringLiteral("conflicts"), open);
        }
        results.append(result);
    }
    if (ownChanged) {
        emit libraryChanged();
    }
    // A note of the player of this computer follows the new values.
    takePcValuesIntoNotes();
    kLogger.warning() << "notes from the phone:" << notes.size() << "tracks," << taken
                      << "values taken," << conflicts << "conflicts";
#else
    Q_UNUSED(notes);
#endif
    return QJsonObject{{QStringLiteral("results"), results}};
}

#ifdef FLXXX3_REKORDBOX_DB
namespace {
// The id of a file of the computer's collection (empty: none; "fx:12": not in rekordbox).
QString idOfFile(const QJsonObject& library, const QString& location) {
    const QString key = RekordboxFeature::localKey(location);
    for (const QJsonValue& value : library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        const QString path = track.value(QStringLiteral("path")).toString();
        if (!path.isEmpty() && RekordboxFeature::localKey(path) == key) {
            return track.value(QStringLiteral("id")).toString();
        }
    }
    return QString();
}

// Only tracks rekordbox knows.
QString rekordboxIdOfFile(const QJsonObject& library, const QString& location) {
    const QString id = idOfFile(library, location);
    return id.startsWith(QLatin1String("fx:")) ? QString() : id;
}
} // namespace
#endif

// Computer: the cues of a rekordbox track were changed on a deck.
void QmlPcSyncProxy::deckCuesChanged(const QString& location, const QJsonArray& cues) {
#ifdef FLXXX3_REKORDBOX_DB
    if (!usesMasterDb() || !s_pConfig) {
        return;
    }
    const QString id = rekordboxIdOfFile(m_library, location);
    if (id.isEmpty()) {
        return;
    }
    kLogger.warning() << "cues changed on a deck:" << location << cues.size() << "cues";
    keepCues(id, cues, QStringLiteral("flxxx3"));
#else
    Q_UNUSED(location);
    Q_UNUSED(cues);
#endif
}

bool QmlPcSyncProxy::keepCues(const QString& id, const QJsonArray& cues, const QString& origin) {
#ifdef FLXXX3_REKORDBOX_DB
    bool kept = false;
    mixxx::flxxx3db::Database db;
    QString error;
    if (db.open(mixxx::flxxx3db::Database::defaultPath(s_pConfig), &error)) {
        const qint64 trackId = db.trackIdForSource(QStringLiteral("rekordbox"), id);
        kept = trackId > 0 &&
                db.setCues(trackId, mixxx::flxxx3db::cuesOfRekordbox(cues), origin);
        if (!kept) {
            kLogger.warning() << "cues not kept in flxxx3.db:" << db.lastError();
        }
    }
    // Only the newest cues of a track wait for rekordbox.
    for (int i = static_cast<int>(m_changes.size()) - 1; i >= 0; --i) {
        const QJsonObject change = m_changes.at(i).toObject();
        if (change.value(QStringLiteral("op")).toString() == QLatin1String("cues") &&
                change.value(QStringLiteral("track")).toString() == id) {
            m_changes.removeAt(i);
        }
    }
    addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("cues")},
            {QStringLiteral("track"), id},
            {QStringLiteral("cues"), cues}});
    return kept;
#else
    Q_UNUSED(id);
    Q_UNUSED(cues);
    Q_UNUSED(origin);
    return false;
#endif
}

namespace {
// The tracks on the decks (and samplers) by file; `playing`: only those that play.
QHash<QString, TrackPointer> tracksInPlayers(bool playing) {
    QHash<QString, TrackPointer> tracks;
    const auto loaded = PlayerInfo::instance().getLoadedTracks();
    for (auto it = loaded.constBegin(); it != loaded.constEnd(); ++it) {
        if (it.value() &&
                (!playing ||
                        ControlObject::get(ConfigKey(it.key(), QStringLiteral("play"))) > 0)) {
            tracks.insert(RekordboxFeature::localKey(it.value()->getLocation()), it.value());
        }
    }
    return tracks;
}

// A track of FLXXX3 on the computer that rekordbox does not know ("fx:12").
TrackPointer ownTrackOfId(const QString& id) {
    Library* pLibrary = QmlLibraryProxy::get();
    if (!id.startsWith(QLatin1String("fx:")) || !pLibrary || !pLibrary->trackCollectionManager()) {
        return nullptr;
    }
    bool ok = false;
    const int number = id.mid(3).toInt(&ok);
    return ok ? pLibrary->trackCollectionManager()->getTrackById(TrackId(QVariant(number)))
              : nullptr;
}
} // namespace

// Cues as text ("cues", none: empty) and how much later their times are than the music
// ("cueLead", only when it is not 0). "cueSync": this computer sends and takes cues.
void QmlPcSyncProxy::addCuesForPhone(QJsonObject* pLibrary) {
    if (pLibrary->isEmpty()) {
        return;
    }
    // Tracks that are not in rekordbox: only those with cues are looked at.
    QSet<QString> withCues;
    Library* pOwn = QmlLibraryProxy::get();
    if (pOwn && pOwn->trackCollectionManager()) {
        QSqlQuery query(pOwn->trackCollectionManager()->internalCollection()->database());
        if (query.exec(QStringLiteral(
                    "SELECT DISTINCT track_id FROM cues WHERE type IN (1, 4) AND hotcue >= 0"))) {
            while (query.next()) {
                withCues.insert(QStringLiteral("fx:") + query.value(0).toString());
            }
        }
    }
    const QHash<QString, TrackPointer> loaded = tracksInPlayers(false);
    const QHash<QString, RekordboxFeature::LocalTrack> local = RekordboxFeature::localTracks();
    QElapsedTimer timer;
    timer.start();
    int count = 0;
    QJsonArray tracks = pLibrary->value(QStringLiteral("tracks")).toArray();
    for (int i = 0; i < tracks.size(); ++i) {
        QJsonObject track = tracks.at(i).toObject();
        const QString id = track.value(QStringLiteral("id")).toString();
        const QString path =
                QDir::fromNativeSeparators(track.value(QStringLiteral("path")).toString());
        const QString key = RekordboxFeature::localKey(path);
        QString text;
        if (id.startsWith(QLatin1String("fx:"))) {
            const TrackPointer pTrack = loaded.contains(key) ? loaded.value(key)
                    : withCues.contains(id)                  ? ownTrackOfId(id)
                                                             : TrackPointer();
            if (pTrack) {
                text = RekordboxFeature::cuesToText(
                        RekordboxFeature::trackCues(pTrack, std::nullopt));
            }
        } else {
            text = RekordboxFeature::cuesToText(local.value(key).cues);
        }
        track.insert(QStringLiteral("cues"), text);
        count += text.isEmpty() ? 0 : 1;
        const double lead = RekordboxFeature::cueLeadMs(key);
        if (lead != 0.0) {
            track.insert(QStringLiteral("cueLead"), lead);
        }
        tracks[i] = track;
    }
    pLibrary->insert(QStringLiteral("tracks"), tracks);
    pLibrary->insert(QStringLiteral("cueSync"), 1);
    kLogger.warning() << "cues for the phone:" << count << "tracks," << timer.elapsed() << "ms";
}

QmlPcSyncProxy::CuesResult QmlPcSyncProxy::takePhoneCues(
        const QString& id, const QJsonObject& field, QString* pConflict) {
#ifdef FLXXX3_REKORDBOX_DB
    const QList<RekordboxFeature::LocalCue> wanted = RekordboxFeature::cuesFromText(
            field.value(QStringLiteral("value")).toString());
    const QList<RekordboxFeature::LocalCue> base = RekordboxFeature::cuesFromText(
            field.value(QStringLiteral("base")).toString());
    QString path;
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        if (track.value(QStringLiteral("id")).toString() == id) {
            path = QDir::fromNativeSeparators(track.value(QStringLiteral("path")).toString());
            break;
        }
    }
    const bool own = id.startsWith(QLatin1String("fx:"));
    TrackPointer pTrack = own ? ownTrackOfId(id) : TrackPointer();
    const std::optional<QList<RekordboxFeature::LocalCue>> now = own
            ? (pTrack ? std::optional(RekordboxFeature::trackCues(pTrack, std::nullopt))
                      : std::nullopt)
            : RekordboxFeature::localCues(id);
    if (path.isEmpty() || !now) {
        return CuesResult::Unknown;
    }
    if (RekordboxFeature::sameCues(*now, wanted)) {
        return CuesResult::Same;
    }
    // Changed here since; or all of them would go without the phone having asked about it.
    if (!RekordboxFeature::sameCues(*now, base) || RekordboxFeature::tooManyMemoryCues(*now) ||
            (wanted.isEmpty() && !field.value(QStringLiteral("confirmed")).toBool())) {
        *pConflict = RekordboxFeature::cuesToText(*now);
        return CuesResult::Conflict;
    }
    if (tracksInPlayers(true).contains(RekordboxFeature::localKey(path))) {
        return CuesResult::Busy; // not under a running track: the phone sends them again
    }
    if (!own) {
        const QJsonArray list = QJsonDocument::fromJson(
                RekordboxFeature::cuesToText(wanted).toUtf8())
                                        .array();
        if (!keepCues(id, list, QStringLiteral("phone"))) {
            return CuesResult::Unknown;
        }
        RekordboxFeature::setLocalCues(id, wanted);
        Library* pLibrary = QmlLibraryProxy::get();
        if (pLibrary && pLibrary->trackCollectionManager()) {
            pTrack = pLibrary->trackCollectionManager()->getTrackByRef(
                    TrackRef::fromFilePath(path));
        }
    }
    // (Not yet in the library of FLXXX3: its first load takes the cues from flxxx3.db.)
    if (pTrack) {
        RekordboxFeature::setTrackCues(pTrack, std::nullopt, wanted);
        if (own) {
            // At once: the list reads them from the database.
            QmlLibraryProxy::get()->trackCollectionManager()->saveTrack(pTrack);
        }
    }
    emit listCuesChanged(QUrl::fromLocalFile(path).toString());
    kLogger.warning() << "cues from the phone:" << path << wanted.size() << "cues";
    return CuesResult::Taken;
#else
    Q_UNUSED(id);
    Q_UNUSED(field);
    Q_UNUSED(pConflict);
    return CuesResult::Unknown;
#endif
}

// ---- phone: hot cues and memory cues ----
//
// Per track the cues that came from the computer last are kept (<id>.CUES, next to its
// waveform). What differs from them on the track was changed on this phone: that goes to the
// computer like stars and comments (TrackNotes, with the question when both changed it).

std::optional<QString> QmlPcSyncProxy::appliedCues(const QString& id) const {
    QFile file(waveformDir() + QLatin1Char('/') + waveformName(id) + QStringLiteral(".CUES"));
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    return QString::fromUtf8(file.readAll());
}

void QmlPcSyncProxy::setAppliedCues(const QString& id, const QString& text) {
    QSaveFile file(waveformDir() + QLatin1Char('/') + waveformName(id) + QStringLiteral(".CUES"));
    if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0 || !file.commit()) {
        kLogger.warning() << "cues not noted:" << file.errorString();
    }
}

void QmlPcSyncProxy::installCueLookup() {
    m_cueLookup.clear();
    m_keyLookup.clear();
    if (!serverAvailable()) {
        for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
            const QJsonObject track = value.toObject();
            const QString text = track.value(QStringLiteral("key")).toString();
            const QString url = m_matches.value(track.value(QStringLiteral("id")).toString())
                                        .value(QStringLiteral("url"))
                                        .toString();
            if (!text.isEmpty() && !url.isEmpty()) {
                m_keyLookup.insert(RekordboxFeature::localKey(QUrl(url).toLocalFile()), text);
            }
        }
        // Tracks loaded before the list was there.
        const QHash<QString, TrackPointer> loaded = tracksInPlayers(false);
        for (const TrackPointer& pTrack : loaded) {
            takeSyncedKey(pTrack);
        }
    }
    if (serverAvailable() || m_library.value(QStringLiteral("cueSync")).toInt() != 1) {
        return;
    }
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        const QString id = track.value(QStringLiteral("id")).toString();
        const QString url = m_matches.value(id).value(QStringLiteral("url")).toString();
        if (url.isEmpty() || id.isEmpty() || id.contains(QLatin1Char('/')) ||
                id.contains(QLatin1Char('\\'))) {
            continue;
        }
        m_cueLookup.insert(RekordboxFeature::localKey(QUrl(url).toLocalFile()),
                SyncedCues{id,
                        track.value(QStringLiteral("cues")).toString(),
                        track.value(QStringLiteral("cueLead")).toDouble()});
    }
    // Tracks loaded before the list was there.
    QTimer::singleShot(0, this, &QmlPcSyncProxy::comparePlayerCues);
}

// A phone paired with a computer does not look for the key itself, and the key of the computer
// only came into the lists: the deck showed none, and no matching keys (phone logs 2026-12-22
// and -23).
void QmlPcSyncProxy::takeSyncedKey(const TrackPointer& pTrack) {
    if (!pTrack || pTrack->getKey() != mixxx::track::io::key::INVALID) {
        return;
    }
    const QString text = m_keyLookup.value(RekordboxFeature::localKey(pTrack->getLocation()))
                                 .section(QLatin1Char('/'), 0, 0)
                                 .trimmed();
    if (KeyUtils::guessKeyFromText(text) == mixxx::track::io::key::INVALID) {
        return;
    }
    pTrack->setKeys(KeyFactory::makeBasicKeysNormalized(text, mixxx::track::io::key::USER));
}

void QmlPcSyncProxy::trackLoadedOnPhone(const TrackPointer& pTrack) {
    takeSyncedKey(pTrack);
    const QString key = RekordboxFeature::localKey(pTrack->getLocation());
    if (!m_cueLookup.contains(key)) {
        return;
    }
    noteCueEdits();
    compareCues(pTrack);
    Track* p = pTrack.get();
    if (p->property("flxxx3CuesWatched").toBool()) {
        return;
    }
    p->setProperty("flxxx3CuesWatched", true);
    const std::weak_ptr<Track> weak = pTrack;
    // (In the thread of the interface; a track gone by then is compared at its next load.)
    connect(p, &Track::cuesUpdated, this, [this, weak, key]() {
        const TrackPointer track = weak.lock();
        const auto it = m_cueLookup.constFind(key);
        if (m_puttingCues || !track || it == m_cueLookup.constEnd() ||
                !track->getSampleRate().isValid()) {
            return;
        }
        // Not compared at loading (the length of the file was not known yet): first that, or
        // the empty track would count as "all cues deleted".
        if (!track->property("flxxx3CuesCompared").toBool()) {
            compareCues(track);
            return;
        }
        const QString before = appliedCues(it->id).value_or(QString());
        const auto list = RekordboxFeature::cuesFromText(before);
        if (RekordboxFeature::tooManyMemoryCues(list)) {
            return;
        }
        const auto now = RekordboxFeature::trackCues(track, it->leadMs, list);
        if (!RekordboxFeature::sameCues(now, list)) {
            kLogger.warning() << "cues changed on this phone:" << track->getLocation()
                              << now.size() << "cues," << list.size() << "from the computer";
        }
        m_cueEdits.insert(key,
                {RekordboxFeature::sameCues(now, list) ? before
                                                       : RekordboxFeature::cuesToText(now),
                        before});
        if (!m_pCueTimer) {
            m_pCueTimer = new QTimer(this);
            m_pCueTimer->setSingleShot(true);
            m_pCueTimer->setInterval(1000);
            connect(m_pCueTimer, &QTimer::timeout, this, &QmlPcSyncProxy::noteCueEdits);
        }
        m_pCueTimer->start();
    });
}

// The cues changed on the decks of this phone a moment ago become notes.
void QmlPcSyncProxy::noteCueEdits() {
    if (m_cueEdits.isEmpty()) {
        return;
    }
    QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    if (!pNotes) {
        return;
    }
    const auto edits = std::exchange(m_cueEdits, {});
    QHash<QString, QString> keyOfId;
    for (auto it = edits.constBegin(); it != edits.constEnd(); ++it) {
        const auto known = m_cueLookup.constFind(it.key());
        if (known != m_cueLookup.constEnd()) {
            keyOfId.insert(known->id, it.key());
        }
    }
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject object = value.toObject();
        const QString id = object.value(QStringLiteral("id")).toString();
        const auto key = keyOfId.constFind(id);
        if (key == keyOfId.constEnd()) {
            continue;
        }
        QVariantMap track = object.toVariantMap();
        track.insert(QStringLiteral("url"), m_matches.value(id).value(QStringLiteral("url")));
        const auto& edit = edits.value(key.value());
        pNotes->setCues(track, edit.first, edit.second);
    }
}

namespace {
// Every cue of `now` is one of `before`: nothing was set or moved, some are only missing.
bool onlyMissing(const QList<RekordboxFeature::LocalCue>& now,
        const QList<RekordboxFeature::LocalCue>& before) {
    return now.size() < before.size() &&
            std::all_of(now.cbegin(), now.cend(), [&before](const RekordboxFeature::LocalCue& cue) {
                return std::any_of(before.cbegin(),
                        before.cend(),
                        [&cue](const RekordboxFeature::LocalCue& other) {
                            return RekordboxFeature::sameCues({cue}, {other});
                        });
            });
}
} // namespace

// The cues on a track of this phone and those of the computer: taken over, or noted as changed
// here.
void QmlPcSyncProxy::compareCues(const TrackPointer& pTrack) {
    QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    const QString key = RekordboxFeature::localKey(pTrack->getLocation());
    const auto it = m_cueLookup.constFind(key);
    if (it == m_cueLookup.constEnd() || !pNotes || !pTrack->getSampleRate().isValid()) {
        return;
    }
    const SyncedCues synced = it.value();
    pTrack->setProperty("flxxx3CuesCompared", true);
    if (pNotes->cuesPending(pTrack->getLocation())) {
        // Changed here and not on the computer yet.
        restoreNotedCues(pTrack, synced);
        return;
    }
    const auto pc = RekordboxFeature::cuesFromText(synced.text);
    const std::optional<QString> applied = appliedCues(synced.id);
    const bool limited = RekordboxFeature::tooManyMemoryCues(pc) ||
            RekordboxFeature::tooManyMemoryCues(
                    RekordboxFeature::cuesFromText(applied.value_or(QString())));
    if (!limited) {
        if (RekordboxFeature::sameCues(
                    RekordboxFeature::trackCues(pTrack, synced.leadMs, pc), pc)) {
            if (applied != synced.text) {
                setAppliedCues(synced.id, synced.text);
            }
            return;
        }
        const auto before = RekordboxFeature::cuesFromText(applied.value_or(QString()));
        const auto now = RekordboxFeature::trackCues(pTrack, synced.leadMs, before);
        if (onlyMissing(now, before)) {
            // Not deleted by the user: that is noted at once on the deck (trackLoadedOnPhone).
            // The library of the phone lost them (Android ended the app before the track was
            // saved, or the file was read in anew) while the <id>.CUES stayed: it was asked
            // whether to delete them on the computer (user report 2026-12-28).
            kLogger.warning() << "cues missing on this phone, taken from the computer again:"
                              << pTrack->getLocation() << now.size() << "of" << before.size();
        } else if (!RekordboxFeature::sameCues(now, before)) {
            kLogger.warning() << "cues differ from the computer:" << pTrack->getLocation()
                              << now.size() << "here," << before.size() << "from the computer";
            m_cueEdits.insert(key,
                    {RekordboxFeature::cuesToText(now), applied.value_or(QString())});
            noteCueEdits();
            return;
        }
    } else if (applied == synced.text) {
        return;
    }
    m_puttingCues = true;
    const bool done = RekordboxFeature::setTrackCues(pTrack, synced.leadMs, pc);
    m_puttingCues = false;
    if (done) {
        // First the track, then the note that it has them (Android can end the app any time).
        Library* pLibrary = QmlLibraryProxy::get();
        if (pLibrary && pLibrary->trackCollectionManager() &&
                pLibrary->trackCollectionManager()->saveTrack(pTrack) ==
                        TrackCollectionManager::SaveTrackResult::Failed) {
            kLogger.warning() << "cues of the computer not saved:" << pTrack->getLocation();
            return;
        }
        setAppliedCues(synced.id, synced.text);
        kLogger.info() << "cues of the computer:" << pTrack->getLocation() << pc.size();
    }
}

// Phone: cues changed here are noted for the computer, but the track may have lost them (the
// app was ended before it was saved): they are put on it again. If the track has others than
// before the change, it was changed once more: that is noted.
void QmlPcSyncProxy::restoreNotedCues(const TrackPointer& pTrack, const SyncedCues& synced) {
    const QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    const QVariantMap change =
            QmlTrackNotesProxy::changedFields(pNotes->note(pTrack->getLocation()))
                    .value(QStringLiteral("cues"))
                    .toMap();
    if (change.isEmpty()) {
        return; // (only the question which ones to keep is open)
    }
    const QString baseText = change.value(QStringLiteral("base")).toString();
    const auto noted = RekordboxFeature::cuesFromText(
            change.value(QStringLiteral("value")).toString());
    const auto base = RekordboxFeature::cuesFromText(baseText);
    if (RekordboxFeature::tooManyMemoryCues(noted) || RekordboxFeature::tooManyMemoryCues(base)) {
        return;
    }
    const auto now = RekordboxFeature::trackCues(pTrack, synced.leadMs, noted);
    if (RekordboxFeature::sameCues(now, noted)) {
        return;
    }
    if (!now.isEmpty() &&
            !RekordboxFeature::sameCues(
                    RekordboxFeature::trackCues(pTrack, synced.leadMs, base), base)) {
        m_cueEdits.insert(RekordboxFeature::localKey(pTrack->getLocation()),
                {RekordboxFeature::cuesToText(now), baseText});
        noteCueEdits();
        return;
    }
    m_puttingCues = true;
    RekordboxFeature::setTrackCues(pTrack, synced.leadMs, noted);
    m_puttingCues = false;
    kLogger.warning() << "cues set on this phone put back:" << pTrack->getLocation()
                      << noted.size();
}

// After a sync: the tracks that are loaded and do not play get new cues at once.
void QmlPcSyncProxy::comparePlayerCues() {
    if (m_cueLookup.isEmpty()) {
        return;
    }
    const QHash<QString, TrackPointer> playing = tracksInPlayers(true);
    const QHash<QString, TrackPointer> loaded = tracksInPlayers(false);
    for (auto it = loaded.constBegin(); it != loaded.constEnd(); ++it) {
        if (!playing.contains(it.key())) {
            trackLoadedOnPhone(it.value());
        }
    }
}

// Cues set on this phone before cues were synchronised (tracks that were never compared).
void QmlPcSyncProxy::compareStoredCues() {
    Library* pLibrary = QmlLibraryProxy::get();
    QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    if (m_cueLookup.isEmpty() || !pLibrary || !pLibrary->trackCollectionManager() || !pNotes) {
        return;
    }
    QStringList files;
    {
        QSqlQuery query(pLibrary->trackCollectionManager()->internalCollection()->database());
        query.setForwardOnly(true);
        if (!query.exec(QStringLiteral(
                    "SELECT DISTINCT track_locations.location FROM cues "
                    "JOIN library ON library.id = cues.track_id "
                    "JOIN track_locations ON track_locations.id = library.location "
                    "WHERE cues.type IN (1, 4) AND cues.hotcue >= 0"))) {
            kLogger.warning() << "stored cues:" << query.lastError().text();
            return;
        }
        while (query.next()) {
            files.append(query.value(0).toString());
        }
    }
    const QHash<QString, TrackPointer> playing = tracksInPlayers(true);
    for (const QString& file : std::as_const(files)) {
        const QString key = RekordboxFeature::localKey(file);
        const auto it = m_cueLookup.constFind(key);
        if (it == m_cueLookup.constEnd() || playing.contains(key) ||
                pNotes->cuesPending(file) || appliedCues(it->id)) {
            continue;
        }
        if (const TrackPointer pTrack =
                        pLibrary->trackCollectionManager()->getTrackByRef(
                                TrackRef::fromFilePath(file))) {
            compareCues(pTrack);
        }
    }
}

// Computer: stars, comments and texts given in the player of the computer go into flxxx3.db
// and rekordbox like those of a phone (here they simply count: they were given right now).
void QmlPcSyncProxy::takePlayerNotes() {
#ifdef FLXXX3_REKORDBOX_DB
    QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    if (!serverAvailable() || !pNotes || !usesMasterDb() || !s_pConfig || m_library.isEmpty()) {
        return;
    }
    const QVariantList pending = pNotes->pendingNotes();
    if (pending.isEmpty()) {
        return;
    }
    QHash<QString, QJsonObject> tracks;
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        tracks.insert(track.value(QStringLiteral("id")).toString(), track);
    }
    mixxx::flxxx3db::Database db;
    QString error;
    if (!db.open(mixxx::flxxx3db::Database::defaultPath(s_pConfig), &error)) {
        kLogger.warning() << "player notes not taken:" << error;
        return;
    }
    int taken = 0;
    bool ownChanged = false;
    // Many at once (tags read again): files are written and the lists told only once.
    const auto changesBefore = m_changes.size();
    pNotes->beginBatch();
    m_collectChanges = true;
    for (const QVariant& value : pending) {
        const QVariantMap note = value.toMap();
        const QString key = note.value(QStringLiteral("key")).toString();
        const QString id = idOfFile(m_library, key);
        const bool own = id.startsWith(QLatin1String("fx:"));
        const qint64 trackId = id.isEmpty() || own
                ? 0
                : db.trackIdForSource(QStringLiteral("rekordbox"), id);
        if ((trackId <= 0 && !own) || !tracks.contains(id)) {
            continue; // not in the library: stays a note of FLXXX3
        }
        const QJsonObject track = tracks.value(id);
        QStringList accepted;
        const QVariantMap fields = QmlTrackNotesProxy::changedFields(note);
        for (auto it = fields.constBegin(); it != fields.constEnd(); ++it) {
            const QString& field = it.key();
            const bool isRating = field == QLatin1String("rating");
            const QVariant wanted = it.value().toMap().value(QStringLiteral("value"));
            const bool isYear = field == QLatin1String("year");
            const QVariant newValue = isRating ? QVariant(std::clamp(wanted.toInt(), 0, 5))
                    : isYear                   ? QVariant(yearOf(wanted.toString()))
                                               : QVariant(wanted.toString());
            const QJsonValue current = track.value(field);
            if (isRating || isYear ? current.toInt() == newValue.toInt()
                         : current.toString() == newValue.toString()) {
                accepted.append(field);
                continue;
            }
            if (own) {
                if (setOwnTrackField(id, field, newValue)) {
                    accepted.append(field);
                    ownChanged = true;
                    ++taken;
                }
                continue;
            }
            if (!db.setTrackField(trackId, field, newValue, QStringLiteral("flxxx3"))) {
                kLogger.warning() << "player note not taken:" << db.lastError();
                continue;
            }
            addChange(QJsonObject{{QStringLiteral("op"), QStringLiteral("field")},
                    {QStringLiteral("track"), id},
                    {QStringLiteral("field"), field},
                    {QStringLiteral("value"), QJsonValue::fromVariant(newValue)}});
            accepted.append(field);
            ++taken;
        }
        if (!accepted.isEmpty()) {
            pNotes->noteSent(key,
                    note.value(QStringLiteral("modified")).toString(),
                    accepted,
                    QVariantMap());
        }
    }
    m_collectChanges = false;
    pNotes->endBatch();
    if (m_changes.size() != changesBefore) {
        changesAdded(); // (also saves)
    } else if (ownChanged) {
        saveChanges();
    }
    if (ownChanged) {
        emit libraryChanged();
    }
    if (taken > 0) {
        kLogger.warning() << "player notes taken:" << taken << "values";
    }
#endif
}

// Computer: beat grids changed on the phone go into flxxx3.db and onto the tracks.
QJsonObject QmlPcSyncProxy::receiveGrids(const QJsonArray& grids) {
    QHash<QString, QString> pathOf;
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        pathOf.insert(track.value(QStringLiteral("id")).toString(),
                track.value(QStringLiteral("path")).toString());
    }
    QSet<QString> playing;
    const auto loadedTracks = PlayerInfo::instance().getLoadedTracks();
    for (auto it = loadedTracks.constBegin(); it != loadedTracks.constEnd(); ++it) {
        if (it.value() && ControlObject::get(ConfigKey(it.key(), QStringLiteral("play"))) > 0) {
            playing.insert(RekordboxFeature::localKey(it.value()->getLocation()));
        }
    }
    Library* pLibrary = QmlLibraryProxy::get();
    QJsonArray results;
    int taken = 0;
    for (const QJsonValue& value : grids) {
        const QJsonObject grid = value.toObject();
        const QString id = grid.value(QStringLiteral("id")).toString();
        const QString path = pathOf.value(id);
        QString result = QStringLiteral("unknown");
        if (!path.isEmpty() && playing.contains(RekordboxFeature::localKey(path))) {
            // Not under a running track: the phone sends it again.
            result = QStringLiteral("busy");
        } else if (!path.isEmpty()) {
            const TrackPointer pTrack = pLibrary && pLibrary->trackCollectionManager()
                    ? pLibrary->trackCollectionManager()->getTrackByRef(
                              TrackRef::fromFilePath(path))
                    : TrackPointer();
            result = RekordboxFeature::takePhoneGrid(id,
                    grid.value(QStringLiteral("version")).toString(),
                    QByteArray::fromBase64(
                            grid.value(QStringLiteral("data")).toString().toLatin1()),
                    grid.value(QStringLiteral("rate")).toInt(),
                    grid.contains(QStringLiteral("offset"))
                            ? std::optional<double>(
                                      grid.value(QStringLiteral("offset")).toDouble())
                            : std::nullopt,
                    QDateTime::fromString(
                            grid.value(QStringLiteral("modified")).toString(), Qt::ISODateWithMs),
                    pTrack);
        }
        kLogger.warning() << "beat grid from the phone:" << result << path;
        if (result == QLatin1String("taken")) {
            ++taken;
        }
        results.append(QJsonObject{{QStringLiteral("id"), id},
                {QStringLiteral("modified"), grid.value(QStringLiteral("modified"))},
                {QStringLiteral("result"), result}});
    }
    if (taken > 0) {
        // (Not inside the request: reading the list again takes a moment.)
        QTimer::singleShot(0, this, &QmlPcSyncProxy::refreshAnalysis);
    }
    return QJsonObject{{QStringLiteral("results"), results}};
}

// Phone: kept as a file per track next to its waveform until the computer has it.
void QmlPcSyncProxy::gridEdited(const QString& location,
        const QString& version,
        const QByteArray& grid,
        int sampleRate,
        const QString& modified) {
    const QString id = trackIdForUrl(QUrl::fromLocalFile(location).toString());
    if (id.startsWith(QLatin1String("fx:")) && !id.contains(QLatin1Char('/'))) {
        // Not in rekordbox: it does not go to the computer, but stays here until the
        // computer sends another one.
        QFile marker(waveformDir() + QLatin1Char('/') + waveformName(id) + QStringLiteral(".MOVED"));
        if (!marker.open(QIODevice::WriteOnly)) {
            kLogger.warning() << "beat grid not marked:" << marker.errorString();
        }
        return;
    }
    // Only tracks of rekordbox on the computer ("fx:", "ph:": not in rekordbox).
    if (id.isEmpty() || id.contains(QLatin1Char(':')) || id.contains(QLatin1Char('/'))) {
        return;
    }
    QSaveFile file(waveformDir() + QLatin1Char('/') + id + QStringLiteral(".PHONE"));
    if (!file.open(QIODevice::WriteOnly)) {
        kLogger.warning() << "beat grid not kept:" << file.errorString();
        return;
    }
    QDataStream stream(&file);
    stream << version << grid << static_cast<qint32>(sampleRate) << modified
           << RekordboxFeature::syncedTimingOffsetMs(location);
    if (!file.commit()) {
        kLogger.warning() << "beat grid not kept:" << file.errorString();
        return;
    }
    if (!m_pGridTimer) {
        m_pGridTimer = new QTimer(this);
        m_pGridTimer->setSingleShot(true);
        m_pGridTimer->setInterval(3000);
        connect(m_pGridTimer, &QTimer::timeout, this, [this]() {
            if (m_pcOnline && !m_busy) {
                sendGrids(false);
            }
        });
    }
    m_pGridTimer->start();
}

bool QmlPcSyncProxy::sendGrids(bool thenSync) {
    if (serverAvailable() || m_token.isEmpty() || m_host.isEmpty()) {
        return false;
    }
    if (m_gridsSending) {
        m_syncAfterGrids = m_syncAfterGrids || thenSync;
        return true;
    }
    const QDir dir(waveformDir());
    QJsonArray batch;
    int bytes = 0;
    const QStringList files = dir.entryList({QStringLiteral("*.PHONE")}, QDir::Files, QDir::Name);
    for (const QString& name : files) {
        QFile file(dir.filePath(name));
        QString version;
        QByteArray grid;
        qint32 sampleRate = 0;
        QString modified;
        std::optional<double> offsetMs;
        if (file.open(QIODevice::ReadOnly)) {
            QDataStream stream(&file);
            stream >> version >> grid >> sampleRate >> modified;
            if (!stream.atEnd()) { // (kept by an older FLXXX3: without)
                double value = 0.0;
                stream >> value;
                offsetMs = value;
            }
        }
        if (grid.isEmpty()) {
            continue;
        }
        QJsonObject item{{QStringLiteral("id"), QFileInfo(name).completeBaseName()},
                {QStringLiteral("version"), version},
                {QStringLiteral("data"), QString::fromLatin1(grid.toBase64())},
                {QStringLiteral("rate"), sampleRate},
                {QStringLiteral("modified"), modified}};
        if (offsetMs) {
            item.insert(QStringLiteral("offset"), *offsetMs);
        }
        const int size =
                static_cast<int>(QJsonDocument(item).toJson(QJsonDocument::Compact).size()) + 1;
        if (bytes + size > kMaxRequestBytes - 1024) {
            continue; // with the next part
        }
        bytes += size;
        batch.append(item);
    }
    if (batch.isEmpty()) {
        return false;
    }
    if (!m_pNetwork) {
        m_pNetwork = new QNetworkAccessManager(this);
    }
    m_gridsSending = true;
    m_syncAfterGrids = thenSync;
    QNetworkRequest request(
            QUrl(QStringLiteral("http://%1:%2/flxxx3/grids").arg(m_host).arg(m_port)));
    request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(30000);
    QNetworkReply* pReply = m_pNetwork->post(request,
            QJsonDocument(QJsonObject{{QStringLiteral("grids"), batch}})
                    .toJson(QJsonDocument::Compact));
    connect(pReply, &QNetworkReply::finished, this, [this, pReply]() {
        pReply->deleteLater();
        m_gridsSending = false;
        const bool thenSync = m_syncAfterGrids;
        m_syncAfterGrids = false;
        const int code = pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(pReply->readAll()).object();
        int done = 0;
        bool stampsChanged = false;
        for (const QJsonValue& value : answer.value(QStringLiteral("results")).toArray()) {
            const QJsonObject item = value.toObject();
            const QString id = item.value(QStringLiteral("id")).toString();
            const QString result = item.value(QStringLiteral("result")).toString();
            if (id.isEmpty() || id.contains(QLatin1Char('/')) ||
                    result == QLatin1String("busy") || result == QLatin1String("unknown")) {
                continue; // stays for the next time
            }
            QFile file(waveformDir() + QLatin1Char('/') + id + QStringLiteral(".PHONE"));
            QString version;
            QByteArray grid;
            qint32 sampleRate = 0;
            QString modified;
            if (file.open(QIODevice::ReadOnly)) {
                QDataStream stream(&file);
                stream >> version >> grid >> sampleRate >> modified;
                file.close();
            }
            if (modified != item.value(QStringLiteral("modified")).toString()) {
                continue; // changed again meanwhile
            }
            file.remove();
            ++done;
            if (result == QLatin1String("older")) {
                // The one of the computer is newer: fetched with the next sync.
                loadWaveformStamps();
                m_waveformStamps.remove(id);
                stampsChanged = true;
            }
            kLogger.warning() << "beat grid for the computer:" << id << result;
        }
        if (stampsChanged) {
            saveWaveformStamps();
        }
        if (code != 200 || done == 0) {
            m_gridRetryAt = QDateTime::currentMSecsSinceEpoch() + 60000;
        }
        if (code != 200) {
            kLogger.warning() << "beat grids not sent:" << code;
        } else if (done > 0 && sendGrids(thenSync)) {
            return; // the next part
        }
        if (thenSync) {
            sync(); // the collection (m_gridsSent: not sent twice)
        }
    });
    return true;
}

// Phone: the notes not yet on the PC go there (only tracks the PC knows).
bool QmlPcSyncProxy::sendNotes() {
    QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    if (!pNotes || m_token.isEmpty() || m_host.isEmpty()) {
        return false;
    }
    QJsonArray batch;
    int bytes = 0;
    for (const QVariant& value : pNotes->pendingNotes()) {
        const QVariantMap note = value.toMap();
        const QString key = note.value(QStringLiteral("key")).toString();
        const QString id = trackIdForUrl(QUrl::fromLocalFile(key).toString());
        if (id.isEmpty()) {
            continue; // a file the PC does not have
        }
        // Fields with an open conflict wait for the decision.
        QVariantMap fields = QmlTrackNotesProxy::changedFields(note);
        for (const QString& field : note.value(QStringLiteral("conflicts")).toMap().keys()) {
            fields.remove(field);
        }
        if (fields.isEmpty()) {
            continue;
        }
        // Values the user chose in a conflict ("Phone").
        const QVariantMap confirmed = note.value(QStringLiteral("confirmed")).toMap();
        for (auto it = fields.begin(); it != fields.end(); ++it) {
            if (confirmed.value(it.key()).toBool()) {
                QVariantMap field = it.value().toMap();
                field.insert(QStringLiteral("confirmed"), true);
                it.value() = field;
            }
        }
        const QJsonObject item{{QStringLiteral("key"), key},
                {QStringLiteral("modified"), note.value(QStringLiteral("modified")).toString()},
                {QStringLiteral("id"), id},
                {QStringLiteral("fields"), QJsonObject::fromVariantMap(fields)}};
        bytes += static_cast<int>(QJsonDocument(item).toJson(QJsonDocument::Compact).size());
        if (bytes > kMaxRequestBytes - 1024) {
            break; // the rest with the next sync
        }
        batch.append(item);
    }
    if (batch.isEmpty()) {
        return false;
    }
    if (!m_pNetwork) {
        m_pNetwork = new QNetworkAccessManager(this);
    }
    QNetworkRequest request(
            QUrl(QStringLiteral("http://%1:%2/flxxx3/notes").arg(m_host).arg(m_port)));
    request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(15000);
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("notes"), batch}})
                                    .toJson(QJsonDocument::Compact);
    QHash<QString, QPair<QString, QString>> sentCues; // key -> id, cues
    for (const QJsonValue& value : std::as_const(batch)) {
        const QJsonObject item = value.toObject();
        const QJsonObject fields = item.value(QStringLiteral("fields")).toObject();
        if (fields.contains(QStringLiteral("cues"))) {
            sentCues.insert(item.value(QStringLiteral("key")).toString(),
                    {item.value(QStringLiteral("id")).toString(),
                            fields.value(QStringLiteral("cues"))
                                    .toObject()
                                    .value(QStringLiteral("value"))
                                    .toString()});
        }
    }
    QNetworkReply* pReply = m_pNetwork->post(request, body);
    connect(pReply, &QNetworkReply::finished, this, [this, pReply, sentCues]() {
        pReply->deleteLater();
        const int code = pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(pReply->readAll()).object();
        QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
        if (code == 200 && pNotes) {
            for (const QJsonValue& value : answer.value(QStringLiteral("results")).toArray()) {
                const QJsonObject result = value.toObject();
                if (result.value(QStringLiteral("unknown")).toBool()) {
                    continue;
                }
                QStringList accepted;
                for (const QJsonValue& field : result.value(QStringLiteral("accepted")).toArray()) {
                    accepted.append(field.toString());
                }
                const auto cues =
                        sentCues.constFind(result.value(QStringLiteral("key")).toString());
                if (cues != sentCues.constEnd() && accepted.contains(QStringLiteral("cues"))) {
                    setAppliedCues(cues->first, cues->second); // both have them now
                }
                pNotes->noteSent(result.value(QStringLiteral("key")).toString(),
                        result.value(QStringLiteral("modified")).toString(),
                        accepted,
                        result.value(QStringLiteral("conflicts")).toObject().toVariantMap());
            }
        } else if (code != 200) {
            kLogger.warning() << "notes not sent:" << code
                              << answer.value(QStringLiteral("error")).toString();
        }
        sync(); // the collection (m_notesSent: the notes are not sent twice)
    });
    return true;
}

// Phone: notes follow the values the PC has now.
void QmlPcSyncProxy::takePcValuesIntoNotes() {
    QmlTrackNotesProxy* pNotes = QmlTrackNotesProxy::instance();
    if (!pNotes) {
        return;
    }
    QHash<QString, QJsonObject> tracks;
    for (const QJsonValue& value : m_library.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = value.toObject();
        tracks.insert(track.value(QStringLiteral("id")).toString(), track);
    }
    for (const QString& key : pNotes->noteKeys()) {
        const QString id = trackIdForUrl(QUrl::fromLocalFile(key).toString());
        if (id.isEmpty() || !tracks.contains(id)) {
            continue;
        }
        const QJsonObject track = tracks.value(id);
        QVariantMap values;
        for (const char* field : {"rating", "comment", "title", "artist", "album", "genre"}) {
            values.insert(QLatin1String(field), track.value(QLatin1String(field)).toVariant());
        }
        const int year = track.value(QStringLiteral("year")).toInt();
        values.insert(QStringLiteral("year"), year > 0 ? QString::number(year) : QString());
        if (m_library.value(QStringLiteral("cueSync")).toInt() == 1) {
            values.insert(QStringLiteral("cues"), track.value(QStringLiteral("cues")).toString());
        }
        pNotes->takePcValues(key, values);
    }
}

// Phone: the changes to the computer.
void QmlPcSyncProxy::sendChanges() {
    if (m_sending || m_changes.isEmpty() || m_token.isEmpty() || m_host.isEmpty()) {
        return;
    }
    if (!m_pNetwork) {
        m_pNetwork = new QNetworkAccessManager(this);
    }
    m_sending = true;
    setChangesState(QStringLiteral("sending"));
    QNetworkRequest request(
            QUrl(QStringLiteral("http://%1:%2/flxxx3/changes").arg(m_host).arg(m_port)));
    request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(15000);
    // At most what fits into one request of the computer.
    QJsonArray batch;
    int bytes = 0;
    for (const QJsonValue& change : std::as_const(m_changes)) {
        bytes += static_cast<int>(
                QJsonDocument(change.toObject()).toJson(QJsonDocument::Compact).size());
        if (bytes > kMaxRequestBytes - 1024) {
            break;
        }
        batch.append(change);
    }
    const QByteArray body = QJsonDocument(QJsonObject{{QStringLiteral("changes"), batch}})
                                    .toJson(QJsonDocument::Compact);
    QNetworkReply* pReply = m_pNetwork->post(request, body);
    connect(pReply, &QNetworkReply::finished, this, [this, pReply]() {
        pReply->deleteLater();
        m_sending = false;
        const int code = pReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(pReply->readAll()).object();
        if (code == 200) {
            QSet<QString> accepted;
            for (const QJsonValue& uid : answer.value(QStringLiteral("accepted")).toArray()) {
                accepted.insert(uid.toString());
            }
            QJsonArray rest;
            for (const QJsonValue& change : std::as_const(m_changes)) {
                if (!accepted.contains(
                            change.toObject().value(QStringLiteral("uid")).toString())) {
                    rest.append(change);
                }
            }
            m_changes = rest;
            saveChanges();
            setChangesState(QString());
            emit changesChanged();
            if (!m_changes.isEmpty() && !accepted.isEmpty()) {
                sendChanges(); // the next part
                return;
            }
        } else {
            setChangesState(code == 0 ? QString()
                                      : QStringLiteral("PC: ") +
                            answer.value(QStringLiteral("error")).toString());
        }
        if (m_syncAfterSend) {
            m_syncAfterSend = false;
            if (code == 200) {
                sync();
            } else {
                setStatus(QStringLiteral("Playlist changes could not be sent"), false);
            }
        }
    });
}

} // namespace qml
} // namespace mixxx
