// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include "util/flxhealthlog.h"

#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QSysInfo>
#include <QtDebug>

#include "control/controlobject.h"
#include "qml/qmlproductproxy.h"

#ifdef Q_OS_WIN
#include <windows.h>
// windows.h first
#include <psapi.h>
#endif

namespace mixxx {

namespace {

constexpr int kTickMs = 1000;
constexpr qint64 kBlockedMs = 2000;
// A longer gap is the computer in standby, not a blocked interface.
constexpr qint64 kStandbyMs = 5 * 60 * 1000;
constexpr qint64 kDropoutLineMs = 60 * 1000;
constexpr qint64 kStatusMs = 10 * 60 * 1000;

/// Memory of the process in MB, -1 if unknown.
int memoryMb() {
#if defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
        return static_cast<int>(counters.WorkingSetSize / (1024 * 1024));
    }
#elif defined(Q_OS_LINUX) || defined(Q_OS_ANDROID)
    QFile status(QStringLiteral("/proc/self/status"));
    if (status.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> lines = status.readAll().split('\n');
        for (const QByteArray& line : lines) {
            if (line.startsWith("VmRSS:")) {
                return line.mid(6).trimmed().split(' ').first().toInt() / 1024;
            }
        }
    }
#endif
    return -1;
}

double controlValue(const char* group, const char* item) {
    const ConfigKey key(QString::fromLatin1(group), QString::fromLatin1(item));
    return ControlObject::exists(key) ? ControlObject::get(key) : 0.0;
}

QString playingDecks() {
    QString decks;
    for (int i = 1; i <= 4; ++i) {
        const QByteArray group = "[Channel" + QByteArray::number(i) + "]";
        if (controlValue(group.constData(), "play") > 0) {
            decks += QString::number(i);
        }
    }
    return decks.isEmpty() ? QStringLiteral("none") : decks;
}

} // namespace

std::atomic<int> FlxHealthLog::s_driverDropouts{0};

// static
void FlxHealthLog::logStart() {
    qWarning().noquote() << "FLXXX3 start" << QDateTime::currentDateTime().toString(Qt::ISODate)
                         << "| version" << qml::QmlProductProxy::version() << "| "
                         << QSysInfo::prettyProductName();
}

FlxHealthLog::FlxHealthLog(QObject* pParent)
        : QObject(pParent) {
    m_sinceTick.start();
    m_sinceDropoutLine.start();
    m_sinceStatus.start();
    connect(&m_timer, &QTimer::timeout, this, &FlxHealthLog::tick);
    m_timer.start(kTickMs);
}

void FlxHealthLog::tick() {
    // In the background the system slows down or stops the timers: only gaps with the app in
    // front before and after count.
    const bool active = QGuiApplication::applicationState() == Qt::ApplicationActive;
    const qint64 blocked = m_sinceTick.restart() - kTickMs;
    if (active && m_wasActive && blocked >= kBlockedMs && blocked < kStandbyMs) {
        qWarning().noquote() << "FLXXX3 blocked: interface did not react for" << blocked
                             << "ms | playing decks" << playingDecks();
    }
    m_wasActive = active;

    // The engine's counter starts at 0 again when the sound devices are opened anew.
    const int engineCount = static_cast<int>(controlValue("[App]", "audio_latency_overload_count"));
    const int driverCount = s_driverDropouts.load(std::memory_order_relaxed);
    m_newDropouts += engineCount >= m_lastEngineCount ? engineCount - m_lastEngineCount
                                                      : engineCount;
    m_newDropouts += driverCount - m_lastDriverCount;
    m_lastEngineCount = engineCount;
    m_lastDriverCount = driverCount;
    if (m_newDropouts > 0 && m_sinceDropoutLine.elapsed() >= kDropoutLineMs) {
        m_totalDropouts += m_newDropouts;
        qWarning().noquote() << "FLXXX3 dropouts:" << m_newDropouts << "new," << m_totalDropouts
                             << "since the start | playing decks" << playingDecks();
        m_newDropouts = 0;
        m_sinceDropoutLine.restart();
    }

    if (m_sinceStatus.elapsed() >= kStatusMs) {
        m_sinceStatus.restart();
        qWarning().noquote() << "FLXXX3 status: memory" << memoryMb() << "MB | dropouts"
                             << m_totalDropouts + m_newDropouts << "| playing decks"
                             << playingDecks() << "| in front" << active;
    }
}

} // namespace mixxx
