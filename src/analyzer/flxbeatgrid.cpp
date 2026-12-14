#include "analyzer/flxbeatgrid.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kPowerFloor = 1e-6; // -60 dB
constexpr double kFloorDb = -60.0;
/// The attack is a rise within this time.
constexpr int kRiseMs = 6;
/// The attack is searched this far around the detected beat.
constexpr int kSearchMs = 30;
/// The steepest rise comes this much after the place where a grid is set by hand
/// (measured on grids corrected by hand).
constexpr double kAttackDelayMs = 3.6;
/// A round tempo may differ this much from the detected one (160.33 -> 160).
constexpr double kMaxTempoDifference = 0.004;
constexpr double kRoundTempoBonus = 1.05;
constexpr int kHalfBeatsPerBar = 8;
constexpr int kMinBeats = 32;

using SearchProfile = std::array<double, 2 * kSearchMs + 1>;

/// Mean of the attacks around all beats, for each distance from the beat.
SearchProfile foldAttacks(
        const std::vector<double>& attacks, double beatMs, double firstBeatMs) {
    SearchProfile profile{};
    const long size = static_cast<long>(attacks.size());
    const int beats = std::max(1, static_cast<int>((size - beatMs) / beatMs));
    for (int offset = -kSearchMs; offset <= kSearchMs; ++offset) {
        double sum = 0.0;
        for (int beat = 0; beat < beats; ++beat) {
            const long index = std::lround(firstBeatMs + beat * beatMs + offset);
            sum += attacks[std::clamp(index, 0L, size - 1)];
        }
        profile[offset + kSearchMs] = sum / beats;
    }
    return profile;
}

double maximum(const SearchProfile& profile) {
    return *std::max_element(profile.begin(), profile.end());
}

/// Attacks near the detected beat count more than others.
void weightCentre(SearchProfile* pProfile) {
    constexpr double kWidthMs = 14.0;
    for (int offset = -kSearchMs; offset <= kSearchMs; ++offset) {
        const double x = offset / kWidthMs;
        (*pProfile)[offset + kSearchMs] *= std::exp(-0.5 * x * x);
    }
}

} // namespace

double FlxBeatGrid::Biquad::process(double in) {
    const double out = b0 * in + z1;
    z1 = b1 * in - a1 * out + z2;
    z2 = b2 * in - a2 * out;
    return out;
}

// static
FlxBeatGrid::Biquad FlxBeatGrid::lowpass(double frequency, double sampleRate) {
    const double w = 2.0 * kPi * frequency / sampleRate;
    const double alpha = std::sin(w) / std::sqrt(2.0);
    const double a0 = 1.0 + alpha;
    const double b = (1.0 - std::cos(w)) / 2.0 / a0;
    return {b, 2.0 * b, b, -2.0 * std::cos(w) / a0, (1.0 - alpha) / a0};
}

// static
FlxBeatGrid::Biquad FlxBeatGrid::highpass(double frequency, double sampleRate) {
    const double w = 2.0 * kPi * frequency / sampleRate;
    const double alpha = std::sin(w) / std::sqrt(2.0);
    const double a0 = 1.0 + alpha;
    const double b = (1.0 + std::cos(w)) / 2.0 / a0;
    return {b, -2.0 * b, b, -2.0 * std::cos(w) / a0, (1.0 - alpha) / a0};
}

FlxBeatGrid::FlxBeatGrid(double sampleRate)
        : m_sampleRate(sampleRate),
          m_filters{lowpass(150.0, sampleRate),
                  highpass(150.0, sampleRate),
                  lowpass(2000.0, sampleRate),
                  highpass(2000.0, sampleRate)},
          m_blockEnd(static_cast<long>(sampleRate / 1000.0)) {
}

