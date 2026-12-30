#include "engine/enginepregain.h"

#include "control/controlaudiotaperpot.h"
#include "control/controlobject.h"
#include "control/controlpotmeter.h"
#include "engine/effects/groupfeaturestate.h"
#include "moc_enginepregain.cpp"
#include "util/math.h"
#include "util/sample.h"

#include <algorithm>

namespace {

// Bends the speed to gain curve for a natural vinyl sound
constexpr CSAMPLE_GAIN kSpeedGainMultiplier = 4.0f;
// -1 dB to not risk any clipping even for lossy track that may have samples above 1.0
constexpr CSAMPLE_GAIN kMaxTotalGainBySpeed = 0.9f;
// value to normalize gain to 1 at speed one
const CSAMPLE_GAIN kSpeedOneDiv = std::log10((1 * kSpeedGainMultiplier) + 1);
} // anonymous namespace

ControlPotmeter* EnginePregain::s_pReplayGainBoost = nullptr;
ControlPotmeter* EnginePregain::s_pDefaultBoost = nullptr;
ControlObject* EnginePregain::s_pEnableReplayGain = nullptr;
ControlObject* EnginePregain::s_pPlayerLevel = nullptr;
ControlObject* EnginePregain::s_pPlayerVolume = nullptr;

EnginePregain::EnginePregain(const QString& group)
        : m_dSpeed(0.0),
          m_dOldSpeed(0.0),
          m_dNonScratchSpeed(1.0),
          m_scratching(false),
          m_fPrevGain(1.0),
          m_prevLevelGain(1.0),
          m_playerGain(1.0),
          m_bSmoothFade(false) {
    m_pPotmeterPregain = new ControlAudioTaperPot(ConfigKey(group, "pregain"), -12, 12, 0.5);
    //Replay Gain things
    m_pCOReplayGain = new ControlObject(ConfigKey(group, "replaygain"));
    // The loudest sample of the track (0: not known).
    m_pCOReplayGainPeak = new ControlObject(ConfigKey(group, "replaygain_peak"));
    m_pTotalGain = new ControlObject(ConfigKey(group, "total_gain"));
    m_pPassthroughEnabled = ControlObject::getControl(ConfigKey(group, "passthrough"));

    if (s_pReplayGainBoost == nullptr) {
        s_pReplayGainBoost = new ControlAudioTaperPot(ConfigKey("[ReplayGain]", "ReplayGainBoost"), -12, 12, 0.5);
        s_pDefaultBoost = new ControlAudioTaperPot(ConfigKey("[ReplayGain]", "DefaultBoost"), -12, 12, 0.5);
        s_pEnableReplayGain = new ControlObject(ConfigKey("[ReplayGain]", "ReplayGainEnabled"));
        s_pPlayerLevel = new ControlObject(ConfigKey("[ReplayGain]", "PlayerLevel"));
        s_pPlayerVolume = new ControlObject(ConfigKey("[ReplayGain]", "PlayerVolume"));
        s_pPlayerVolume->set(1.0);
    }
}

EnginePregain::~EnginePregain() {
    delete m_pPotmeterPregain;
    delete m_pCOReplayGain;
    delete m_pCOReplayGainPeak;
    delete m_pTotalGain;

    delete s_pEnableReplayGain;
    s_pEnableReplayGain = nullptr;
    delete s_pPlayerLevel;
    s_pPlayerLevel = nullptr;
    delete s_pPlayerVolume;
    s_pPlayerVolume = nullptr;
    delete s_pReplayGainBoost;
    s_pReplayGainBoost = nullptr;
    delete s_pDefaultBoost;
    s_pDefaultBoost = nullptr;
}

void EnginePregain::setSpeedAndScratching(double speed, bool scratching) {
    m_dOldSpeed = m_dSpeed;
    m_dSpeed = speed;
    if (!scratching) {
        m_dNonScratchSpeed = speed;
    }
    m_scratching = scratching;
}

