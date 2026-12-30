#pragma once

#include <ebur128.h>

#include <cstddef>
#include <vector>

#include "util/types.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

/// FLXXX3: how loud a track is, for AUTO GAIN (AnalyzerEbur128) and for "Normalize" on the
/// computer (FlxLevel): the same rule for both.
///
/// What counts is the loudest drop, not the average of the whole track (a long break lowers the
/// average). The drop: the loudest 10 s in a row, looked for only where the bass is there. LUFS
/// hardly count the bass, so a break full of mids and highs can be as loud as the drop. In 105
/// hard techno tracks the drops had at most 6 dB less bass than the strongest 10 s of the track,
/// breaks 8 dB and more. (No condition on gaps: many drops have short pauses of the kick.)
class FlxDropMeter {
  public:
    struct Result {
        bool ok = false;            // false: silence or nothing read
        double averageLufs = 0.0;   // EBU R128, whole track
        double dropLufs = 0.0;      // the loudest drop
        double dropSeconds = 0.0;   // where it starts
        double peak = 0.0;          // loudest sample, 1.0 = full scale
    };

    FlxDropMeter(double sampleRate, unsigned int channels);
    ~FlxDropMeter();
    FlxDropMeter(const FlxDropMeter&) = delete;
    FlxDropMeter& operator=(const FlxDropMeter&) = delete;

    bool isValid() const {
        return m_pState != nullptr;
    }
    /// Interleaved samples.
    bool add(const CSAMPLE* pIn, size_t frames);
    Result result() const;

  private:
    /// Mean energies of half a second: loudness (K-weighted, as in EBU R128), bass (30-120 Hz).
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
    bool findDrop(double* pLufs, double* pSeconds) const;

    ebur128_state* m_pState;
    std::vector<HalfSecond> m_halfSeconds;
    size_t m_framesInHalfSecond = 0;
    double m_bassSum = 0.0;
    BassFilter m_bassLow;
    BassFilter m_bassHigh;
};
