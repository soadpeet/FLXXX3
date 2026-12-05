#pragma once

#include <QFutureWatcher>
#include <QJSEngine>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <QQmlEngine>
#include <QString>
#include <QTimer>

namespace mixxx {
namespace qml {

/// FLXXX3, every platform: values for the status bar and the SOURCE screen (controller,
/// removable media, background cache copy) and a few system functions. The system access
/// itself is in src/platform (platformservices.h), one implementation per platform.
class QmlDeviceStatusProxy : public QObject {
    Q_OBJECT
    Q_PROPERTY(int batteryPercent READ batteryPercent NOTIFY changed)
    Q_PROPERTY(bool batteryCharging READ batteryCharging NOTIFY changed)
    Q_PROPERTY(bool controllerConnected READ controllerConnected NOTIFY changed)
    Q_PROPERTY(QString controllerName READ controllerName NOTIFY changed)
    Q_PROPERTY(bool stickPresent READ stickPresent NOTIFY changed)
    Q_PROPERTY(int cacheCopies READ cacheCopies NOTIFY changed)
    // Up to two removable volumes (USB1 / USB2). A stick keeps its slot while
    // it is plugged in. "Busy" while files of it are being copied: do not
    // remove it then.
    Q_PROPERTY(bool stick1Present READ stick1Present NOTIFY changed)
    Q_PROPERTY(bool stick2Present READ stick2Present NOTIFY changed)
    Q_PROPERTY(bool stick1Busy READ stick1Busy NOTIFY changed)
    Q_PROPERTY(bool stick2Busy READ stick2Busy NOTIFY changed)
    QML_NAMED_ELEMENT(DeviceStatus)
    QML_SINGLETON
  public:
    explicit QmlDeviceStatusProxy(QObject* parent = nullptr);

    static QmlDeviceStatusProxy* create(
            QQmlEngine* pQmlEngine, [[maybe_unused]] QJSEngine* pJsEngine) {
        return new QmlDeviceStatusProxy(pQmlEngine);
    }

    int batteryPercent() const {
        return m_batteryPercent;
    }
    bool batteryCharging() const {
        return m_batteryCharging;
    }
    bool controllerConnected() const {
        return m_controllerConnected;
    }
    QString controllerName() const {
        return m_controllerName;
    }
    bool stickPresent() const {
        return m_stickPresent;
    }
    int cacheCopies() const {
        return m_cacheCopies;
    }
    bool stick1Present() const {
        return m_slotPresent[0];
    }
    bool stick2Present() const {
        return m_slotPresent[1];
    }
    bool stick1Busy() const {
        return m_slotBusy[0];
    }
    bool stick2Busy() const {
        return m_slotBusy[1];
    }

    // Details of the stick in slot 1 or 2 (present, id, label, path, total, free).
    Q_INVOKABLE QVariantMap stickInfo(int slot) const;
    // The device's own storage (own music folders live here): present, label, path, total,
    // free and name (TABLET on Android, PC on Windows).
    Q_INVOKABLE QVariantMap tabletInfo() const;
    // Sub folders of `path` (names, sorted, without hidden ones) for the folder picker.
    Q_INVOKABLE QStringList subDirectories(const QString& path) const;
    // Brightness of the screen of this app: 0 - 1, or a negative value for the
    // brightness of the system settings.
    Q_INVOKABLE void setScreenBrightness(double value);
    // Keeps the screen on and hides the system bars (no app pinning).
    Q_INVOKABLE void lockScreen();
    // Writes a line to the system log (Android: tag mixxx-qml), for debugging QML.
    Q_INVOKABLE void log(const QString& text);
    // Unpins and closes the app.
    Q_INVOKABLE void quitApp();
    // ADVANCED SETTINGS > INFO: where the log is, and SHARE LOG (Android: share menu,
    // desktop: opens the folder).
    Q_INVOKABLE QString logFilePath() const;
    Q_INVOKABLE void shareLog();
    // SOURCE > EJECT: ejects the stick of slot 1 or 2. Result: 0 = safe to unplug, 1 = failed
    // (files in use), 2 = the system storage settings were opened (Android).
    Q_INVOKABLE int ejectStick(int slot);
    // START > SCREEN on Android: the monitor the app starts on next time.
    Q_INVOKABLE void setStartMonitor(int index);
    Q_INVOKABLE void setPortrait(bool portrait);
    Q_INVOKABLE void moveToBackground();
    // Computer (Windows 11): the blurred desktop behind the transparent parts of the window.
    Q_INVOKABLE bool setWindowBlur(QObject* window, bool on);
    // PLAYER mode as a media app of the system (Android): see platform::updateMediaPlayer.
    Q_INVOKABLE void updateMediaPlayer(const QString& title,
            const QString& artist,
            double durationSeconds,
            double positionSeconds,
            bool playing);
    Q_INVOKABLE void stopMediaPlayer();

  signals:
    void changed();
    // A button of the system player: "play", "pause", "toggle", "next", "previous", "seek"
    // (positionMs).
    void mediaCommand(const QString& command, double positionMs);

  private slots:
    void update();
    void onVolumeIdsRead();

  private:
    void refreshState();

    QTimer m_timer;
    // Listing the removable volumes takes some ms (Android: /proc/self/mountinfo): done off
    // the GUI thread.
    QFutureWatcher<QStringList> m_idsWatcher;
    QStringList m_volumeIds;
    int m_batteryPercent = -1;
    bool m_batteryCharging = false;
    bool m_controllerConnected = false;
    QString m_controllerName;
    bool m_stickPresent = false;
    int m_cacheCopies = 0;
    QString m_slotIds[2];
    bool m_slotPresent[2] = {false, false};
    bool m_slotBusy[2] = {false, false};
};

} // namespace qml
} // namespace mixxx
