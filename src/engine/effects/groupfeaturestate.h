#pragma once

#include <optional>

struct GroupFeatureBeatLength {
    // Beat length adjusted by the rate slider
    double seconds;
    // Rate change by temporary actions like scratching
    // and not the rate slider.
    double scratch_rate;
};

/// GroupFeatureState communicates metadata about EngineChannels to EffectProcessors.
struct GroupFeatureState {
    GroupFeatureState() = default;

    std::optional<GroupFeatureBeatLength> beat_length;

    // Beat fraction (0.0 to 1.0) of the position at the buffer end.
    // Previous beat is in the current or earlier buffer. The next beat
    // in the next or later buffer.
    std::optional<double> beat_fraction_buffer_end;

    std::optional<double> gain;

#ifdef FLXXX3
    // FLXXX3: gain of the channel in this mix (fader and crossfader) at the start and at the
    // end of the buffer. The effects run behind the fader: one that adds a sound of its own
    // (NOISE) has to follow it, else it is heard with the fader down.
    float faderGainOld = 1.0f;
    float faderGainNew = 1.0f;
#endif
};
