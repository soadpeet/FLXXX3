#pragma once

#include <QString>
#include <atomic>

#include "util/flxlevel.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

/// FLXXX3, "Convert" on the computer: makes a new music file in another format, with another
/// loudness if wanted. The old file is only read.
///
/// AIFF, WAV, FLAC keep the sample rate, the number of samples and 16 or 24 bits. MP3: 320
/// kbit/s, encoded by LAME. An MP3 is never encoded again: as MP3 only its loudness goes, in
/// steps of 1.5 dB (FlxLevel).
/// Tags and cover come along; what describes the old file (encoder, ReplayGain) does not.
struct FlxConvertResult {
    bool ok = false;
    QString error;
    FlxLevelResult after; // the new file, measured
};

/// "aif", "wav", "flac", "mp3".
QString flxSuffixOf(FlxLevelKind kind);

/// `kind`: the format of the new file. `to` must not be there yet; it only appears when it is complete and checked. `before`: the
/// old file, measured. `db`: louder or quieter. Any thread. `pStop`: gives up when it gets true.
FlxConvertResult flxConvert(const QString& from,
        const QString& to,
        FlxLevelKind kind,
        const FlxLevelResult& before,
        double db,
        const std::atomic<bool>* pStop);
