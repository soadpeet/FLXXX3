#include "qml/qmlpcsyncproxy.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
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
#include <cmath>
#include <functional>

#include "library/library.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "moc_qmlpcsyncproxy.cpp"
#include "qml/qmllibraryproxy.h"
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
constexpr int kProtocol = 1;
constexpr int kPairingSeconds = 5 * 60;
constexpr int kMaxWrongCodes = 5;
constexpr int kMaxRequestBytes = 64 * 1024;
constexpr double kLengthTolerance = 2.0; // seconds
constexpr int kPingSeconds = 3;           // the connected phone says hello this often
constexpr int kConnectedSeconds = 10;     // the computer counts a phone as connected so long
constexpr int kSearchSeconds = 8;         // the phone looks for its computer so long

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
} // namespace

QmlPcSyncProxy::QmlPcSyncProxy(QObject* parent)
        : QObject(parent) {
    loadClient();
    loadLibrary();
    if (!serverAvailable()) {
        // The phone talks to the computer only while it is connected ("Connect to PC"), not
        // all the time.
        m_pPingTimer = new QTimer(this);
        m_pPingTimer->setInterval(kPingSeconds * 1000);
        connect(m_pPingTimer, &QTimer::timeout, this, &QmlPcSyncProxy::ping);
        m_pConnectTimer = new QTimer(this);
        m_pConnectTimer->setSingleShot(true);
        connect(m_pConnectTimer, &QTimer::timeout, this, [this]() {
            if (m_connectState == QLatin1String("searching")) {
                setConnectState(QStringLiteral("failed"));
            }
        });
        // Files may have been added or moved since the last sync: find the tracks again
        // once the library is up.
        QTimer::singleShot(15000, this, &QmlPcSyncProxy::rematch);
    }
    if (serverAvailable()) {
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
        // The own collection for the music player (source "rekordbox").
        QTimer::singleShot(2000, this, &QmlPcSyncProxy::loadLocalCollection);
    }
}

void QmlPcSyncProxy::loadLocalCollection() {
    if (!serverAvailable()) {
        return;
    }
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
    m_matches.clear();
    m_matched = m_ambiguous = m_missing = 0;
    // On the computer the paths in rekordbox.xml are the files themselves.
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
    kLogger.warning() << "Own rekordbox collection:" << trackCount() << "tracks," << m_matched
                      << "files found," << m_missing << "missing";
    emit libraryChanged();
}

