#pragma once

#include <ebur128.h>

#include <vector>

#include "analyzer/analyzer.h"
#include "preferences/replaygainsettings.h"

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
#ifdef FLXXX3
    /// Mean energies of half a second: loudness (K-weighted, as in EBU R128) and bass (30-120 Hz).
    struct HalfSecond {
        double loudness = 0.0;
        double bass = 0.0;
    };
    struct BassFilter {
        void setup(double sampleRate, double hz, bool highPass);
        double process(double x) {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b0 * x - a2 * y;
            return y;
        }
        double b0 = 0.0, b1 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
    };
    void addBass(const CSAMPLE* pIn, size_t frames);
    /// Loudness of the loudest drop in LUFS and where it starts; false for silence.
    bool loudnessOfDrop(double* pLufs, double* pSeconds) const;
#endif

    ReplayGainSettings m_rgSettings;
    ebur128_state* m_pState;
#ifdef FLXXX3
    std::vector<HalfSecond> m_halfSeconds;
    size_t m_framesInHalfSecond = 0;
    double m_bassSum = 0.0;
    BassFilter m_bassLow;
    BassFilter m_bassHigh;
#endif
};
