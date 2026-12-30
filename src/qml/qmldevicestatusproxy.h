#pragma once

#include <iterator>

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
    // The removable volumes (USB1, USB2, ...). A stick keeps its slot while
    // it is plugged in. "Busy" while files of it are being copied: do not
    // remove it then.
    Q_PROPERTY(bool stick1Present READ stick1Present NOTIFY changed)
    Q_PROPERTY(bool stick2Present READ stick2Present NOTIFY changed)
    Q_PROPERTY(bool stick1Busy READ stick1Busy NOTIFY changed)
    Q_PROPERTY(bool stick2Busy READ stick2Busy NOTIFY changed)
    // All slots (USB1, USB2, ...): the id of the stick (empty: none), and whether it is being
    // accessed.
    Q_PROPERTY(QStringList slotIds READ slotIds NOTIFY changed)
    Q_PROPERTY(QVariantList slotsBusy READ slotsBusy NOTIFY changed)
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

    QStringList slotIds() const {
        return QStringList(std::begin(m_slotIds), std::end(m_slotIds));
    }
    QVariantList slotsBusy() const {
        return QVariantList(std::begin(m_slotBusy), std::end(m_slotBusy));
    }

    // Details of the stick in a slot, from 1 (present, id, label, path, total, free; key: names
    // this very stick, also after it was unplugged).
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
    // FLXXX3 (computer): the folder of the library (settings, databases, analyses) and its move
    // to another folder at the next start ("" from moveLibraryTo: noted; else the reason).
    Q_INVOKABLE QString libraryFolder() const;
    Q_INVOKABLE QString moveLibraryTo(const QString& path);
    Q_INVOKABLE QString pendingLibraryMove() const;
    Q_INVOKABLE void cancelLibraryMove();
    Q_INVOKABLE void shareLog();
    // UTILITY > SEND LOG: all logs in one text file, offered with the share menu of the system
    // (Android and Windows: mail, WhatsApp, ...). False if the file could not be written.
    Q_INVOKABLE bool sendLog();
    // SOURCE > EJECT: ejects the stick of a slot (from 1). Result: 0 = safe to unplug, 1 = failed
    // (files in use), 2 = the system storage settings were opened (Android).
    Q_INVOKABLE int ejectStick(int slot);
    // START > SCREEN on Android: the monitor the app starts on next time.
    Q_INVOKABLE void setStartMonitor(int index);
    // Android: the running app moves between the phone and an external monitor, see
    // platform::otherScreen().
    Q_INVOKABLE QString otherScreen() const;
    Q_INVOKABLE void moveToOtherScreen();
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
    // Android Auto, see platform::mediaBrowseReply().
    Q_INVOKABLE void mediaBrowseReply(int id, const QString& json);
    Q_INVOKABLE void mediaListsChanged(const QString& parentId);
    Q_INVOKABLE void setMediaModes(bool shuffle, bool repeat);
    /// Android: the volume keys go in smaller steps while the app is in front.
    Q_INVOKABLE void setFineVolume(bool on);

  signals:
    void changed();
    // A button of the system player: "play", "pause", "toggle", "next", "previous", "seek"
    // (positionMs); Android Auto: "browse\n<list>" (positionMs = id of the request),
    // "playid\n<entry>", "shuffle", "repeat".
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
    static constexpr int kSlots = 8;
    QString m_slotIds[kSlots];
    bool m_slotPresent[kSlots] = {};
    bool m_slotBusy[kSlots] = {};
};

} // namespace qml
} // namespace mixxx