QmlPcSyncProxy::~QmlPcSyncProxy() {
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
        const QJsonObject library = readXml(&error);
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
    if (!m_pSearch) {
        m_pSearch = new QUdpSocket(this);
        connect(m_pSearch, &QUdpSocket::readyRead, this, &QmlPcSyncProxy::onDiscoveryAnswer);
        m_pSearchTimer = new QTimer(this);
        m_pSearchTimer->setSingleShot(true);
        connect(m_pSearchTimer, &QTimer::timeout, this, [this]() {
            m_searching = false;
            emit clientChanged();
        });
    }
    if (m_pSearch->state() != QAbstractSocket::BoundState &&
            !m_pSearch->bind(QHostAddress::AnyIPv4, 0)) {
        setStatus(QStringLiteral("Search not possible: ") + m_pSearch->errorString(), false);
        return;
    }
    m_found.clear();
    m_searching = true;
    emit clientChanged();
    // To every network of the phone (WLAN and the general broadcast address).
    QList<QHostAddress> targets{QHostAddress::Broadcast};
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
                m_pSearch->writeDatagram(kDiscoverAsk, target, kUdpPort);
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
        if (!m_library.value(QStringLiteral("pc")).toString().isEmpty()) {
            m_pcName = m_library.value(QStringLiteral("pc")).toString();
        }
        m_lastSync = QDateTime::currentDateTimeUtc();
        m_pcOnline = true;
        match();
        saveLibrary();
        saveClient();
        setStatus(QStringLiteral("Done: %1 tracks, %2 playlists")
                          .arg(trackCount())
                          .arg(playlistCount()),
                false);
        emit libraryChanged();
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

void QmlPcSyncProxy::rematch() {
    if (m_library.isEmpty()) {
        return;
    }
    match();
    saveLibrary();
    emit libraryChanged();
}

// Finds the tracks of the computer among the files of the phone.
void QmlPcSyncProxy::match() {
    m_matches.clear();
    m_matched = 0;
    m_ambiguous = 0;
    m_missing = 0;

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
                    "track_locations.location FROM library JOIN track_locations "
                    "ON library.location = track_locations.id "
                    "WHERE COALESCE(library.mixxx_deleted, 0) = 0 "
                    "AND COALESCE(track_locations.fs_deleted, 0) = 0"))) {
            while (query.next()) {
                addLocal(query.value(0).toString(),
                        query.value(1).toString(),
                        query.value(2).toDouble(),
                        query.value(3).toString());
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
                    "SELECT artist, title, duration, location FROM rekordbox_library"))) {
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
    for (const QJsonValue& value : tracks) {
        const QJsonObject track = value.toObject();
        const QString id = track.value(QStringLiteral("id")).toString();
        const double duration = track.value(QStringLiteral("duration")).toDouble();
        QVariantMap match;
        const QString name = normalized(
                QFileInfo(track.value(QStringLiteral("file")).toString()).completeBaseName());
        QList<Local> found = name.isEmpty() ? QList<Local>() : fitting(byName.values(name), duration);
        QString how = QStringLiteral("name");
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
        }
        if (paths.size() == 1) {
            match.insert(QStringLiteral("url"), QUrl::fromLocalFile(paths.first()).toString());
            match.insert(QStringLiteral("match"), how);
            ++m_matched;
        } else if (paths.size() > 1) {
            match.insert(QStringLiteral("match"), QStringLiteral("ambiguous"));
            match.insert(QStringLiteral("candidates"), paths);
            ++m_ambiguous;
        } else {
            match.insert(QStringLiteral("match"), QStringLiteral("missing"));
            ++m_missing;
        }
        m_matches.insert(id, match);
    }
    kLogger.warning() << "Matched" << m_matched << "ambiguous" << m_ambiguous << "missing"
                      << m_missing;
}

QVariantList QmlPcSyncProxy::playlistTree() const {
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
                    node.insert(QStringLiteral("path"), path);
                    const bool folder = object.value(QStringLiteral("folder")).toBool();
                    node.insert(QStringLiteral("folder"), folder);
                    if (folder) {
                        const QVariantList children =
                                walk(object.value(QStringLiteral("children")).toArray(), path);
                        node.insert(QStringLiteral("children"), children);
                        node.insert(QStringLiteral("count"), children.size());
                    } else {
                        node.insert(QStringLiteral("count"),
                                object.value(QStringLiteral("tracks")).toArray().size());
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
        for (const QJsonValue& value : tracks) {
            ids.append(value.toObject().value(QStringLiteral("id")).toString());
        }
    } else {
        QJsonArray nodes = m_library.value(QStringLiteral("playlists")).toArray();
        QJsonObject node;
        const QStringList steps = path.split(QLatin1Char('/'));
        for (const QString& step : steps) {
            node = nodes.at(step.toInt()).toObject();
            nodes = node.value(QStringLiteral("children")).toArray();
        }
        for (const QJsonValue& value : node.value(QStringLiteral("tracks")).toArray()) {
            ids.append(value.toString());
        }
    }
    QVariantList list;
    for (const QString& id : std::as_const(ids)) {
        const int index = indexOfId.value(id, -1);
        if (index < 0) {
            continue;
        }
        QVariantMap track = tracks.at(index).toObject().toVariantMap();
        track.remove(QStringLiteral("cues"));
        const QVariantMap match = m_matches.value(id);
        track.insert(QStringLiteral("url"), match.value(QStringLiteral("url")).toString());
        track.insert(QStringLiteral("match"),
                match.value(QStringLiteral("match"), QStringLiteral("missing")).toString());
        list.append(track);
    }
    return list;
}

} // namespace qml
} // namespace mixxx
