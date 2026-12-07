#pragma once

#include <QString>
#include <QStringList>

#include "preferences/usersettings.h"
#include "util/types.h"

namespace mixxx {

/// FLXXX3 on Windows: a second output of the set for streaming (OBS) and the like.
///
/// The main output usually goes through ASIO, which other programs cannot pick up. This sends
/// the record/broadcast mix (main mix with microphones, the same as a recording) additionally
/// to a Windows playback device of choice, e.g. a virtual audio cable that OBS records as its
/// input. It runs in its own thread with WASAPI (shared mode) and does not touch the main
/// output.
///
/// The engine hands every buffer to write() (real-time safe: only a lock-free FIFO). The output
/// thread keeps about 50 ms waiting in it. The two devices run on different clocks: the
/// output plays a tiny bit faster or slower (at most 0.3 %, interpolated) to hold that level,
/// so nothing is dropped or repeated. Once a minute the log shows the difference.
class StreamOutput {
  public:
    /// Called by the engine for every buffer: interleaved stereo, `samples` values.
    static void write(const CSAMPLE* pBuffer, int samples, int sampleRate);

    /// Names of the active Windows playback devices.
    static QStringList devices();

    /// Device from the settings ([FLXXX3] stream_output_device, empty = off).
    static QString configuredDevice(UserSettingsPointer pConfig);
    /// Stores the device and starts / stops the output.
    static void setDevice(UserSettingsPointer pConfig, const QString& device);
    /// Stores the device without starting or stopping anything.
    static void saveDevice(UserSettingsPointer pConfig, const QString& device);
    static void stop();

    /// Whether the main output goes to a supported controller (set by the SoundManager each
    /// time it opens the devices). Without one the stream output waits and keeps the device
    /// closed: on the laptop speakers alone it is not needed, and an open second output made
    /// the sound on the speakers swell and fade.
    static void setControllerOutput(bool controller);

    /// "" (off), "running", or an error text.
    static QString status();
};

} // namespace mixxx
