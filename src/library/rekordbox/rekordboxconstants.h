#pragma once

namespace mixxx {
namespace rekordboxconstants {
// FLXXX3: "2" since the grid follows the beat times of rekordbox exactly; grids with the old
// one are calculated once more.
const QString oldBeatsSubversion = QStringLiteral("Rekordbox USB drive");
const QString beatsSubversion = QStringLiteral("Rekordbox USB drive 2");
inline bool isRekordboxGrid(const QString& subVersion) {
    return subVersion == beatsSubversion || subVersion == oldBeatsSubversion;
}
}
} // namespace mixxx
