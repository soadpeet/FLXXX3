#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <QJsonObject>
#include <QMutex>
#include <QString>
#include <QStringList>

#include "library/flxxx3/flxxx3db.h"
#include "preferences/usersettings.h"
#include "util/db/dbconnectionpool.h"

namespace mixxx {
namespace flxxx3db {

/// Everything that writes flxxx3.db in larger batches (the first takeover, the sync with
/// rekordbox) holds this lock, so they never run at the same time.
QMutex& batchMutex();

/// The first takeover into flxxx3.db (step 2 of the own library database). Reads only; the
/// only file it writes is flxxx3.db.
///
///  1. rekordbox (master.db, computer only): tracks with all fields, cues, playlists and
///     folders, smart lists (their rules as rekordbox stores them), My Tags, history; and
///     from its analysis files beat grid and waveform summary (see syncFromRekordbox()).
///  2. The Mixxx library: tracks that only FLXXX3 knows, and cues / beat grid that were
///     changed in FLXXX3 after the last import from rekordbox (those win).
///  3. The files of FLXXX3: stars / comments / fields from the phone that are not written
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

#ifdef FLXXX3_REKORDBOX_DB
/// Brings flxxx3.db up to date with rekordbox (master.db, read from a copy, and its analysis
/// files). Only tracks whose stamp changed (the track, one of its cues or its analysis file)
/// are read again; new ones are added, the ones rekordbox no longer has are removed (unless
/// another source still knows them). Fields and cues changed in FLXXX3 / on the phone that
/// are not yet in rekordbox stay. Playlists, folders, smart lists, My Tags and histories are
/// taken as rekordbox has them (FLXXX3 writes playlist changes into rekordbox first).
/// Skipped when master.db did not change since the last sync (meta "rekordbox_stamp").
struct SyncResult {
    bool ok = false;
    bool ran = false; // false: master.db unchanged
    QString error;
    QString summary;
};
SyncResult syncFromRekordbox(Database* pDb, const QString& masterDbPath, bool force = false);

/// Cues in the form rekordbox has them ([kind, in ms, out ms (-1: none), comment], as in
/// rekordboxLibrary()) for flxxx3.db.
QList<Database::Cue> cuesOfRekordbox(const QJsonArray& cues);

/// The rekordbox part of flxxx3.db in the form RekordboxMasterDb::readLibrary() gives it
/// (track and playlist ids are the ids of rekordbox), for QmlPcSyncProxy.
QJsonObject rekordboxLibrary(const Database& db);
#endif

} // namespace flxxx3db
} // namespace mixxx
