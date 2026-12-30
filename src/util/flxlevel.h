#pragma once

#include <QByteArray>
#include <QString>
#include <atomic>

#include "util/flxdropmeter.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

/// FLXXX3, "Normalize" on the computer: changes the loudness of a music file in place.
///
/// AIFF, WAV, FLAC: every sample is multiplied (with dither), the number of samples stays. MP3:
/// only the loudness value (global_gain) in every frame changes, nothing is encoded again; that
/// goes in steps of 1.5 dB. Tags, cover, cues of other programs and the name stay in every case,
/// so rekordbox keeps the song with its beat grid and cues.
enum class FlxLevelKind {
    None,
    Aiff,
    Wav,
    Flac,
    Mp3,
};
FlxLevelKind flxLevelKind(const QString& path);

/// One step of an MP3 in dB.
constexpr double kFlxMp3StepDb = 1.50514997831990597607;

struct FlxLevelResult {
    bool ok = false;
    QString error;
    FlxDropMeter::Result loudness;
    qint64 frames = 0; // samples per channel
};
/// Decodes the whole file. Any thread. `pStop`: gives up when it gets true.
FlxLevelResult flxMeasureLevel(const QString& path, const std::atomic<bool>* pStop = nullptr);

/// The file with another loudness (empty: `pError` says why). MP3: `db` is rounded to a step.
QByteArray flxChangeLevel(
        const QByteArray& file, FlxLevelKind kind, double db, QString* pError);
