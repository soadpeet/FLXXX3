#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <atomic>

namespace mixxx {

/// FLXXX3: writes to the log what helps to find faults days later (tools/flxlog/log_check.py
/// reads it): a blocked interface, sound dropouts, and memory use every ten minutes.
/// Lives on the GUI thread. All lines are warnings, which are always written.
class FlxHealthLog : public QObject {
  public:
    explicit FlxHealthLog(QObject* pParent = nullptr);

    /// First line of every log on the desktop (Android: androidcrashlog::install).
    static void logStart();

    /// Sound dropouts that a driver counts itself (FLXXX3's USB driver), any thread.
    static std::atomic<int> s_driverDropouts;

  private:
    void tick();

    QTimer m_timer;
    QElapsedTimer m_sinceTick;
    QElapsedTimer m_sinceDropoutLine;
    QElapsedTimer m_sinceStatus;
    bool m_wasActive{false};
    int m_lastEngineCount{0};
    int m_lastDriverCount{0};
    int m_newDropouts{0};
    int m_totalDropouts{0};
};

} // namespace mixxx
