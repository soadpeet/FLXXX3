#pragma once

#include <array>
#include <vector>

/// FLXXX3: refines the constant beat grid of the beat detector.
///
/// The detector finds the tempo well, but its beats have a resolution of 12 ms,
/// sometimes sit on the offbeat, and it knows nothing about bars. From the loudness
/// in three bands (one value per millisecond) this class finds
///  - the exact tempo (158.05 -> 158, if that fits the attacks better),
///  - the attack of the kick, to which the beats are aligned,
///  - the first beat of the bar: arrangements change at the start of a bar.
///
/// Plain C++ without Qt, so that it can be measured against hand-made grids
/// outside of the app.
class FlxBeatGrid {
  public:
    struct Grid {
        double bpm;
        double firstBeat; // frames, a "1"
    };

    explicit FlxBeatGrid(double sampleRate);

    void processStereo(const float* pIn, long frames);
    /// Returns the grid unchanged if the track is too short or silent.
    Grid refine(const Grid& detected) const;

  private:
    static constexpr int kBands = 3;

    struct Biquad {
        double b0, b1, b2, a1, a2;
        double z1 = 0.0;
        double z2 = 0.0;
        double process(double in);
    };
    static Biquad lowpass(double frequency, double sampleRate);
    static Biquad highpass(double frequency, double sampleRate);

    double m_sampleRate;
    std::array<Biquad, 4> m_filters;
    std::array<double, kBands> m_sum{};
    long m_frame = 0;
    long m_blockStart = 0;
    long m_blockEnd;
    /// Mean power per millisecond.
    std::array<std::vector<double>, kBands> m_power;
};
