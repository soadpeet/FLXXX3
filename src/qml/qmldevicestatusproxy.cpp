#include "qml/qmldevicestatusproxy.h"

#include <QDir>
#include <QFileInfo>
#include <QStorageInfo>
#include <QWindow>
#include <QtConcurrent>
#include <algorithm>

#include "controllers/controller.h"
#include "moc_qmldevicestatusproxy.cpp"
#include "platform/platformservices.h"
#include "qml/qmlproductproxy.h"
#include "util/cmdlineargs.h"
#include "util/flxidlesound.h"
#include "util/flxlogbundle.h"
#include "util/logging.h"

namespace mixxx {
namespace qml {

namespace {
constexpr int kUpdateIntervalMs = 500;

QVariantMap storageDetails(const QString& path, const QString& fallbackLabel) {
    QVariantMap info;
    const QStorageInfo storage(path);
    info.insert(QStringLiteral("present"), storage.isValid() && storage.isReady());
    info.insert(QStringLiteral("path"), path);
    QString label = storage.name();
    if (label.isEmpty()) {
        label = fallbackLabel;
    }
    info.insert(QStringLiteral("label"), label);
    info.insert(QStringLiteral("total"), static_cast<double>(storage.bytesTotal()));
    info.insert(QStringLiteral("free"), static_cast<double>(storage.bytesAvailable()));
    return info;
}
} // namespace

QmlDeviceStatusProxy::QmlDeviceStatusProxy(QObject* parent)
        : QObject(parent) {
    connect(&m_timer, &QTimer::timeout, this, &QmlDeviceStatusProxy::update);
    connect(&m_idsWatcher,
            &QFutureWatcher<QStringList>::finished,
            this,
            &QmlDeviceStatusProxy::onVolumeIdsRead);
    m_timer.start(kUpdateIntervalMs);
    update();
    // At once (Android Auto asks for its lists before anything plays).
    platform::setMediaCommandHandler([this](const QString& command, qint64 positionMs) {
        if (!command.startsWith(QLatin1String("browse")) && command != QLatin1String("pause")) {
            FlxIdleSound::wake();
        }
        emit mediaCommand(command, static_cast<double>(positionMs));
    });
}

QVariantMap QmlDeviceStatusProxy::stickInfo(int slot) const {
    if (slot < 1 || slot > kSlots || m_slotIds[slot - 1].isEmpty()) {
        QVariantMap none;
        none.insert(QStringLiteral("present"), false);
        return none;
    }
    const QString id = m_slotIds[slot - 1];
    QVariantMap info = storageDetails(platform::removableVolumePath(id), id);
    // The id as the Rekordbox device list names the volume (uuid on Android, "E:" on Windows).
    info.insert(QStringLiteral("id"), id);
#ifdef Q_OS_WIN
    // The next stick can get the same drive letter: the id of the volume.
    const QString volume = QString::fromUtf8(QStorageInfo(platform::removableVolumePath(id)).device());
    info.insert(QStringLiteral("key"), volume.isEmpty() ? id : volume);
#else
    info.insert(QStringLiteral("key"), id);
#endif
    const QString label = platform::removableVolumeLabel(id);
    if (!label.isEmpty()) {
        info.insert(QStringLiteral("label"), label);
    }
    return info;
}

QVariantMap QmlDeviceStatusProxy::tabletInfo() const {
    const QString name = platform::internalStorageName();
    QVariantMap info = storageDetails(platform::internalStoragePath(), name);
    info.insert(QStringLiteral("name"), name);
    return info;
}

QStringList QmlDeviceStatusProxy::subDirectories(const QString& path) const {
    QStringList names;
    const QDir dir(path);
    const QFileInfoList entries = dir.entryInfoList(
            QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable, QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& entry : entries) {
        if (!entry.fileName().startsWith(QLatin1Char('.'))) {
            names << entry.fileName();
        }
    }
    return names;
}

void QmlDeviceStatusProxy::update() {
    if (!m_idsWatcher.isRunning()) {
        m_idsWatcher.setFuture(QtConcurrent::run(platform::removableVolumeIds));
    }
    refreshState();
}

void QmlDeviceStatusProxy::onVolumeIdsRead() {
    m_volumeIds = m_idsWatcher.result();
    refreshState();
}

void QmlDeviceStatusProxy::refreshState() {
    const bool oldController = m_controllerConnected;
    const QString oldName = m_controllerName;
    const bool oldStick = m_stickPresent;
    const int oldCopies = m_cacheCopies;
    const QVariantList oldSlotsBusy = slotsBusy();
    const QStringList oldSlotIds = slotIds();

    m_controllerConnected = Controller::openControllerCount() > 0;
    m_controllerName = m_controllerConnected
            ? Controller::lastOpenedControllerName()
            : QString();

    // A stick keeps its slot (USB1 / USB2) while it stays plugged in.
    const QStringList ids = m_volumeIds;
    for (QString& slotId : m_slotIds) {
        if (!ids.contains(slotId)) {
            slotId.clear();
        }
    }
    for (const QString& id : ids) {
        if (std::find(std::begin(m_slotIds), std::end(m_slotIds), id) != std::end(m_slotIds)) {
            continue;
        }
        for (QString& slotId : m_slotIds) {
            if (slotId.isEmpty()) {
                slotId = id;
                break;
            }
        }
    }
    m_stickPresent = !ids.isEmpty();
    const QStringList pending = platform::trackCacheBusyPaths(2500);
    for (int slot = 0; slot < kSlots; ++slot) {
        m_slotPresent[slot] = !m_slotIds[slot].isEmpty();
        m_slotBusy[slot] = false;
        if (m_slotPresent[slot]) {
            const QString marker = QStringLiteral("/") + m_slotIds[slot] + QStringLiteral("/");
            for (const QString& path : pending) {
                if (path.contains(marker)) {
                    m_slotBusy[slot] = true;
                    break;
                }
            }
        }
    }
    m_cacheCopies = platform::trackCachePendingCopies();

    if (oldController != m_controllerConnected || oldName != m_controllerName ||
            oldStick != m_stickPresent || oldCopies != m_cacheCopies ||
            oldSlotIds != slotIds() || oldSlotsBusy != slotsBusy()) {
        emit changed();
    }
}

void QmlDeviceStatusProxy::setScreenBrightness(double value) {
    platform::setScreenBrightness(value);
}

void QmlDeviceStatusProxy::lockScreen() {
    platform::keepScreenOn();
}

void QmlDeviceStatusProxy::log(const QString& text) {
    platform::log(text);
}

QString QmlDeviceStatusProxy::logFilePath() const {
    return Logging::logFilePath();
}

QString QmlDeviceStatusProxy::libraryFolder() const {
    return QDir::toNativeSeparators(QDir::cleanPath(CmdlineArgs::Instance().getSettingsPath()));
}

QString QmlDeviceStatusProxy::moveLibraryTo(const QString& path) {
#if defined(FLXXX3) && !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    return CmdlineArgs::Instance().requestLibraryMove(path);
#else
    Q_UNUSED(path);
    return QStringLiteral("Not on this device.");
#endif
}

QString QmlDeviceStatusProxy::pendingLibraryMove() const {
#if defined(FLXXX3) && !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    return CmdlineArgs::Instance().pendingLibraryMove();
#else
    return QString();
#endif
}

void QmlDeviceStatusProxy::cancelLibraryMove() {
#if defined(FLXXX3) && !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    CmdlineArgs::Instance().cancelLibraryMove();
#endif
}

int QmlDeviceStatusProxy::ejectStick(int slot) {
    if (slot < 1 || slot > kSlots || m_slotIds[slot - 1].isEmpty()) {
        return 1;
    }
    return platform::ejectRemovableVolume(m_slotIds[slot - 1]);
}

void QmlDeviceStatusProxy::setPortrait(bool portrait) {
    platform::setPortrait(portrait);
}

bool QmlDeviceStatusProxy::setWindowBlur(QObject* window, bool on) {
    return platform::setWindowBlur(qobject_cast<QWindow*>(window), on);
}

void QmlDeviceStatusProxy::moveToBackground() {
    platform::moveToBackground();
}

void QmlDeviceStatusProxy::updateMediaPlayer(const QString& title,
        const QString& artist,
        double durationSeconds,
        double positionSeconds,
        bool playing) {
    platform::setMediaCommandHandler([this](const QString& command, qint64 positionMs) {
        if (!command.startsWith(QLatin1String("browse")) && command != QLatin1String("pause")) {
            FlxIdleSound::wake();
        }
        emit mediaCommand(command, static_cast<double>(positionMs));
    });
    platform::updateMediaPlayer(title,
            artist,
            static_cast<qint64>(durationSeconds * 1000),
            static_cast<qint64>(positionSeconds * 1000),
            playing);
}

void QmlDeviceStatusProxy::mediaBrowseReply(int id, const QString& json) {
    platform::mediaBrowseReply(id, json);
}

void QmlDeviceStatusProxy::mediaListsChanged(const QString& parentId) {
    platform::mediaListsChanged(parentId);
}

void QmlDeviceStatusProxy::setMediaModes(bool shuffle, bool repeat) {
    platform::setMediaModes(shuffle, repeat);
}

void QmlDeviceStatusProxy::setFineVolume(bool on) {
    platform::setFineVolume(on);
}

void QmlDeviceStatusProxy::stopMediaPlayer() {
    platform::stopMediaPlayer();
}

void QmlDeviceStatusProxy::setStartMonitor(int index) {
    platform::setStartMonitor(index);
}

QString QmlDeviceStatusProxy::otherScreen() const {
    return platform::otherScreen();
}

void QmlDeviceStatusProxy::moveToOtherScreen() {
    platform::moveToOtherScreen();
}

void QmlDeviceStatusProxy::shareLog() {
    Logging::flushLogFile();
    const QString path = Logging::logFilePath();
    if (!path.isEmpty()) {
        platform::shareLogFiles(path);
    }
}

bool QmlDeviceStatusProxy::sendLog() {
    Logging::flushLogFile();
    const QString log = Logging::logFilePath();
    const QString path = log.isEmpty() ? QString() : writeLogBundle(log);
    if (path.isEmpty()) {
        qWarning() << "FLXXX3 send log: the file could not be written";
        return false;
    }
    qWarning() << "FLXXX3 send log:" << QFileInfo(path).fileName() << QFileInfo(path).size()
               << "bytes";
    platform::shareFile(path, QStringLiteral("FLXXX3 log ") + QmlProductProxy::version());
    return true;
}

void QmlDeviceStatusProxy::quitApp() {
    platform::quitApp();
}

} // namespace qml
} // namespace mixxx
