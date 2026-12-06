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
/// thread takes about 50 ms ahead from it. The two devices run on different clocks: if the
/// FIFO runs too full, the surplus is dropped; if it runs empty, silence fills in until it
/// is primed again. Both happen rarely (the clocks differ by parts per million).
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
    /// Starts with the device from the settings (at program start).
    static void startFromConfig(UserSettingsPointer pConfig);
    static void stop();

    /// "" (off), "running", or an error text.
    static QString status();
};

} // namespace mixxx
