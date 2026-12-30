#pragma once

#include <ebur128.h>

#include <memory>

#include "analyzer/analyzer.h"
#include "preferences/replaygainsettings.h"
#include "util/flxdropmeter.h"

class AnalyzerEbur128 : public Analyzer {
  public:
    AnalyzerEbur128(UserSettingsPointer pConfig);
    ~AnalyzerEbur128() override;

    static bool isEnabled(const ReplayGainSettings& rgSettings) {
        return rgSettings.isAnalyzerEnabled(2);
    }

    bool initialize(const AnalyzerTrack& track,
            mixxx::audio::SampleRate sampleRate,
            mixxx::audio::ChannelCount channelCount,
            SINT frameLength) override;
    bool processSamples(const CSAMPLE* pIn, SINT count) override;
    void storeResults(TrackPointer pTrack) override;
    void cleanup() override;

  private:
    ReplayGainSettings m_rgSettings;
    ebur128_state* m_pState;
#ifdef FLXXX3
    /// The loudest drop instead of the average of the whole track.
    std::unique_ptr<FlxDropMeter> m_pMeter;
    int m_channels = 2;
#endif
};
