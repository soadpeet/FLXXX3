// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include "qml/phraseanalysis.h"

#include <QVariantList>
#include <algorithm>
#include <cmath>

#include "sources/soundsourceproxy.h"
#include "track/track.h"
#include "util/samplebuffer.h"

namespace mixxx {
namespace qml {

namespace {

// Band limits: below kLowHz the kick and the bass; above kHighHz hats, claps, the top of the
// leads.
constexpr double kLowHz = 150.0;
constexpr double kHighHz = 2500.0;
// A drop or a rise counts from this much (energy 1 = typical for the track).
constexpr double kClearStep = 0.2;
// Phrases have 8 bars.
constexpr int kPhrase = 8;

double median(std::vector<double> values) {
    values.erase(std::remove_if(values.begin(),
                         values.end(),
                         [](double v) { return !(v > 0); }),
            values.end());
    if (values.empty()) {
        return 0;
    }
    const auto middle = values.begin() + values.size() / 2;
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

double meanOf(const std::vector<double>& values, int from, int to) {
    from = std::max(from, 0);
    to = std::min(to, static_cast<int>(values.size()));
    if (to <= from) {
        return 0;
    }
    double sum = 0;
    for (int i = from; i < to; ++i) {
        sum += values[i];
    }
    return sum / (to - from);
}

} // namespace

QVariantMap analyzePhrases(const PhraseInput& input) {
    QVariantMap result;
    if (input.path.isEmpty() || input.beats.size() < 4 * kPhrase + 1) {
        return result;
    }
    TrackPointer pTrack = Track::newTemporary(input.path);
    mixxx::AudioSource::OpenParams params;
    params.setChannelCount(mixxx::audio::ChannelCount::stereo());
    mixxx::AudioSourcePointer pSource = SoundSourceProxy(pTrack).openAudioSource(params);
    if (!pSource) {
        return result;
    }
    const double sampleRate = pSource->getSignalInfo().getSampleRate().toDouble();
    const SINT channels = pSource->getSignalInfo().getChannelCount();
    const auto range = pSource->frameIndexRange();
    if (sampleRate <= 0 || channels <= 0 || range.empty()) {
        return result;
    }

    // Beat boundaries in frames of the source.
    const int beatCount = static_cast<int>(input.beats.size());
    std::vector<SINT> beatFrames(beatCount);
    for (int i = 0; i < beatCount; ++i) {
        beatFrames[i] = range.start() + static_cast<SINT>(std::llround(input.beats[i] * sampleRate));
    }
    const int bars = (beatCount - 1) / 4;
    if (bars < 2 * kPhrase) {
        return result;
    }
    std::vector<double> lowSum(bars, 0), midSum(bars, 0), highSum(bars, 0);
    std::vector<SINT> frames(bars, 0);

    // One-pole low passes.
    const double aLow = std::exp(-2.0 * M_PI * kLowHz / sampleRate);
    const double aHigh = std::exp(-2.0 * M_PI * kHighHz / sampleRate);
    double lpLow = 0;
    double lpHigh = 0;

    const SINT from = std::max(range.start(), beatFrames.front());
    const SINT to = std::min(range.end(), beatFrames[bars * 4]);
    const SINT chunk = 65536;
    mixxx::SampleBuffer buffer(chunk * channels);
    int bar = 0;
    SINT barEnd = beatFrames[4];
    for (SINT start = from; start < to; start += chunk) {
        const SINT length = std::min(chunk, to - start);
        const auto read = pSource->readSampleFrames(mixxx::WritableSampleFrames(
                mixxx::IndexRange::forward(start, length),
                mixxx::SampleBuffer::WritableSlice(buffer)));
        const SINT readFrames = read.frameIndexRange().length();
        if (readFrames <= 0) {
            break;
        }
        const CSAMPLE* pData = read.readableData();
        SINT frame = read.frameIndexRange().start();
        for (SINT i = 0; i < readFrames; ++i, ++frame) {
            while (bar < bars && frame >= barEnd) {
                ++bar;
                barEnd = bar < bars ? beatFrames[bar * 4 + 4] : to;
            }
            if (bar >= bars) {
                break;
            }
            double x = 0;
            for (SINT c = 0; c < channels; ++c) {
                x += pData[i * channels + c];
            }
            x /= static_cast<double>(channels);
            lpLow = (1 - aLow) * x + aLow * lpLow;
            lpHigh = (1 - aHigh) * x + aHigh * lpHigh;
            const double mid = lpHigh - lpLow;
            const double high = x - lpHigh;
            lowSum[bar] += lpLow * lpLow;
            midSum[bar] += mid * mid;
            highSum[bar] += high * high;
            ++frames[bar];
        }
    }

    std::vector<double> low(bars), mid(bars), high(bars);
    for (int i = 0; i < bars; ++i) {
        const double n = std::max<SINT>(frames[i], 1);
        low[i] = std::sqrt(lowSum[i] / n);
        mid[i] = std::sqrt(midSum[i] / n);
        high[i] = std::sqrt(highSum[i] / n);
    }
    const double medLow = median(low);
    const double medMid = median(mid);
    const double medHigh = median(high);
    if (!(medLow > 0) || !(medMid > 0) || !(medHigh > 0)) {
        return result;
    }
    std::vector<double> energy(bars), lowLevel(bars);
    for (int i = 0; i < bars; ++i) {
        energy[i] = 0.5 * (mid[i] / medMid + high[i] / medHigh);
        lowLevel[i] = low[i] / medLow;
    }

    // The music ends with the last bar that still has some sound.
    int endBar = bars;
    while (endBar > kPhrase && lowLevel[endBar - 1] < 0.15 && energy[endBar - 1] < 0.15) {
        --endBar;
    }

    // Outro: the 8-bar boundary near the end with the biggest drop of mids and highs.
    std::vector<int> candidates;
    for (int b = kPhrase; b < endBar; b += kPhrase) {
        if (endBar - b >= kPhrase - 2 && endBar - b <= 4 * kPhrase + 8) {
            candidates.push_back(b);
        }
    }
    for (int length = kPhrase; length <= 4 * kPhrase; length += kPhrase) {
        if (endBar - length >= kPhrase) {
            candidates.push_back(endBar - length);
        }
    }
    int outroStart = std::max(kPhrase, endBar - 2 * kPhrase);
    double bestDrop = 0;
    for (int b : candidates) {
        const double drop = meanOf(energy, b - kPhrase, b) -
                meanOf(energy, b, std::min(b + kPhrase, endBar));
        if (drop > bestDrop) {
            bestDrop = drop;
            outroStart = b;
        }
    }
    if (bestDrop < kClearStep) {
        outroStart = std::max(kPhrase, endBar - 2 * kPhrase);
    }

    // Intro: the 8-bar boundary near the start where mids and highs come in. No intro when the
    // track is full from the first bar on.
    int introBars = 2 * kPhrase;
    double bestRise = 0;
    for (int b = kPhrase; b <= 4 * kPhrase && b + kPhrase <= outroStart; b += kPhrase) {
        const double rise = meanOf(energy, b, b + kPhrase) - meanOf(energy, b - kPhrase, b);
        if (rise > bestRise) {
            bestRise = rise;
            introBars = b;
        }
    }
    if (bestRise < kClearStep) {
        introBars = meanOf(energy, 0, kPhrase) > 0.7 ? 0 : 2 * kPhrase;
    }

    QVariantList barStart, energyList, lowList;
    for (int i = 0; i <= bars; ++i) {
        barStart.append(input.beats[i * 4]);
    }
    for (int i = 0; i < bars; ++i) {
        energyList.append(std::round(energy[i] * 1000) / 1000);
        lowList.append(std::round(lowLevel[i] * 1000) / 1000);
    }
    result.insert(QStringLiteral("bars"), bars);
    result.insert(QStringLiteral("barStart"), barStart);
    result.insert(QStringLiteral("energy"), energyList);
    result.insert(QStringLiteral("low"), lowList);
    result.insert(QStringLiteral("introBars"), introBars);
    result.insert(QStringLiteral("outroStart"), outroStart);
    result.insert(QStringLiteral("endBar"), endBar);
    result.insert(QStringLiteral("outroBars"), endBar - outroStart);
    result.insert(QStringLiteral("sure"), std::clamp(bestDrop / (4 * kClearStep), 0.0, 1.0));
    return result;
}

} // namespace qml
} // namespace mixxx
