// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include "util/flxidlesound.h"

#include <QGuiApplication>

#include "control/controlobject.h"
#include "control/controlproxy.h"
#include "soundio/soundmanager.h"

namespace mixxx {

namespace {

constexpr int kTickMs = 5000;
constexpr qint64 kIdleMs = 30 * 1000;

const QStringList& playerGroups() {
    static const QStringList kGroups = {QStringLiteral("[Channel1]"),
            QStringLiteral("[Channel2]"),
            QStringLiteral("[Channel3]"),
            QStringLiteral("[Channel4]"),
            QStringLiteral("[PreviewDeck1]")};
    return kGroups;
}

bool isOn(const QString& group, const QString& item) {
    const ConfigKey key(group, item);
    return ControlObject::exists(key) && ControlObject::get(key) > 0;
}

bool busy() {
    if (QGuiApplication::applicationState() == Qt::ApplicationActive ||
            isOn(QStringLiteral("[Recording]"), QStringLiteral("status"))) {
        return true;
    }
    for (const QString& group : playerGroups()) {
        if (isOn(group, QStringLiteral("play"))) {
            return true;
        }
    }
    return false;
}

} // namespace

FlxIdleSound* FlxIdleSound::s_pInstance = nullptr;

FlxIdleSound::FlxIdleSound(const std::shared_ptr<SoundManager>& pSoundManager, QObject* pParent)
        : QObject(pParent),
          m_pSoundManager(pSoundManager) {
    s_pInstance = this;
    m_idle.start();
    connect(&m_timer, &QTimer::timeout, this, &FlxIdleSound::tick);
    m_timer.start(kTickMs);
    connect(qGuiApp,
            &QGuiApplication::applicationStateChanged,
            this,
            [](Qt::ApplicationState state) {
                if (state == Qt::ApplicationActive) {
                    wake();
                }
            });
    // Started in any other way (a controller without sound, the interface).
    for (const QString& group : playerGroups()) {
        const ConfigKey key(group, QStringLiteral("play"));
        if (ControlObject::exists(key)) {
            auto* pPlay = new ControlProxy(key, this);
            pPlay->connectValueChanged(this, [](double value) {
                if (value > 0) {
                    wake();
                }
            });
        }
    }
}

FlxIdleSound::~FlxIdleSound() {
    if (s_pInstance == this) {
        s_pInstance = nullptr;
    }
}

// static
void FlxIdleSound::wake() {
    if (s_pInstance) {
        s_pInstance->m_idle.restart();
        if (const auto pSoundManager = s_pInstance->m_pSoundManager.lock()) {
            pSoundManager->wakeSystemOutput();
        }
    }
}

void FlxIdleSound::tick() {
    if (busy()) {
        m_idle.restart();
    } else if (m_idle.elapsed() >= kIdleMs) {
        if (const auto pSoundManager = m_pSoundManager.lock()) {
            pSoundManager->sleepSystemOutput();
        }
    }
}

} // namespace mixxx
