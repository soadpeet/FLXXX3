#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

// FLXXX3: the own waveform analysis gives the same three bands as Rekordbox (PWV7).
//
// Found 2026-12-13 by comparing the sound of tracks with their PWV7 data: the mono mix, per
// band a filter, the peak of each column (150 per second), and a level that falls off slowly
// after a hit (a fixed factor per column). The tables turn the level into the value of
// Rekordbox (50 tracks; mean error on 20 other tracks: 1.4 low, 4.1 mid, 3.0 high of about 100).
namespace rekordbox3band {
// kLevel...[v]: smallest level that gives the value v
inline constexpr std::array<float, 128> kLevelLow = {
        0.f, 0.010567f, 0.019715f, 0.029429f, 0.039316f, 0.049209f, 0.059133f, 0.069108f,
        0.07869f, 0.088307f, 0.097651f, 0.10758f, 0.11695f, 0.12659f, 0.13627f, 0.14589f,
        0.15554f, 0.16496f, 0.17432f, 0.18358f, 0.19266f, 0.20171f, 0.21079f, 0.21994f,
        0.22931f, 0.2384f, 0.24742f, 0.25662f, 0.26588f, 0.27556f, 0.28513f, 0.29536f,
        0.30545f, 0.31551f, 0.3256f, 0.33563f, 0.34562f, 0.35513f, 0.36393f, 0.37249f,
        0.38019f, 0.38813f, 0.3963f, 0.40469f, 0.41299f, 0.42158f, 0.43027f, 0.43888f,
        0.44823f, 0.45808f, 0.46913f, 0.4803f, 0.49107f, 0.50096f, 0.51089f, 0.52073f,
        0.53013f, 0.53984f, 0.54893f, 0.55864f, 0.56789f, 0.57786f, 0.58819f, 0.59768f,
        0.60863f, 0.61993f, 0.63109f, 0.64113f, 0.65127f, 0.66076f, 0.67114f, 0.68164f,
        0.6924f, 0.70299f, 0.71292f, 0.72307f, 0.73349f, 0.7434f, 0.7539f, 0.7639f,
        0.77396f, 0.78395f, 0.79428f, 0.80474f, 0.81513f, 0.82561f, 0.83591f, 0.8461f,
        0.85635f, 0.86653f, 0.8764f, 0.88602f, 0.89651f, 0.9069f, 0.91731f, 0.92802f,
        0.93869f, 0.94884f, 0.95885f, 0.97034f, 0.98138f, 0.99283f, 1.0069f, 1.0186f,
        1.0305f, 1.0426f, 1.0547f, 1.067f, 1.0795f, 1.0921f, 1.1049f, 1.1178f,
        1.1308f, 1.144f, 1.1574f, 1.1709f, 1.1846f, 1.1984f, 1.2124f, 1.2265f,
        1.2409f, 1.2554f, 1.27f, 1.2848f, 1.2998f, 1.315f, 1.3304f, 1.3459f,
};
inline constexpr std::array<float, 128> kLevelMid = {
        0.f, 0.0075027f, 0.014017f, 0.021028f, 0.027814f, 0.034321f, 0.040324f, 0.046203f,
        0.052781f, 0.059795f, 0.067518f, 0.074323f, 0.080692f, 0.086615f, 0.092496f, 0.09827f,
        0.10447f, 0.11042f, 0.11661f, 0.12307f, 0.12959f, 0.13635f, 0.14281f, 0.14937f,
        0.15597f, 0.16271f, 0.16948f, 0.17628f, 0.18315f, 0.19024f, 0.19742f, 0.20473f,
        0.21219f, 0.21968f, 0.22736f, 0.23521f, 0.24317f, 0.25113f, 0.25929f, 0.26715f,
        0.27508f, 0.28285f, 0.29082f, 0.29881f, 0.30645f, 0.31439f, 0.32234f, 0.33043f,
        0.33861f, 0.34675f, 0.35509f, 0.36336f, 0.37171f, 0.37996f, 0.38835f, 0.39672f,
        0.40484f, 0.41313f, 0.4215f, 0.42965f, 0.43767f, 0.44563f, 0.45388f, 0.46205f,
        0.47013f, 0.47803f, 0.48613f, 0.49429f, 0.50213f, 0.51006f, 0.51776f, 0.526f,
        0.5344f, 0.54209f, 0.55031f, 0.55837f, 0.56647f, 0.57458f, 0.58318f, 0.59135f,
        0.59989f, 0.60874f, 0.61841f, 0.62833f, 0.63814f, 0.64829f, 0.65874f, 0.67013f,
        0.68178f, 0.69422f, 0.70546f, 0.71757f, 0.73031f, 0.7448f, 0.75565f, 0.76702f,
        0.77904f, 0.79409f, 0.80827f, 0.8206f, 0.8373f, 0.8531f, 0.86928f, 0.88327f,
        0.895f, 0.90645f, 0.91809f, 0.92987f, 0.9418f, 0.95112f, 0.95801f, 0.96853f,
        0.97746f, 0.98833f, 0.99346f, 1.002f, 1.0082f, 1.0155f, 1.0244f, 1.032f,
        1.0436f, 1.0723f, 1.0833f, 1.0944f, 1.1056f, 1.1169f, 1.1283f, 1.1399f,
};
inline constexpr std::array<float, 128> kLevelHigh = {
        0.f, 0.055681f, 0.077749f, 0.094795f, 0.10934f, 0.12153f, 0.13272f, 0.14312f,
        0.15272f, 0.16162f, 0.17016f, 0.17854f, 0.18672f, 0.19461f, 0.20234f, 0.20964f,
        0.21686f, 0.22383f, 0.2306f, 0.2372f, 0.24368f, 0.24999f, 0.25622f, 0.26233f,
        0.26839f, 0.27456f, 0.28058f, 0.28648f, 0.29237f, 0.29801f, 0.30376f, 0.30929f,
        0.31499f, 0.32062f, 0.32621f, 0.33161f, 0.33705f, 0.34232f, 0.34761f, 0.35289f,
        0.35817f, 0.36341f, 0.36867f, 0.37392f, 0.37907f, 0.38427f, 0.38953f, 0.39446f,
        0.39962f, 0.40488f, 0.41008f, 0.41536f, 0.42039f, 0.42539f, 0.43065f, 0.43575f,
        0.4409f, 0.44568f, 0.45072f, 0.45599f, 0.46121f, 0.46663f, 0.47133f, 0.47608f,
        0.48107f, 0.48612f, 0.49156f, 0.49662f, 0.50138f, 0.5065f, 0.5115f, 0.5166f,
        0.52134f, 0.52654f, 0.53109f, 0.53599f, 0.54048f, 0.54581f, 0.55082f, 0.55597f,
        0.56094f, 0.56603f, 0.57151f, 0.57663f, 0.58209f, 0.58741f, 0.59282f, 0.59763f,
        0.60277f, 0.60829f, 0.61359f, 0.61893f, 0.62371f, 0.62923f, 0.63506f, 0.64165f,
        0.6479f, 0.65412f, 0.66133f, 0.66749f, 0.67393f, 0.6811f, 0.68926f, 0.69816f,
        0.70564f, 0.71315f, 0.72122f, 0.73005f, 0.73955f, 0.74706f, 0.75474f, 0.7676f,
        0.78005f, 0.79292f, 0.80786f, 0.82469f, 0.84469f, 0.86982f, 0.88304f, 0.89612f,
        0.90797f, 0.91815f, 0.9372f, 0.95176f, 0.96604f, 0.9885f, 1.0007f, 1.0193f,
};

/// Second order Butterworth low or high pass.
class Filter {
  public:
    Filter(bool highPass, double frequency, double sampleRate) {
        const double w = std::tan(std::numbers::pi * std::min(frequency / sampleRate, 0.49));
        const double norm = 1.0 / (1.0 + std::numbers::sqrt2 * w + w * w);
        m_b0 = (highPass ? 1.0 : w * w) * norm;
        m_b1 = (highPass ? -2.0 : 2.0) * m_b0;
        m_a1 = 2.0 * (w * w - 1.0) * norm;
        m_a2 = (1.0 - std::numbers::sqrt2 * w + w * w) * norm;
    }
    double process(double in) {
        const double out = m_b0 * in + m_z1;
        m_z1 = m_b1 * in - m_a1 * out + m_z2;
        m_z2 = m_b0 * in - m_a2 * out;
        return out;
    }

