#include "analyzer/analyzerebur128.h"

#include <QtDebug>
#include <algorithm>
#include <cmath>

#include "analyzer/analyzertrack.h"
#include "analyzer/constants.h"
#include "track/track.h"
#include "util/math.h"
#include "util/timer.h"

namespace {
constexpr double kReplayGain2ReferenceLUFS = -18;
#ifdef FLXXX3
// The drop: the loudest 10 s in a row, looked for only where the bass is there. LUFS hardly count
// the bass, so a break full of mids and highs can be as loud as the drop. In 105 hard techno
// tracks the drops had at most 6 dB less bass than the strongest 10 s of the track, breaks 8 dB
// and more. (No condition on gaps: many drops have short pauses of the kick.)
constexpr size_t kHalfSecondsOfDrop = 20;
constexpr double kBassBelowStrongestDb = 6.0;
constexpr double kBassLowHz = 30.0;
constexpr double kBassHighHz = 120.0;
#endif
} // anonymous namespace

AnalyzerEbur128::AnalyzerEbur128(UserSettingsPointer pConfig)
        : m_rgSettings(pConfig),
          m_pState(nullptr) {
}

AnalyzerEbur128::~AnalyzerEbur128() {
    cleanup(); // ...to prevent memory leaks
}

bool AnalyzerEbur128::initialize(
        const AnalyzerTrack& track,
        mixxx::audio::SampleRate sampleRate,
        mixxx::audio::ChannelCount channelCount,
        SINT frameLength) {
    if (track.getOptions().storedOnly ||
            m_rgSettings.isAnalyzerDisabled(2, track.getTrack()) || frameLength <= 0) {
        qDebug() << "Skipping AnalyzerEbur128";
        return false;
    }
    DEBUG_ASSERT(m_pState == nullptr);
    m_pState = ebur128_init(
            channelCount,
            sampleRate,
#ifdef FLXXX3
            // FLXXX3: also the loudest sample, so that AUTO GAIN never makes a track clip.
            // MODE_S: half seconds can be read, for the loudness of the drop.
            EBUR128_MODE_I | EBUR128_MODE_S | EBUR128_MODE_SAMPLE_PEAK);
    m_halfSeconds.clear();
    m_framesInHalfSecond = 0;
    m_bassSum = 0.0;
    m_bassLow.setup(sampleRate, kBassHighHz, false);
    m_bassHigh.setup(sampleRate, kBassLowHz, true);
#else
            EBUR128_MODE_I);
#endif
    return m_pState != nullptr;
}

void AnalyzerEbur128::cleanup() {
    if (m_pState) {
        ebur128_destroy(&m_pState);
        // ebur128_destroy clears the pointer but let's not rely on that.
        m_pState = nullptr;
    }
}

bool AnalyzerEbur128::processSamples(const CSAMPLE* pIn, SINT count) {
    VERIFY_OR_DEBUG_ASSERT(m_pState) {
        return false;
    }
    ScopedTimer t(QStringLiteral("AnalyzerEbur128::processSamples()"));
    size_t frames = count / m_pState->channels;
#ifdef FLXXX3
    const size_t halfSecond = m_pState->samplerate / 2;
    while (frames > 0) {
        const size_t part = std::min(frames, halfSecond - m_framesInHalfSecond);
        const int error = ebur128_add_frames_float(m_pState, pIn, part);
        VERIFY_OR_DEBUG_ASSERT(error == EBUR128_SUCCESS) {
            qWarning() << "AnalyzerEbur128::processSamples() failed with" << error;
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
#else
    int e = ebur128_add_frames_float(m_pState, pIn, frames);
    VERIFY_OR_DEBUG_ASSERT(e == EBUR128_SUCCESS) {
        qWarning() << "AnalyzerEbur128::processSamples() failed with" << e;
        return false;
    }
    return true;
#endif
}

#ifdef FLXXX3
void AnalyzerEbur128::BassFilter::setup(double sampleRate, double hz, bool highPass) {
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

void AnalyzerEbur128::addBass(const CSAMPLE* pIn, size_t frames) {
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

bool AnalyzerEbur128::loudnessOfDrop(double* pLufs, double* pSeconds) const {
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
#endif

void AnalyzerEbur128::storeResults(TrackPointer pTrack) {
    VERIFY_OR_DEBUG_ASSERT(m_pState) {
        return;
    }
    double averageLufs;
    int e = ebur128_loudness_global(m_pState, &averageLufs);
    VERIFY_OR_DEBUG_ASSERT(e == EBUR128_SUCCESS) {
        qWarning() << "AnalyzerEbur128::storeResults() failed with" << e;
        return;
    }
    if (averageLufs == -HUGE_VAL ||
            averageLufs == HUGE_VAL ||
            // This catches 0 and abnormal values inf and -inf (that may have
            // slipped through in libebur128 for some reason.
            !util_isnormal(averageLufs)) {
        qWarning() << "AnalyzerEbur128::storeResults() averageLufs invalid:"
                   << averageLufs;
        return;
    }

#ifdef FLXXX3
    double dropLufs = 0.0;
    double dropSeconds = 0.0;
    if (loudnessOfDrop(&dropLufs, &dropSeconds)) {
        qWarning().noquote() << "FLXXX3 loudness: whole track"
                             << QString::number(averageLufs, 'f', 1) << "LUFS, drop"
                             << QString::number(dropLufs, 'f', 1) << "LUFS from"
                             << QString::number(dropSeconds, 'f', 1) << "s |"
                             << pTrack->getInfo();
        averageLufs = dropLufs - ReplayGainSettings::kDropAboveAverageDb;
    }
#endif
    const double fReplayGain2 = kReplayGain2ReferenceLUFS - averageLufs;
    mixxx::ReplayGain replayGain(pTrack->getReplayGain());
    replayGain.setRatio(db2ratio(fReplayGain2));
#ifdef FLXXX3
    double peak = 0.0;
    for (unsigned int channel = 0; channel < m_pState->channels; ++channel) {
        double channelPeak = 0.0;
        if (ebur128_sample_peak(m_pState, channel, &channelPeak) == EBUR128_SUCCESS) {
            peak = std::max(peak, channelPeak);
        }
    }
    if (peak > 0.0) {
        replayGain.setPeak(static_cast<CSAMPLE>(peak));
    }
#endif
    pTrack->setReplayGain(replayGain);
    qDebug() << "ReplayGain 2.0 (libebur128) result is" << fReplayGain2
             << "dB for" << pTrack->getFileInfo();
}
