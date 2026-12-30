#include "util/flxdropmeter.h"

#include <QtDebug>
#include <algorithm>
#include <cmath>

#include "util/math.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace {
constexpr size_t kHalfSecondsOfDrop = 20;
constexpr double kBassBelowStrongestDb = 6.0;
constexpr double kBassLowHz = 30.0;
constexpr double kBassHighHz = 120.0;
} // namespace

FlxDropMeter::FlxDropMeter(double sampleRate, unsigned int channels)
        // MODE_S: half seconds can be read.
        : m_pState(ebur128_init(channels,
                  static_cast<unsigned long>(sampleRate),
                  EBUR128_MODE_I | EBUR128_MODE_S | EBUR128_MODE_SAMPLE_PEAK)) {
    m_bassLow.setup(sampleRate, kBassHighHz, false);
    m_bassHigh.setup(sampleRate, kBassLowHz, true);
}

FlxDropMeter::~FlxDropMeter() {
    if (m_pState) {
        ebur128_destroy(&m_pState);
    }
}

void FlxDropMeter::BassFilter::setup(double sampleRate, double hz, bool highPass) {
    // Butterworth, 12 dB per octave (Audio EQ Cookbook).
    const double w = 2.0 * M_PI * hz / sampleRate;
    const double alpha = std::sin(w) / std::sqrt(2.0);
    const double a0 = 1.0 + alpha;
    const double edge = highPass ? 1.0 + std::cos(w) : 1.0 - std::cos(w);
    b0 = edge / 2.0 / a0;
    b1 = (highPass ? -edge : edge) / a0;
    a1 = -2.0 * std::cos(w) / a0;
    a2 = (1.0 - alpha) / a0;
    z1 = 0.0;
    z2 = 0.0;
}

void FlxDropMeter::addBass(const CSAMPLE* pIn, size_t frames) {
    const size_t channels = m_pState->channels;
    for (size_t frame = 0; frame < frames; ++frame) {
        double mono = 0.0;
        for (size_t channel = 0; channel < channels; ++channel) {
            mono += *pIn++;
        }
        const double bass = m_bassHigh.process(m_bassLow.process(mono / channels));
        m_bassSum += bass * bass;
    }
}

bool FlxDropMeter::add(const CSAMPLE* pIn, size_t frames) {
    if (!m_pState) {
        return false;
    }
    const size_t halfSecond = m_pState->samplerate / 2;
    while (frames > 0) {
        const size_t part = std::min(frames, halfSecond - m_framesInHalfSecond);
        if (ebur128_add_frames_float(m_pState, pIn, part) != EBUR128_SUCCESS) {
            return false;
        }
        addBass(pIn, part);
        pIn += part * m_pState->channels;
        frames -= part;
        m_framesInHalfSecond += part;
        if (m_framesInHalfSecond == halfSecond) {
            m_framesInHalfSecond = 0;
            double lufs = -HUGE_VAL;
            if (ebur128_loudness_window(m_pState, 500, &lufs) != EBUR128_SUCCESS) {
                lufs = -HUGE_VAL;
            }
            m_halfSeconds.push_back({lufs == -HUGE_VAL ? 0.0 : std::pow(10.0, lufs / 10.0),
                    m_bassSum / halfSecond});
            m_bassSum = 0.0;
        }
    }
    return true;
}

bool FlxDropMeter::findDrop(double* pLufs, double* pSeconds) const {
    const size_t count = m_halfSeconds.size();
    // A very short track: all of it.
    const size_t length = std::min(count, kHalfSecondsOfDrop);
    if (length == 0) {
        return false;
    }
    std::vector<HalfSecond> windows;
    windows.reserve(count - length + 1);
    double strongestBass = 0.0;
    for (size_t start = 0; start + length <= count; ++start) {
        HalfSecond sum;
        for (size_t i = start; i < start + length; ++i) {
            sum.loudness += m_halfSeconds[i].loudness;
            sum.bass += m_halfSeconds[i].bass;
        }
        strongestBass = std::max(strongestBass, sum.bass);
        windows.push_back(sum);
    }
    const double enoughBass = strongestBass * std::pow(10.0, -kBassBelowStrongestDb / 10.0);
    double loudest = 0.0;
    size_t place = 0;
    for (size_t i = 0; i < windows.size(); ++i) {
        if (windows[i].bass >= enoughBass && windows[i].loudness > loudest) {
            loudest = windows[i].loudness;
            place = i;
        }
    }
    if (loudest <= 0.0) {
        return false;
    }
    *pLufs = 10.0 * std::log10(loudest / length);
    *pSeconds = place / 2.0;
    return true;
}
FlxDropMeter::Result FlxDropMeter::result() const {
    Result result;
    if (!m_pState) {
        return result;
    }
    double average = 0.0;
    if (ebur128_loudness_global(m_pState, &average) != EBUR128_SUCCESS ||
            average == -HUGE_VAL || average == HUGE_VAL ||
            // This catches 0 and abnormal values inf and -inf (that may have
            // slipped through in libebur128 for some reason.
            !util_isnormal(average)) {
        return result;
    }
    result.ok = true;
    result.averageLufs = average;
    result.dropLufs = average;
    findDrop(&result.dropLufs, &result.dropSeconds);
    for (unsigned int channel = 0; channel < m_pState->channels; ++channel) {
        double peak = 0.0;
        if (ebur128_sample_peak(m_pState, channel, &peak) == EBUR128_SUCCESS) {
            result.peak = std::max(result.peak, peak);
        }
    }
    return result;
}