void EnginePregain::process(CSAMPLE* pInOut, const std::size_t bufferSize) {
    const auto fReplayGain = static_cast<CSAMPLE_GAIN>(m_pCOReplayGain->get());
    CSAMPLE_GAIN fReplayGainCorrection;
#ifdef FLXXX3
    // FLXXX3: up to v0.1.1 every track played 6 dB below its own level (the default
    // boost of Mixxx for tracks without a ReplayGain value). The trims and the meters
    // are set for that level, so it stays the reference: AUTO GAIN off, or no value yet.
    const CSAMPLE_GAIN kReferenceGain = static_cast<CSAMPLE_GAIN>(db2ratio(-6.0));
#endif
    if (!s_pEnableReplayGain->toBool() || m_pPassthroughEnabled->toBool()) {
        // Override replaygain value if passing through
        // TODO(XXX): consider a good default.
        // Do we expect an replaygain leveled input or
        // Normalized to 1 input?
        fReplayGainCorrection = 1; // We expect a replaygain leveled input
#ifdef FLXXX3
        if (!m_pPassthroughEnabled->toBool()) {
            fReplayGainCorrection = kReferenceGain;
        }
#endif
    } else if (fReplayGain == 0) {
        // use predicted replaygain
#ifdef FLXXX3
        fReplayGainCorrection = kReferenceGain;
#else
        fReplayGainCorrection = static_cast<CSAMPLE_GAIN>(s_pDefaultBoost->get());
#endif
        // We prepare for smoothfading to ReplayGain suggested gain
        // if ReplayGain value changes or ReplayGain is enabled
        m_bSmoothFade = true;
        m_timer.restart();
    } else {
        // Here is the point, when ReplayGain Analyzer takes its action,
        // suggested gain changes from 0 to a nonzero value
        // We want to smoothly fade to this last.
        // Anyway we have some the problem that code cannot block the
        // full process for one second.
        // So we need to alter gain each time ::process is called.

#ifdef FLXXX3
        // The deck value already holds the AUTO GAIN target (ReplayGainSettings::deckRatio).
        const CSAMPLE_GAIN fullReplayGainBoost = fReplayGain;
#else
        const CSAMPLE_GAIN fullReplayGainBoost =
                fReplayGain * static_cast<CSAMPLE_GAIN>(s_pReplayGainBoost->get());
#endif

        // This means that a ReplayGain value has been calculated after the
        // track has been loaded
        constexpr float kFadeSeconds = 1.0f;

        if (m_bSmoothFade) {
            float seconds = static_cast<float>(m_timer.elapsed().toDoubleSeconds());
            if (seconds < kFadeSeconds && m_dSpeed != 0.0 && m_dOldSpeed != 0.0) {
                // Fade smoothly if not stopped, stopping or starting
                const float fadeFrac = seconds / kFadeSeconds;
                fReplayGainCorrection = m_fPrevGain / m_prevLevelGain * (1.0f - fadeFrac) +
                        fadeFrac * fullReplayGainBoost;
            } else {
                m_bSmoothFade = false;
                fReplayGainCorrection = fullReplayGainBoost;
            }
        } else {
            // Passing a user defined boost
            fReplayGainCorrection = fullReplayGainBoost;
        }
    }

    // Clamp gain to within [0, 10.0] to prevent insane gains. This can happen
    // (some corrupt files get really high replay gain values).
    // 10 allows a maximum replay Gain Boost * calculated replay gain of ~2
    auto totalGain = static_cast<CSAMPLE_GAIN>(m_pPotmeterPregain->get()) *
            math_clamp(fReplayGainCorrection, 0.0f, 10.0f);

    m_pTotalGain->set(totalGain);

#ifdef FLXXX3
    // Without a mixer (music player on the phone) nobody needs the 6 dB of room that the trims
    // and faders of the DJ view have: the track plays at the level of its file. With AUTO GAIN
    // every track at the same loudness, -8 LUFS. (Before, each track went up to its loudest
    // sample: tracks of the same loudness played up to 5 dB apart.) A track with high peaks may
    // go 3 dB over, the limiter of the main output takes them.
    CSAMPLE_GAIN levelGain = 1;
    if (s_pPlayerLevel->toBool() && !m_pPassthroughEnabled->toBool()) {
        CSAMPLE_GAIN wanted = 1.0f; // not measured yet, or AUTO GAIN off: as the file is
        if (s_pEnableReplayGain->toBool() && fReplayGain > 0) {
            constexpr double kPlayerAboveDeckDb = 6.0; // -14 + 6 = -8 LUFS
            const auto peak = static_cast<CSAMPLE_GAIN>(m_pCOReplayGainPeak->get());
            wanted = std::min(fReplayGain * static_cast<CSAMPLE_GAIN>(db2ratio(kPlayerAboveDeckDb)),
                    static_cast<CSAMPLE_GAIN>(db2ratio(3.0)) / (peak > 0.01f ? peak : 1.0f));
            wanted = math_clamp(wanted, 0.0f, 10.0f);
        }
        if (m_dSpeed == 0.0 || m_dOldSpeed == 0.0) {
            m_playerGain = wanted;
        } else {
            // Measured while it plays: there within about a second, no jump.
            const double seconds = static_cast<double>(bufferSize) / 2.0 / 44100.0;
            const auto step = static_cast<CSAMPLE_GAIN>(db2ratio(6.0 * seconds));
            m_playerGain = math_clamp(wanted, m_playerGain / step, m_playerGain * step);
        }
        const auto deckGain = math_clamp(fReplayGainCorrection, 0.0f, 10.0f);
        if (deckGain > 0.0f) {
            levelGain = m_playerGain / deckGain;
        }
        levelGain *= math_clamp(static_cast<CSAMPLE_GAIN>(s_pPlayerVolume->get()), 0.0f, 1.0f);
    } else {
        m_playerGain = 1.0f;
    }
#else
    const CSAMPLE_GAIN levelGain = 1;
#endif
    m_prevLevelGain = levelGain;
    totalGain *= levelGain;

    // Vinylsoundemu:
    // Apply Gain change depending on the speed.
    // We have measured -Inf dB at x0, -6 dB at x0.3, 0 dB at x1 and 3.5 dB
    // at 2.5 using a real vinyl.
    // x5 is the maximum physically speed before the needle is starting to
    // lose contact to the vinyl.
    // So we apply a curve here that emulates the gain change up to x 2.5 natural
    // to 3.5 dB and then limits the gain towards 5.5 dB at x5.
    // Since the additional gain will lead to undesired clipping,
    // we do not add more gain then we found in the original track.
    // This compensates a negative ReplayGain or PreGain setting.

    CSAMPLE_GAIN speedGain = std::log10((fabs(static_cast<CSAMPLE_GAIN>(m_dSpeed)) *
                                                kSpeedGainMultiplier) +
                                     1) /
            kSpeedOneDiv;
    // Limit speed Gain to 0 dB if totalGain is already > 0.9 or Limit the
    // resulting totalGain to 0.9 for all other cases. This should avoid clipping even
    // if the source track has some samples above 1.0 due to lossy codecs.
    if (totalGain > kMaxTotalGainBySpeed) {
        speedGain = math_min(1.0f, speedGain);
    } else {
        speedGain = math_min(kMaxTotalGainBySpeed / totalGain, speedGain);
    }
    totalGain *= static_cast<CSAMPLE_GAIN>(speedGain);

    if ((m_dSpeed * m_dOldSpeed < 0) && m_scratching) {
        // direction changed, go though zero if scratching
        SampleUtil::applyRampingGain(&pInOut[0], m_fPrevGain, 0, bufferSize / 2);
        SampleUtil::applyRampingGain(&pInOut[bufferSize / 2], 0, totalGain, bufferSize / 2);
    } else if (totalGain != m_fPrevGain) {
        // Prevent sound wave discontinuities by interpolating from old to new gain
        // if not stopped or starting
        // This handles also the ramping of play (from speed 0) and pause (to speed 0)
        SampleUtil::applyRampingGain(pInOut, m_fPrevGain, totalGain, bufferSize);
    } else {
        // SampleUtil deals with aliased buffers and gains of 1 or 0.
        SampleUtil::applyGain(pInOut, totalGain, bufferSize);
    }
    m_fPrevGain = totalGain;
}

void EnginePregain::collectFeatures(GroupFeatureState* pGroupFeatures) const {
    pGroupFeatures->gain = m_pPotmeterPregain->get();
}
