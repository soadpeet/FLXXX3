#pragma once

#include "audio/frame.h"

class Track;

namespace mixxx {

/// FLXXX3: the beat a track starts on (waits there after loading, CUE, jump back, first line
/// drawn). That is the first beat of the grid inside the track; but many files have a little
/// silence (or faint noise) before the music, and a constant tempo grid goes on into it. A beat
/// before the first bar line only counts if it can be heard, compared with the bar that
/// follows. A real upbeat keeps its beats.
///
/// Needs the waveform for that: without one (not loaded or not analysed yet) it is the first
/// beat of the grid. Invalid without a beat grid.
audio::FramePos flxFirstBeat(const Track& track);

} // namespace mixxx
