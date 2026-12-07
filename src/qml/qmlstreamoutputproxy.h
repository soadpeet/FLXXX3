#pragma once

#include <QJSEngine>
#include <QObject>
#include <QQmlEngine>
#include <QStringList>
#include <QTimer>

#include "preferences/usersettings.h"

namespace mixxx {
namespace qml {

/// FLXXX3, UTILITY > STREAM OUTPUT (DJ mode): the second output of the set, e.g. for streaming
/// (Windows only, see
/// soundio/flxxx3streamoutput.h). On other platforms `available` is false.
class QmlStreamOutputProxy : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QStringList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QString device READ device WRITE setDevice NOTIFY changed)
    // "" (off), "starting", "running", or an error text.
    Q_PROPERTY(QString status READ status NOTIFY changed)
    // Only the DJ mode sends the set out (the music player does not): false stops the output
    // without forgetting the device.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY changed)
    QML_NAMED_ELEMENT(StreamOutput)
    QML_SINGLETON
  public:
    explicit QmlStreamOutputProxy(QObject* parent = nullptr);

    static QmlStreamOutputProxy* create(
            QQmlEngine* pQmlEngine, [[maybe_unused]] QJSEngine* pJsEngine) {
        return new QmlStreamOutputProxy(pQmlEngine);
    }
    static void registerUserSettings(UserSettingsPointer pConfig) {
        s_pConfig = std::move(pConfig);
    }

    bool available() const;
    QStringList devices() const {
        return m_devices;
    }
    QString device() const {
        return m_device;
    }
    void setDevice(const QString& device);
    QString status() const {
        return m_status;
    }
    bool active() const {
        return m_active;
    }
    void setActive(bool active);
    // Reads the playback devices again (a virtual cable installed meanwhile).
    Q_INVOKABLE void refreshDevices();

  signals:
    void changed();
    void devicesChanged();

  private:
    void poll();

    static inline UserSettingsPointer s_pConfig;
    QStringList m_devices;
    QString m_device;
    QString m_status;
    // Off until the UI reports the DJ mode: the stream output never runs in the player.
    bool m_active = false;
    QTimer m_timer;
};

} // namespace qml
} // namespace mixxx
