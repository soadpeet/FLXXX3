#include "qml/qmlstreamoutputproxy.h"

#ifdef FLXXX3_STREAM_OUTPUT
#include "soundio/flxxx3streamoutput.h"
#endif

#include "moc_qmlstreamoutputproxy.cpp"

namespace mixxx {
namespace qml {

QmlStreamOutputProxy::QmlStreamOutputProxy(QObject* parent)
        : QObject(parent) {
#ifdef FLXXX3_STREAM_OUTPUT
    m_device = StreamOutput::configuredDevice(s_pConfig);
    m_status = StreamOutput::status();
    refreshDevices();
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &QmlStreamOutputProxy::poll);
    m_timer.start();
#endif
}

bool QmlStreamOutputProxy::available() const {
#ifdef FLXXX3_STREAM_OUTPUT
    return true;
#else
    return false;
#endif
}

void QmlStreamOutputProxy::setDevice(const QString& device) {
#ifdef FLXXX3_STREAM_OUTPUT
    if (device == m_device) {
        return;
    }
    m_device = device;
    if (m_active) {
        StreamOutput::setDevice(s_pConfig, device);
    } else {
        // Only remembered for the DJ mode, the device is not opened now.
        StreamOutput::saveDevice(s_pConfig, device);
    }
    m_status = StreamOutput::status();
    emit changed();
#else
    Q_UNUSED(device);
#endif
}

void QmlStreamOutputProxy::setActive(bool active) {
    if (active == m_active) {
        return;
    }
    m_active = active;
#ifdef FLXXX3_STREAM_OUTPUT
    if (!active) {
        StreamOutput::stop();
    } else if (!m_device.isEmpty()) {
        StreamOutput::setDevice(nullptr, m_device);
    }
    m_status = StreamOutput::status();
#endif
    emit changed();
}

void QmlStreamOutputProxy::refreshDevices() {
#ifdef FLXXX3_STREAM_OUTPUT
    const QStringList devices = StreamOutput::devices();
    if (devices != m_devices) {
        m_devices = devices;
        emit devicesChanged();
    }
#endif
}

void QmlStreamOutputProxy::poll() {
#ifdef FLXXX3_STREAM_OUTPUT
    const QString status = StreamOutput::status();
    if (status != m_status) {
        m_status = status;
        emit changed();
    }
#endif
}

} // namespace qml
} // namespace mixxx
