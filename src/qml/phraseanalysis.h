#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// FLXXX3: the phrases of a track (where the intro ends, where the outro starts), read from the
// audio along the beat grid. The ground for AUTOMIX in the PREPARATION mode and for anything
// else that wants to know the build of a track.
//
// The audio is read once (in the background): per bar the loudness of the low (kick, bass), the
// mid and the high band. Hard techno: the outro is the end where the mids and highs (lead,
// hats, claps) drop away; the intro the start before they come in. Phrases are whole 8-bar
// blocks, so intro and outro are 8, 16, 24 or 32 bars long.

#include <QString>
#include <QVariantMap>
#include <vector>

namespace mixxx {
namespace qml {

struct PhraseInput {
    QString path;
    // Beat positions in seconds (the first one is taken as a downbeat).
    std::vector<double> beats;
};

/// Reads the file and finds the phrases. Runs in any thread (opens its own audio source).
/// Result (empty on failure):
///   bars        number of whole bars
///   barStart    [seconds] start of each bar (and one more: the end of the last bar)
///   energy      [0..] mids + highs of each bar (1 = typical for the track)
///   low         [0..] low band of each bar (1 = typical)
///   introBars   bars of the intro (from bar 0)
///   outroStart  first bar of the outro
///   endBar      bar after the last bar with music
///   outroBars   endBar - outroStart
///   sure        how clear the outro is (0..1)
QVariantMap analyzePhrases(const PhraseInput& input);

} // namespace qml
} // namespace mixxx
