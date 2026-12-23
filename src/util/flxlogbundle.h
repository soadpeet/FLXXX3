#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <QString>

namespace mixxx {

/// FLXXX3, SEND LOG: writes the logs of the last starts, the crash report (Android) and the
/// crashes in the Windows event log into one text file next to the log, so that it can be sent
/// with a mail or a messenger. The name of the user folder is replaced by "~".
/// Returns the path of the file, empty if it could not be written.
/// tools/flxlog/log_check.py --file reads it.
QString writeLogBundle(const QString& logFilePath);

} // namespace mixxx
