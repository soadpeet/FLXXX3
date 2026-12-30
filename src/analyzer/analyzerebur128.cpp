#include "analyzer/analyzerebur128.h"

#include <QtDebug>
#include <algorithm>

#include "analyzer/analyzertrack.h"
#include "analyzer/constants.h"
#include "track/track.h"
#include "util/math.h"
#include "util/timer.h"

namespace {
constexpr double kReplayGain2ReferenceLUFS = -18;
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
#ifdef FLXXX3
    m_channels = channelCount;
    m_pMeter = std::make_unique<FlxDropMeter>(sampleRate.toDouble(), channelCount);
    return m_pMeter->isValid();
#else
    DEBUG_ASSERT(m_pState == nullptr);
    m_pState = ebur128_init(
            channelCount,
            sampleRate,
            EBUR128_MODE_I);
    return m_pState != nullptr;
#endif
}

void AnalyzerEbur128::cleanup() {
#ifdef FLXXX3
    m_pMeter.reset();
#endif
    if (m_pState) {
        ebur128_destroy(&m_pState);
        // ebur128_destroy clears the pointer but let's not rely on that.
        m_pState = nullptr;
    }
}

bool AnalyzerEbur128::processSamples(const CSAMPLE* pIn, SINT count) {
#ifdef FLXXX3
    VERIFY_OR_DEBUG_ASSERT(m_pMeter) {
        return false;
    }
    if (!m_pMeter->add(pIn, count / m_channels)) {
        qWarning() << "AnalyzerEbur128::processSamples() failed";
        return false;
    }
    return true;
#else
    VERIFY_OR_DEBUG_ASSERT(m_pState) {
        return false;
    }
    ScopedTimer t(QStringLiteral("AnalyzerEbur128::processSamples()"));
    size_t frames = count / m_pState->channels;
    int e = ebur128_add_frames_float(m_pState, pIn, frames);
    VERIFY_OR_DEBUG_ASSERT(e == EBUR128_SUCCESS) {
        qWarning() << "AnalyzerEbur128::processSamples() failed with" << e;
        return false;
    }
    return true;
#endif
}

void AnalyzerEbur128::storeResults(TrackPointer pTrack) {
#ifdef FLXXX3
    VERIFY_OR_DEBUG_ASSERT(m_pMeter) {
        return;
    }
    const FlxDropMeter::Result result = m_pMeter->result();
    if (!result.ok) {
        qWarning() << "AnalyzerEbur128::storeResults() no loudness (silence?)";
        return;
    }
    qWarning().noquote() << "FLXXX3 loudness: whole track"
                         << QString::number(result.averageLufs, 'f', 1) << "LUFS, drop"
                         << QString::number(result.dropLufs, 'f', 1) << "LUFS from"
                         << QString::number(result.dropSeconds, 'f', 1) << "s |"
                         << pTrack->getInfo();
    // Also the loudest sample, so that AUTO GAIN never makes a track clip.
    pTrack->setReplayGain(ReplayGainSettings::fromDrop(result.dropLufs, result.peak));
#else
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

    const double fReplayGain2 = kReplayGain2ReferenceLUFS - averageLufs;
    mixxx::ReplayGain replayGain(pTrack->getReplayGain());
    replayGain.setRatio(db2ratio(fReplayGain2));
    pTrack->setReplayGain(replayGain);
    qDebug() << "ReplayGain 2.0 (libebur128) result is" << fReplayGain2
             << "dB for" << pTrack->getFileInfo();
#endif
}