  private:
    double m_b0;
    double m_b1;
    double m_a1;
    double m_a2;
    double m_z1 = 0.0;
    double m_z2 = 0.0;
};

/// The three bands (low, mid, high) of one column.
using Column = std::array<std::uint8_t, 3>;

class Detector {
  public:
    static constexpr double kColumnsPerSecond = 150.0;

    explicit Detector(double sampleRate)
            : m_samplesPerColumn(sampleRate / kColumnsPerSecond),
              m_low(false, 300.0, sampleRate),
              m_midLow(false, 1200.0, sampleRate),
              m_midHigh(true, 300.0, sampleRate),
              m_highLow(false, 8000.0, sampleRate),
              m_highHigh(true, 3000.0, sampleRate) {
    }

    /// One mono sample. True: a column is ready (`*pColumn`).
    bool process(double sample, Column* pColumn) {
        const std::array<double, 3> bands{m_low.process(sample),
                m_midHigh.process(m_midLow.process(sample)),
                m_highHigh.process(m_highLow.process(sample))};
        for (std::size_t band = 0; band < 3; ++band) {
            m_peak[band] = std::max(m_peak[band], std::abs(bands[band]));
        }
        if (++m_samples < (m_columns + 1) * m_samplesPerColumn) {
            return false;
        }
        ++m_columns;
        constexpr std::array<double, 3> kRelease{0.96, 0.925, 0.89};
        const std::array<const std::array<float, 128>*, 3> levels{
                &kLevelLow, &kLevelMid, &kLevelHigh};
        for (std::size_t band = 0; band < 3; ++band) {
            m_level[band] = std::max(m_peak[band], m_level[band] * kRelease[band]);
            m_peak[band] = 0.0;
            const auto& table = *levels[band];
            (*pColumn)[band] = static_cast<std::uint8_t>(
                    std::upper_bound(table.begin() + 1,
                            table.end(),
                            static_cast<float>(m_level[band])) -
                    table.begin() - 1);
        }
        return true;
    }

  private:
    double m_samplesPerColumn;
    double m_samples = 0.0;
    double m_columns = 0.0;
    Filter m_low;
    Filter m_midLow;
    Filter m_midHigh;
    Filter m_highLow;
    Filter m_highHigh;
    std::array<double, 3> m_peak{};
    std::array<double, 3> m_level{};
};
} // namespace rekordbox3band
