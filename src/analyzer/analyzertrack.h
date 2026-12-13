#pragma once

#include <optional>

#include "track/track_decl.h"

/// A scheduled not-null track with additional options for analysis.
class AnalyzerTrack {
  public:
    struct Options {
        /// If set, overrides whether the analysis should assume constant BPM.
        std::optional<bool> useFixedTempo;
        /// FLXXX3: no new beat grid, key or waveform (a stored waveform is loaded). Only
        /// loudness and silence are measured.
        bool levelsOnly = false;
        /// FLXXX3: together with levelsOnly: not even those, nothing is calculated.
        bool storedOnly = false;
        /// FLXXX3: the beat grid and the key are calculated again although there are some.
        bool again = false;
        /// FLXXX3: so is the waveform (not for tracks with the one of rekordbox).
        bool waveformAgain = false;
    };

    explicit AnalyzerTrack(TrackPointer track);
    AnalyzerTrack(TrackPointer track, Options options);

    /// Fetches the (not-null) track to be analyzed.
    const TrackPointer& getTrack() const;

    /// Fetches the additional options.
    const Options& getOptions() const;

  private:
    /// The (not-null) track to be analyzed.
    TrackPointer m_track;
    /// The additional options.
    Options m_options;
};
