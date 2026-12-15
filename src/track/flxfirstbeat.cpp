#include "track/flxfirstbeat.h"

#include <algorithm>

#include "engine/engine.h"
#include "track/beats.h"
#include "track/track.h"
#include "waveform/waveform.h"

namespace mixxx {

audio::FramePos flxFirstBeat(const Track& track) {
    // A first beat a few ms before the start of the track counts as the start (the grid of
    // rekordbox is rounded to milliseconds).
    constexpr double kToleranceFrames = -3000.0;
    constexpr int kBeatsPerBar = 4;
    // Of the loudest place in the following bar (-14 dB).
    constexpr double kAudibleRatio = 0.2;
    // The attack of the next beat can begin a little before its line.
    constexpr double kBeatPart = 0.85;

    const BeatsPointer pBeats = track.getBeats();
    if (!pBeats) {
        return audio::kInvalidFramePos;
    }
    const auto first = pBeats->findNextBeat(audio::FramePos(kToleranceFrames));
    if (!first.isValid()) {
        return audio::kInvalidFramePos;
    }
    const ConstWaveformPointer pWaveform = track.getWaveform();
    if (!pWaveform || pWaveform->getAudioVisualRatio() <= 0.0) {
        return first;
    }
    auto it = pBeats->iteratorFrom(audio::FramePos(kToleranceFrames));
    const int firstIndex = it - pBeats->cbegin();
    const int beatsBeforeBar = (kBeatsPerBar - firstIndex % kBeatsPerBar) % kBeatsPerBar;
    if (beatsBeforeBar == 0) {
        return first;
    }
    const double ratio = pWaveform->getAudioVisualRatio() / kEngineChannelOutputCount;
    const auto loudest = [&](double from, double to) {
        const int begin = std::max(0, static_cast<int>(from / ratio));
        const int end = std::min(static_cast<int>(to / ratio), pWaveform->getDataSize());
        int value = 0;
        for (int i = begin; i < end; ++i) {
            value = std::max({value,
                    static_cast<int>(pWaveform->getLow(i)),
                    static_cast<int>(pWaveform->getMid(i)),
                    static_cast<int>(pWaveform->getHigh(i))});
        }
        return value;
    };
    const double barStart = (*(it + beatsBeforeBar)).value();
    const double barEnd = (*(it + beatsBeforeBar + kBeatsPerBar)).value();
    if (pWaveform->getCompletion() <
            std::min(static_cast<int>(barEnd / ratio), pWaveform->getDataSize())) {
        return first; // not analysed yet
    }
    const double audible = kAudibleRatio * loudest(barStart, barEnd);
    for (int i = 0; i < beatsBeforeBar; ++i, ++it) {
        const double begin = (*it).value();
        const double end = (*(it + 1)).value();
        if (loudest(begin, begin + (end - begin) * kBeatPart) > audible) {
            break;
        }
    }
    return *it;
}

} // namespace mixxx
