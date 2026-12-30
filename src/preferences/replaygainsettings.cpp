#include "preferences/replaygainsettings.h"

#include <algorithm>

#include "track/track.h"
#include "util/math.h"

namespace {
const char* kConfigKey = "[ReplayGain]";

const char* kInitialReplayGainBoost = "InitialReplayGainBoost";
const char* kInitialDefaultBoost = "InitialDefaultBoost";
// WARNING: Do not fix the "analyser" spelling here since user config files
// contain these strings.
const char* kReplayGainAnalyzerEnabled = "ReplayGainAnalyserEnabled";
const char* kReplayGainAnalyzerVersion = "ReplayGainAnalyserVersion";
const char* kReplayGainReanalyze = "ReplayGainReanalyze";

const char* kReplayGainEnabled = "ReplayGainEnabled";

constexpr int kInitialDefaultBoostDefault = -6;
} // anonymous namespace

ReplayGainSettings::ReplayGainSettings(UserSettingsPointer pConfig)
    : m_pConfig(pConfig) {
}

int ReplayGainSettings::getInitialReplayGainBoost() const {
    return m_pConfig->getValue(
            ConfigKey(kConfigKey, kInitialReplayGainBoost), 0);
}

void ReplayGainSettings::setInitialReplayGainBoost(int value) {
    m_pConfig->set(ConfigKey(kConfigKey, kInitialReplayGainBoost),
            ConfigValue(value));
}

int ReplayGainSettings::getInitialDefaultBoost() const {
    return m_pConfig->getValue(ConfigKey(kConfigKey, kInitialDefaultBoost),
            kInitialDefaultBoostDefault);
}

void ReplayGainSettings::setInitialDefaultBoost(int value) {
    m_pConfig->set(ConfigKey(kConfigKey, kInitialDefaultBoost),
                ConfigValue(value));
}

bool ReplayGainSettings::getReplayGainEnabled() const {
    return m_pConfig->getValue(
        ConfigKey(kConfigKey, kReplayGainEnabled), true);
}

void ReplayGainSettings::setReplayGainEnabled(bool value) {
    if (value) {
        m_pConfig->set(ConfigKey(kConfigKey, kReplayGainEnabled), ConfigValue(1));
    } else {
        m_pConfig->set(ConfigKey(kConfigKey, kReplayGainEnabled), ConfigValue(0));
    }
}

bool ReplayGainSettings::getReplayGainAnalyzerEnabled() const {
#ifdef FLXXX3
    // FLXXX3: AUTO GAIN (UTILITY). The loudness
    // analysis (EBU R128) costs about 20 % of the analysis time of a track; the
    // result is saved, so every track is measured only once.
    // Not a question of the AUTO GAIN switches: the analyzer threads ask only once, when they
    // start. With AUTO GAIN off at the start of the app no track was measured until its end,
    // also after it was switched on (phone, 2026-12-30). Where nothing is to be measured (DJ
    // mode of the computer without AUTO GAIN), PlayerManager::setMeasureLevels says so.
    return true;
#else
    return m_pConfig->getValue(
        ConfigKey(kConfigKey, kReplayGainAnalyzerEnabled), true);
#endif
}

void ReplayGainSettings::setReplayGainAnalyzerEnabled(bool value) {
    m_pConfig->set(ConfigKey(kConfigKey, kReplayGainAnalyzerEnabled),
                ConfigValue(value));
}

int ReplayGainSettings::getReplayGainAnalyzerVersion() const {
    return m_pConfig->getValue(
            ConfigKey(kConfigKey, kReplayGainAnalyzerVersion), 2);
}

void ReplayGainSettings::setReplayGainAnalyzerVersion(int value) {
    m_pConfig->set(ConfigKey(kConfigKey, kReplayGainAnalyzerVersion),
            ConfigValue(value));
}

bool ReplayGainSettings::getReplayGainReanalyze() const {
    return m_pConfig->getValueString(
        ConfigKey(kConfigKey, kReplayGainReanalyze)).toInt() > 0;
}

void ReplayGainSettings::setReplayGainReanalyze(bool value) {
    m_pConfig->set(ConfigKey(kConfigKey, kReplayGainReanalyze),
                ConfigValue(value));
}

bool ReplayGainSettings::isAnalyzerEnabled(int version) const {
    return getReplayGainAnalyzerEnabled()
            && (version == getReplayGainAnalyzerVersion());
}

bool ReplayGainSettings::isAnalyzerDisabled(int version, TrackPointer tio) const {
    if (isAnalyzerEnabled(version)) {
        if (getReplayGainReanalyze()) {
            // ignore stored replay gain
            return false;
        }
        return tio->getReplayGain().hasRatio();
    }
    // not enabled, pretend we have already a stored value.
    return true;
}

#ifdef FLXXX3
// static
mixxx::ReplayGain ReplayGainSettings::fromDrop(double dropLufs, double peak) {
    mixxx::ReplayGain replayGain;
    replayGain.setRatio(db2ratio(-18.0 - (dropLufs - kDropAboveAverageDb)));
    if (peak > 0.0) {
        replayGain.setPeak(static_cast<CSAMPLE>(peak));
    }
    return replayGain;
}
#endif

// static
double ReplayGainSettings::deckRatio(const mixxx::ReplayGain& replayGain) {
    if (!replayGain.hasRatio()) {
        return 0.0;
    }
#ifdef FLXXX3
    // ReplayGain 2.0 brings a track to -18 LUFS. Up to v0.1.1 a track played 6 dB below
    // its own level, a club track (about -8 LUFS) so at about -14 LUFS: AUTO GAIN brings
    // every track there, so the trims and meters stay where they were.
    constexpr double kTargetAboveReplayGainDb = 4.0; // -18 + 4 = -14 LUFS
    double ratio = replayGain.getRatio() * db2ratio(kTargetAboveReplayGainDb);
    // A quiet track with high peaks is lifted up to 3 dB above full scale of its loudest
    // sample, the limiter of the master takes these peaks (as in the music player).
    constexpr double kOverPeakDb = 3.0;
    const CSAMPLE peak = replayGain.getPeak();
    if (replayGain.hasPeak() && peak > 0.01f) {
        ratio = std::min(ratio, db2ratio(kOverPeakDb) / peak);
    }
    return ratio;
#else
    return replayGain.getRatio();
#endif
}
