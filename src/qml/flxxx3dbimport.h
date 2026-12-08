#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <QString>
#include <QStringList>

#include "preferences/usersettings.h"
#include "util/db/dbconnectionpool.h"

namespace mixxx {
namespace flxxx3db {

/// The first takeover into flxxx3.db (step 2 of the own library database). Reads only; the
/// only file it writes is flxxx3.db.
///
///  1. rekordbox (master.db, computer only): tracks with all fields, cues, playlists and
///     folders, smart lists (their rules as rekordbox stores them), My Tags, history.
///  2. The analysis files of rekordbox on this computer: beat grid and waveform summary.
///  3. The Mixxx library: tracks that only FLXXX3 knows, and cues / beat grid that were
///     changed in FLXXX3 after the last import from rekordbox (those win).
///  4. The files of FLXXX3: stars / comments / fields from the phone that are not written
///     back yet (they go on the change list), the listening history, hidden files.
///
/// Runs once: afterwards flxxx3.db has the meta value "import_done". Delete flxxx3.db to run
/// it again. Any thread (it opens its own connections).
struct ImportResult {
    bool ran = false; // false: done before, or flxxx3.db not available
    bool ok = false;
    QString error;
    QStringList summary; // one line per part
};
ImportResult importOnce(UserSettingsPointer pConfig, mixxx::DbConnectionPoolPtr pMixxxDb);

} // namespace flxxx3db
} // namespace mixxx
