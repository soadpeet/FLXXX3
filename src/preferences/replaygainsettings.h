#pragma once

#include "preferences/usersettings.h"
#include "track/replaygain.h"
#include "track/track_decl.h"

class ReplayGainSettings {
  public:
#ifdef FLXXX3
    /// AUTO GAIN measures the loudest drop of a track (FlxDropMeter), not the average of the
    /// whole track: a long break lowered the average, so the drop of such a track played up to
    /// 3 dB louder than others. The stored value stays comparable to an EBU R128 average: in 105
    /// hard techno tracks the loudest drop lies 1.9 dB above it (median).
    static constexpr double kDropAboveAverageDb = 1.9;
    /// The value to store for a drop of that loudness.
    static mixxx::ReplayGain fromDrop(double dropLufs, double peak);
#endif

    ReplayGainSettings(UserSettingsPointer pConfig);

    int getInitialReplayGainBoost() const;
    void setInitialReplayGainBoost(int value);
    int getInitialDefaultBoost() const;
    void setInitialDefaultBoost(int value);
    bool getReplayGainEnabled() const;
    void setReplayGainEnabled(bool value);
    bool getReplayGainAnalyzerEnabled() const;
    void setReplayGainAnalyzerEnabled(bool value);
    int getReplayGainAnalyzerVersion() const;
    void setReplayGainAnalyzerVersion(int value);
    bool getReplayGainReanalyze() const;
    void setReplayGainReanalyze(bool value);

    bool isAnalyzerEnabled(int version) const;
    bool isAnalyzerDisabled(int version, TrackPointer tio) const;

    // The gain factor a deck applies for the ReplayGain of its track (0 = no value).
    // FLXXX3 (AUTO GAIN): to -14 LUFS instead of the -18 LUFS of ReplayGain 2.0, but
    // never so loud that the loudest sample would clip.
    static double deckRatio(const mixxx::ReplayGain& replayGain);

  private:
    // Pointer to config object
    UserSettingsPointer m_pConfig;
};