void FlxBeatGrid::processStereo(const float* pIn, long frames) {
    for (long i = 0; i < frames; ++i) {
        const double in = (pIn[2 * i] + pIn[2 * i + 1]) * 0.5;
        const double low = m_filters[0].process(in);
        const double mid = m_filters[2].process(m_filters[1].process(in));
        const double high = m_filters[3].process(in);
        m_sum[0] += low * low;
        m_sum[1] += mid * mid;
        m_sum[2] += high * high;
        if (++m_frame < m_blockEnd) {
            continue;
        }
        for (int band = 0; band < kBands; ++band) {
            m_power[band].push_back(m_sum[band] / (m_blockEnd - m_blockStart));
            m_sum[band] = 0.0;
        }
        m_blockStart = m_blockEnd;
        m_blockEnd = static_cast<long>((m_power[0].size() + 1) * m_sampleRate / 1000.0);
    }
}

FlxBeatGrid::Grid FlxBeatGrid::refine(const Grid& detected) const {
    const int size = static_cast<int>(m_power[0].size());
    if (!(detected.bpm > 0.0) || size < kMinBeats * 60000.0 / detected.bpm) {
        return detected;
    }

    // Attacks: the rise of the level in all bands together.
    std::vector<double> attacks(size, 0.0);
    for (const auto& power : m_power) {
        std::vector<double> level(size);
        for (int i = 0; i < size; ++i) {
            level[i] = 10.0 * std::log10(power[i] + kPowerFloor);
        }
        for (int i = kRiseMs; i < size; ++i) {
            attacks[i] += std::max(0.0, level[i] - level[i - kRiseMs]);
        }
    }

    // Tempo: the detected one or a round one close to it, whichever gives the sharper
    // attacks. The detected beat in the middle of the track stays where it is.
    const double detectedBeatMs = 60000.0 / detected.bpm;
    const double detectedFirstMs = detected.firstBeat * 1000.0 / m_sampleRate;
    const double middleMs = detectedFirstMs +
            std::round((size / 2.0 - detectedFirstMs) / detectedBeatMs) * detectedBeatMs;
    double bpm = detected.bpm;
    double firstMs = detectedFirstMs;
    double bestSharpness = -1.0;
    for (const double candidate : {detected.bpm,
                 std::round(detected.bpm),
                 std::round(detected.bpm * 2.0) / 2.0}) {
        if (candidate <= 0.0 ||
                std::abs(candidate - detected.bpm) > kMaxTempoDifference * detected.bpm) {
            continue;
        }
        const double beatMs = 60000.0 / candidate;
        const double first = std::fmod(middleMs, beatMs);
        double sharpness = std::max(maximum(foldAttacks(attacks, beatMs, first)),
                maximum(foldAttacks(attacks, beatMs, first + beatMs / 2.0)));
        if (candidate == std::round(candidate) && candidate != detected.bpm) {
            sharpness *= kRoundTempoBonus;
        }
        if (sharpness > bestSharpness) {
            bestSharpness = sharpness;
            bpm = candidate;
            firstMs = first;
        }
    }
    if (bestSharpness <= 0.0) {
        return detected; // silence
    }
    const double beatMs = 60000.0 / bpm;
    const double halfMs = beatMs / 2.0;

    if (bpm != detected.bpm) {
        // With the wrong tempo the detected beats drifted, so any place within the beat
        // is possible: the strongest attack counts.
        double bestAttack = -1.0;
        double bestMs = firstMs;
        for (double centre = firstMs; centre < firstMs + beatMs; centre += kSearchMs) {
            const SearchProfile profile = foldAttacks(attacks, beatMs, centre);
            const auto strongest = std::max_element(profile.begin(), profile.end());
            if (*strongest > bestAttack) {
                bestAttack = *strongest;
                bestMs = centre + static_cast<int>(strongest - profile.begin()) - kSearchMs;
            }
        }
        firstMs = std::fmod(bestMs, beatMs);
    }

    // Level of each band in each half beat.
    const int firstHalf = static_cast<int>(std::floor(firstMs / halfMs));
    const double startMs = firstMs - firstHalf * halfMs;
    const int halves = static_cast<int>((size - startMs) / halfMs);
    std::array<std::vector<double>, kBands> levels;
    for (int band = 0; band < kBands; ++band) {
        levels[band].resize(halves);
        for (int i = 0; i < halves; ++i) {
            const int begin = std::clamp(
                    static_cast<int>(std::lround(startMs + i * halfMs)), 0, size - 1);
            const int end = std::clamp(
                    static_cast<int>(std::lround(startMs + (i + 1) * halfMs)), begin + 1, size);
            double sum = 0.0;
            for (int ms = begin; ms < end; ++ms) {
                sum += m_power[band][ms];
            }
            levels[band][i] = 10.0 * std::log10(sum / (end - begin) + kPowerFloor);
        }
    }

    // Bar position: where the arrangement changes. Compared are the 1, 2 and 4 bars
    // before and after each half beat, even and odd half beats separately (kick and
    // offbeat). Before the start and after the end there is silence.
    std::array<double, kHalfBeatsPerBar> score{};
    for (const int window : {8, 16, 32}) {
        const auto level = [&](int band, int half) {
            return half < 0 || half >= halves ? kFloorDb : levels[band][half];
        };
        std::vector<double> change(halves + 1);
        for (int half = 0; half <= halves; ++half) {
            double sum = 0.0;
            for (int band = 0; band < kBands; ++band) {
                for (int parity = 0; parity < 2; ++parity) {
                    double difference = 0.0;
                    for (int i = parity; i < window; i += 2) {
                        difference += level(band, half + i) - level(band, half - window + i);
                    }
                    sum += std::abs(difference) / (window / 2);
                }
            }
            change[half] = std::min(sum, 60.0);
        }
        std::array<double, kHalfBeatsPerBar> positions{};
        double total = 0.0;
        for (int half = 0; half <= halves; ++half) {
            const auto begin = change.begin() + std::max(0, half - window);
            const auto end = change.begin() + std::min(halves, half + window) + 1;
            if (change[half] < *std::max_element(begin, end)) {
                continue;
            }
            const int position = ((half - firstHalf) % kHalfBeatsPerBar + kHalfBeatsPerBar) %
                    kHalfBeatsPerBar;
            positions[position] += change[half] * change[half];
            total += change[half] * change[half];
        }
        for (int i = 0; i < kHalfBeatsPerBar; ++i) {
            score[i] += std::log((total > 0.0 ? positions[i] / total : 0.0) + 0.03);
        }
    }

    // The beat has the stronger attack than the offbeat.
    std::array<SearchProfile, 2> profiles{foldAttacks(attacks, beatMs, firstMs),
            foldAttacks(attacks, beatMs, firstMs + halfMs)};
    for (auto& profile : profiles) {
        weightCentre(&profile);
    }
    const double onBeat = std::clamp(
            std::log((maximum(profiles[0]) + 0.1) / (maximum(profiles[1]) + 0.1)), -1.0, 1.0);
    for (int i = 0; i < kHalfBeatsPerBar; ++i) {
        score[i] += i % 2 == 0 ? onBeat : -onBeat;
    }
    const int position = static_cast<int>(
            std::max_element(score.begin(), score.end()) - score.begin());

    const SearchProfile& profile = profiles[position % 2];
    const int attackMs = static_cast<int>(
                                 std::max_element(profile.begin(), profile.end()) -
                                 profile.begin()) -
            kSearchMs;

    // The first "1" of the track. A track that starts with it may have it a few
    // milliseconds before its first sample.
    const double barMs = 4.0 * beatMs;
    double downbeatMs = std::fmod(
            firstMs + position * halfMs + attackMs - kAttackDelayMs, barMs);
    if (downbeatMs < 0.0) {
        downbeatMs += barMs;
    }
    if (downbeatMs > barMs - kSearchMs) {
        downbeatMs -= barMs;
    }
    return {bpm, downbeatMs * m_sampleRate / 1000.0};
}
