#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <memory>

class SoundManager;

namespace mixxx {

/// FLXXX3 on Android: closes the sound output when the app is in the background and nothing
/// has played for a while, and opens it again as soon as something plays or the app is in
/// front. An open output keeps the engine running (3 % CPU), and Android ends apps in the
/// background that use more than 2 % (phone logs 2026-12-28: 11 times in five days).
/// Not while the sound goes to a controller or a recording runs. Lives on the GUI thread.
class FlxIdleSound : public QObject {
  public:
    explicit FlxIdleSound(
            const std::shared_ptr<SoundManager>& pSoundManager, QObject* pParent = nullptr);
    ~FlxIdleSound() override;

    /// Something is about to play (buttons of the system player, Android Auto): opens the
    /// output at once. A track is only loaded completely while the engine runs.
    static void wake();

  private:
    void tick();

    // (Weak: it must be gone before the controls are when the app ends.)
    std::weak_ptr<SoundManager> m_pSoundManager;
    QTimer m_timer;
    QElapsedTimer m_idle;
    static FlxIdleSound* s_pInstance;
};

} // namespace mixxx
