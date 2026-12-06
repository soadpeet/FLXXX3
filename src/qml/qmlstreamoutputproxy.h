#pragma once

#include <QJSEngine>
#include <QObject>
#include <QQmlEngine>
#include <QStringList>
#include <QTimer>

#include "preferences/usersettings.h"

namespace mixxx {
namespace qml {

/// FLXXX3, UTILITY > STREAM OUTPUT: the second output of the set for OBS (Windows only, see
/// soundio/flxxx3streamoutput.h). On other platforms `available` is false.
class QmlStreamOutputProxy : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QStringList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QString device READ device WRITE setDevice NOTIFY changed)
    // "" (off), "starting", "running", or an error text.
    Q_PROPERTY(QString status READ status NOTIFY changed)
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
    QTimer m_timer;
};

} // namespace qml
} // namespace mixxx
