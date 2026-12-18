// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
// FLXXX3: EXPORT FOR CDJ. A small library (flxxx3.db) is exported into a folder; the reader of
// rekordbox exports (the one Mixxx uses for sticks) must find the tracks, the playlists, the beat
// grid and the cues again. With FLXXX3_KEEP_CDJ_EXPORT=<folder> the export is copied there.
#include <gtest/gtest.h>

#include <QDate>
#include <QDir>
#include <iostream>
#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtConcurrentRun>

#include "library/flxxx3/cdjexport.h"
#include "library/flxxx3/flxxx3db.h"
#include "library/rekordbox/rekordboxfeature.h"
#include "library/coverartutils.h"
#include "library/treeitem.h"
#include "util/fileaccess.h"
#include "waveform/waveform.h"
#include "sources/soundsourceproxy.h"
#include "test/mixxxdbtest.h"
#include "track/beats.h"
#include "track/cue.h"
#include "track/track.h"

namespace {

using mixxx::flxxx3db::CdjExport;
using mixxx::flxxx3db::Database;

class CdjExportTest : public MixxxDbTest {
  protected:
    void SetUp() override {
        // The covers are read through the sound sources (registered by the app at start).
        SoundSourceProxy::registerProviders();
        ASSERT_TRUE(m_work.isValid());
        ASSERT_TRUE(m_stick.isValid());
        m_dbPath = m_work.filePath(QStringLiteral("flxxx3.db"));
        ASSERT_TRUE(m_db.open(m_dbPath));
    }

    QString writeFile(const QString& name, int size) {
        const QString path = m_work.filePath(name);
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(size, 'x'));
        return path;
    }

    qint64 addTrack(Database::Track track, const QString& file) {
        EXPECT_TRUE(m_db.saveTrack(&track));
        EXPECT_TRUE(m_db.setTrackFile(track.id, QStringLiteral("pc"), file));
        return track.id;
    }

    qint64 addPlaylist(const QString& name, qint64 parent, bool folder, int seq) {
        Database::Playlist playlist;
        playlist.name = name;
        playlist.parentId = parent;
        playlist.folder = folder;
        playlist.seq = seq;
        EXPECT_TRUE(m_db.savePlaylist(&playlist));
        return playlist.id;
    }

    // Reads the export like a stick (into rekordbox_library, ...).
    void parseStick() {
        QSqlDatabase database = dbConnection();
        mixxx::rekordboxtest::createTables(database);
        const auto pool = dbConnectionPooler();
        const QString path = QDir::cleanPath(m_stick.path());
        TreeItem* pItem = &m_device;
        const QString result = QtConcurrent::run([pool, path, pItem]() {
            return mixxx::rekordboxtest::parseDevice(pool, QStringLiteral("STICK"), path, pItem);
        }).result();
        ASSERT_EQ(path, result);
    }

    QVariant trackValue(const QString& title, const QString& column) {
        QSqlQuery query(dbConnection());
        query.prepare(QStringLiteral("SELECT ") + column +
                QStringLiteral(" FROM rekordbox_library WHERE title = :title"));
        query.bindValue(QStringLiteral(":title"), title);
        EXPECT_TRUE(query.exec());
        return query.next() ? query.value(0) : QVariant();
    }

    int count(const QString& sql) {
        QSqlQuery query(dbConnection());
        EXPECT_TRUE(query.exec(sql));
        return query.next() ? query.value(0).toInt() : -1;
    }

    // Track titles of a playlist (by its path "Sets-->Friday"), in order.
    QStringList playlistTitles(const QString& path) {
        QSqlQuery query(dbConnection());
        query.prepare(QStringLiteral(
                "SELECT l.title FROM rekordbox_playlist_tracks t "
                "JOIN rekordbox_playlists p ON p.id = t.playlist_id "
                "JOIN rekordbox_library l ON l.id = t.track_id "
                "WHERE p.name LIKE :name ORDER BY t.position"));
        query.bindValue(QStringLiteral(":name"), QString(QStringLiteral("%") + path));
        EXPECT_TRUE(query.exec());
        QStringList titles;
        while (query.next()) {
            titles.append(query.value(0).toString());
        }
        return titles;
    }

    void keep() {
        const QString to = qEnvironmentVariable("FLXXX3_KEEP_CDJ_EXPORT");
        if (to.isEmpty()) {
            return;
        }
        QDir().mkpath(to);
        QDirIterator it(m_stick.path(), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString file = it.next();
            const QString target = to + QLatin1Char('/') + QDir(m_stick.path()).relativeFilePath(file);
            QDir().mkpath(QFileInfo(target).absolutePath());
            QFile::remove(target);
            QFile::copy(file, target);
        }
    }

    QTemporaryDir m_work;
    QTemporaryDir m_stick;
    QString m_dbPath;
    Database m_db;
    TreeItem m_device{QStringLiteral("STICK")};
};

TEST_F(CdjExportTest, ExportsPlaylistsTracksGridAndCues) {
    Database::Track a;
    a.title = QStringLiteral("Bolivia (lucavanrøssem Edit)");
    a.artist = QStringLiteral("LEX DIGITAL / NAIJ");
    a.genre = QStringLiteral("Hard Techno");
    a.bpm = 150.0;
    a.keyText = QStringLiteral("8A");
    a.durationMs = 200000;
    a.rating = 4;
    a.comment = QStringLiteral("8A - 7");
    a.color = 0xf02828;
    a.bitrate = 320;
    a.sampleRate = 44100;
    const qint64 idA = addTrack(a, writeFile(QStringLiteral("a.mp3"), 4000));

    Database::Track b;
    b.title = QStringLiteral("Second");
    b.artist = QStringLiteral("Somebody");
    b.album = QStringLiteral("An Album");
    b.bpm = 160.0;
    b.durationMs = 180000;
    b.bitrate = 2304;
    b.sampleRate = 48000;
    const qint64 idB = addTrack(b, writeFile(QStringLiteral("b.aif"), 6000));

    // Beat grid of FLXXX3 (150 BPM from 0.5 s) and cues for A.
    const auto pBeats = mixxx::Beats::fromConstTempo(mixxx::audio::SampleRate(44100),
            mixxx::audio::FramePos(22050),
            mixxx::Bpm(150.0));
    ASSERT_TRUE(m_db.setBeatgrid(idA, pBeats->toByteArray(), pBeats->getVersion(), QStringLiteral("flxxx3")));
    QList<Database::Cue> cues;
    Database::Cue hotA;
    hotA.kind = Database::Cue::Kind::Hot;
    hotA.slot = 0;
    hotA.positionMs = 1000;
    cues.append(hotA);
    Database::Cue hotD;
    hotD.kind = Database::Cue::Kind::Hot;
    hotD.slot = 3;
    hotD.positionMs = 5000;
    hotD.name = QStringLiteral("Drop");
    hotD.color = 0xE62828;
    cues.append(hotD);
    Database::Cue memory;
    memory.kind = Database::Cue::Kind::Memory;
    memory.positionMs = 2000;
    cues.append(memory);
    Database::Cue earlier = memory;
    earlier.positionMs = 1500;
    cues.append(earlier);
    ASSERT_TRUE(m_db.setCues(idA, cues, QStringLiteral("flxxx3")));

    const qint64 sets = addPlaylist(QStringLiteral("Sets"), 0, true, 1);
    const qint64 friday = addPlaylist(QStringLiteral("Friday"), sets, false, 1);
    const qint64 favs = addPlaylist(QStringLiteral("Favs"), 0, false, 2);
    ASSERT_TRUE(m_db.setPlaylistTracks(friday, {idB, idA}));
    ASSERT_TRUE(m_db.setPlaylistTracks(favs, {idA}));

    const QString stick = QDir::cleanPath(m_stick.path());
    EXPECT_EQ(CdjExport::Target::Empty, CdjExport::targetKind(stick));
    const auto result = CdjExport::run(m_dbPath, stick, {sets}, nullptr);
    ASSERT_TRUE(result.error.isEmpty()) << result.error.toStdString();
    EXPECT_EQ(2, result.tracks);
    EXPECT_EQ(2, result.copied);
    EXPECT_EQ(1, result.playlists);
    EXPECT_EQ(CdjExport::Target::Flxxx3, CdjExport::targetKind(stick));
    EXPECT_TRUE(QFile::exists(stick + QStringLiteral("/Contents/LEX DIGITAL _ NAIJ/UnknownAlbum/a.mp3")));
    EXPECT_TRUE(QFile::exists(stick + QStringLiteral("/Contents/Somebody/An Album/b.aif")));
    // exportLibrary.db: there and encrypted (no plain SQLite header).
    QFile plus(stick + QStringLiteral("/PIONEER/rekordbox/exportLibrary.db"));
    ASSERT_TRUE(plus.open(QIODevice::ReadOnly));
    EXPECT_GT(plus.size(), 4096);
    EXPECT_FALSE(plus.read(16).startsWith("SQLite format"));
    plus.close();

    // Again with the second list: added, nothing copied again.
    const auto again = CdjExport::run(m_dbPath, stick, {favs}, nullptr);
    ASSERT_TRUE(again.error.isEmpty()) << again.error.toStdString();
    EXPECT_EQ(0, again.copied);
    keep();

    parseStick();
    EXPECT_EQ(2, count(QStringLiteral("SELECT COUNT(*) FROM rekordbox_library")));
    EXPECT_EQ(QStringLiteral("LEX DIGITAL / NAIJ"),
            trackValue(a.title, QStringLiteral("artist")).toString());
    EXPECT_EQ(QStringLiteral("Hard Techno"), trackValue(a.title, QStringLiteral("genre")).toString());
    EXPECT_EQ(QStringLiteral("An Album"), trackValue(b.title, QStringLiteral("album")).toString());
    EXPECT_NEAR(150.0, trackValue(a.title, QStringLiteral("bpm")).toDouble(), 0.01);
    EXPECT_EQ(200, trackValue(a.title, QStringLiteral("duration")).toInt());
    EXPECT_EQ(QStringLiteral("8A"), trackValue(a.title, QStringLiteral("key")).toString());
    EXPECT_EQ(QStringLiteral("8A - 7"), trackValue(a.title, QStringLiteral("comment")).toString());
    EXPECT_EQ(stick + QStringLiteral("/Contents/LEX DIGITAL _ NAIJ/UnknownAlbum/a.mp3"),
            trackValue(a.title, QStringLiteral("location")).toString());
    EXPECT_EQ((QStringList{b.title, a.title}), playlistTitles(QStringLiteral("Sets-->Friday")));
    EXPECT_EQ((QStringList{a.title}), playlistTitles(QStringLiteral("Favs")));

    // Beat grid and cues from the analysis file.
    const QString anlz = trackValue(a.title, QStringLiteral("analyze_path")).toString();
    ASSERT_TRUE(QFile::exists(anlz)) << anlz.toStdString();
    EXPECT_TRUE(QFile::exists(anlz.left(anlz.size() - 3) + QStringLiteral("EXT")));
    TrackPointer pTrack = Track::newTemporary();
    pTrack->setAudioProperties(mixxx::audio::ChannelCount(2),
            mixxx::audio::SampleRate(44100),
            mixxx::audio::Bitrate(320),
            mixxx::Duration::fromSeconds(200));
    mixxx::rekordboxtest::readAnalysis(pTrack, mixxx::audio::SampleRate(44100), anlz);
    EXPECT_NEAR(150.0, pTrack->getBpm(), 0.01);
    ASSERT_TRUE(pTrack->getBeats());
    // The grid goes on before 0.5 s: the first beat in the track is 0.1 s (a beat is 0.4 s).
    const auto firstBeat = *pTrack->getBeats()->iteratorFrom(mixxx::audio::FramePos(0));
    EXPECT_NEAR(4410.0, firstBeat.value(), 2.0);
    // Hot cues A and D; the memory cues come in as hot cues 17, 18 (index 16, 17, like on a stick).
    QMap<int, CuePointer> hot;
    for (const CuePointer& pCue : pTrack->getCuePoints()) {
        if (pCue->getHotCue() >= 0) {
            hot.insert(pCue->getHotCue(), pCue);
        }
    }
    EXPECT_EQ((QList<int>{0, 3, 16, 17}), hot.keys());
    ASSERT_TRUE(hot.contains(0));
    EXPECT_NEAR(44.1 * 1000, hot[0]->getPosition().value(), 1.0);
    ASSERT_TRUE(hot.contains(3));
    EXPECT_NEAR(44.1 * 5000, hot[3]->getPosition().value(), 1.0);
    EXPECT_EQ(QStringLiteral("Drop"), hot[3]->getLabel());
    ASSERT_TRUE(hot.contains(16));
    EXPECT_NEAR(44.1 * 1500, hot[16]->getPosition().value(), 1.0);
    ASSERT_TRUE(hot.contains(17));
    EXPECT_NEAR(44.1 * 2000, hot[17]->getPosition().value(), 1.0);

    // The memory cues in the .DAT: in song order and chained (before, after) as rekordbox does.
    QFile dat(anlz.left(anlz.size() - 3) + QStringLiteral("DAT"));
    ASSERT_TRUE(dat.open(QIODevice::ReadOnly));
    const QByteArray d = dat.readAll();
    const auto be = [&d](int at, int bytes) {
        quint32 v = 0;
        for (int k = 0; k < bytes; ++k) {
            v = v << 8 | quint8(d[at + k]);
        }
        return v;
    };
    int found = 0;
    for (int at = static_cast<int>(be(4, 4)); at + 12 <= d.size(); at += static_cast<int>(be(at + 8, 4))) {
        if (d.mid(at, 4) == "PCOB" && be(at + 12, 4) == 0) {
            ASSERT_EQ(2u, be(at + 18, 2));
            const int first = at + 24;
            const int second = first + 56;
            EXPECT_EQ(0xffffu, be(first + 24, 2));
            EXPECT_EQ(1u, be(first + 26, 2));
            EXPECT_EQ(1500u, be(first + 32, 4));
            EXPECT_EQ(0u, be(second + 24, 2));
            EXPECT_EQ(0xffffu, be(second + 26, 2));
            EXPECT_EQ(2000u, be(second + 32, 4));
            ++found;
        }
        if (be(at + 8, 4) == 0) {
            break;
        }
    }
    EXPECT_EQ(1, found);
}

// The list as the library shows it: a song of flxxx3.db and one only in the music folders
// (not in flxxx3.db), in this order; the list in flxxx3.db itself has only the first.
TEST_F(CdjExportTest, ListAsTheLibraryShowsIt) {
    Database::Track a;
    a.title = QStringLiteral("Known");
    a.artist = QStringLiteral("Somebody");
    a.bpm = 150.0;
    a.durationMs = 200000;
    a.sampleRate = 44100;
    const QString fileA = writeFile(QStringLiteral("a.mp3"), 4000);
    const qint64 idA = addTrack(a, fileA);
    const qint64 list = addPlaylist(QStringLiteral("17.12."), 0, false, 1);
    ASSERT_TRUE(m_db.setPlaylistTracks(list, {idA}));

    CdjExport::LooseTrack loose;
    loose.path = QDir::toNativeSeparators(writeFile(QStringLiteral("New One.aif"), 6000));
    loose.track.uuid = QStringLiteral("file-1");
    loose.track.title = QStringLiteral("New One");
    loose.track.artist = QStringLiteral("Other");
    loose.track.bpm = 165.0;
    loose.track.durationMs = 180000;
    loose.track.sampleRate = 48000;
    const auto pBeats = mixxx::Beats::fromConstTempo(mixxx::audio::SampleRate(48000),
            mixxx::audio::FramePos(0),
            mixxx::Bpm(165.0));
    loose.grid = pBeats->toByteArray();
    loose.gridVersion = pBeats->getVersion();
    Database::Cue hot;
    hot.kind = Database::Cue::Kind::Hot;
    hot.slot = 1;
    hot.positionMs = 3000;
    loose.cues.append(hot);
    CdjExport::ListContents contents;
    contents.paths.insert(list, {loose.path, QDir::toNativeSeparators(fileA)});
    contents.loose.insert(CdjExport::looseKey(loose.path), loose);

    // A waveform of FLXXX3 for the new song (bands like rekordbox, 441 points per second).
    {
        Waveform waveform(48000, 48000 * 180, 441, -1, 0);
        WaveformData* pData = waveform.data();
        for (int i = 0; i < waveform.getDataSize(); ++i) {
            const int second = i / 2 / 441;
            pData[i].filtered.low = static_cast<unsigned char>(second % 2 ? 100 : 20);
            pData[i].filtered.mid = 40;
            pData[i].filtered.high = 60;
            pData[i].filtered.all = 100;
        }
        const QString file = writeFile(QStringLiteral("waveform"), 0);
        QFile out(file);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(qCompress(waveform.toByteArray()));
        out.close();
        contents.waveformFiles.insert(CdjExport::looseKey(loose.path), file);
    }

    const QString stick = QDir::cleanPath(m_stick.path());
    const auto result = CdjExport::run(m_dbPath, stick, {list}, nullptr, contents);
    ASSERT_TRUE(result.error.isEmpty()) << result.error.toStdString();
    EXPECT_EQ(2, result.tracks);
    EXPECT_TRUE(result.warnings.isEmpty()) << result.warnings.join(QStringLiteral("; ")).toStdString();
    EXPECT_TRUE(QFile::exists(stick + QStringLiteral("/Contents/Other/UnknownAlbum/New One.aif")));

    parseStick();
    EXPECT_EQ((QStringList{QStringLiteral("New One"), QStringLiteral("Known")}),
            playlistTitles(QStringLiteral("17.12.")));
    EXPECT_NEAR(165.0, trackValue(QStringLiteral("New One"), QStringLiteral("bpm")).toDouble(), 0.01);
    const QString anlz = trackValue(QStringLiteral("New One"), QStringLiteral("analyze_path")).toString();
    ASSERT_TRUE(QFile::exists(anlz)) << anlz.toStdString();
    TrackPointer pTrack = Track::newTemporary();
    pTrack->setAudioProperties(mixxx::audio::ChannelCount(2),
            mixxx::audio::SampleRate(48000),
            mixxx::audio::Bitrate(2304),
            mixxx::Duration::fromSeconds(180));
    mixxx::rekordboxtest::readAnalysis(pTrack, mixxx::audio::SampleRate(48000), anlz);
    EXPECT_NEAR(165.0, pTrack->getBpm(), 0.01);
    EXPECT_EQ(1, result.withoutWaveform); // "Known" has no waveform of FLXXX3

    // The waveforms in the order of rekordbox; the 3 bands as in the waveform of FLXXX3.
    const auto tags = [](const QString& path) {
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << path.toStdString();
        const QByteArray d = file.readAll();
        const auto be32 = [&d](int at) {
            return quint32(quint8(d[at])) << 24 | quint32(quint8(d[at + 1])) << 16 |
                    quint32(quint8(d[at + 2])) << 8 | quint32(quint8(d[at + 3]));
        };
        QList<QByteArray> out;
        for (int at = static_cast<int>(be32(4)); at + 12 <= d.size(); at += static_cast<int>(be32(at + 8))) {
            out.append(d.mid(at, 4));
            if (out.last() == "PWV7") {
                // 180 s * 150 columns; second 1 (columns 150..299) loud in the low band.
                EXPECT_EQ(27000u, be32(at + 16));
                EXPECT_EQ(20, quint8(d[at + 24 + 3 * 10]));
                EXPECT_EQ(100, quint8(d[at + 24 + 3 * 200]));
                EXPECT_EQ(40, quint8(d[at + 24 + 3 * 200 + 1]));
                EXPECT_EQ(60, quint8(d[at + 24 + 3 * 200 + 2]));
            }
            if (be32(at + 8) == 0) {
                break;
            }
        }
        return out;
    };
    const QString base = anlz.left(anlz.size() - 3);
    EXPECT_EQ((QList<QByteArray>{"PPTH", "PVBR", "PQTZ", "PWAV", "PWV2", "PCOB", "PCOB"}),
            tags(base + QStringLiteral("DAT")));
    EXPECT_EQ((QList<QByteArray>{"PPTH", "PWV3", "PCOB", "PCOB", "PCO2", "PCO2", "PWV5", "PWV4"}),
            tags(base + QStringLiteral("EXT")));
    EXPECT_EQ((QList<QByteArray>{"PPTH", "PWV7", "PWV6", "PWVC"}), tags(base + QStringLiteral("2EX")));
    bool hotB = false;
    for (const CuePointer& pCue : pTrack->getCuePoints()) {
        if (pCue->getHotCue() == 1) {
            hotB = true;
            EXPECT_NEAR(48.0 * 3000, pCue->getPosition().value(), 1.0);
        }
    }
    EXPECT_TRUE(hotB);
}

// Only by hand: a copy of a real flxxx3.db (FLXXX3_CDJ_REAL_DB) and the ids of playlists
// (FLXXX3_CDJ_REAL_LISTS, "48,17"); the songs are only read, the export goes into a temporary
// folder (FLXXX3_KEEP_CDJ_EXPORT: copied there). Checks the analysis files taken over from rekordbox.
TEST_F(CdjExportTest, RealLibrary) {
    const QString db = qEnvironmentVariable("FLXXX3_CDJ_REAL_DB");
    const QString ids = qEnvironmentVariable("FLXXX3_CDJ_REAL_LISTS");
    if (db.isEmpty() || ids.isEmpty()) {
        GTEST_SKIP() << "FLXXX3_CDJ_REAL_DB / FLXXX3_CDJ_REAL_LISTS not set";
    }
    QList<qint64> lists;
    for (const QString& id : ids.split(QLatin1Char(','))) {
        lists.append(id.toLongLong());
    }
    const QString stick = QDir::cleanPath(m_stick.path());
    const auto result = CdjExport::run(db, stick, lists, nullptr);
    ASSERT_TRUE(result.error.isEmpty()) << result.error.toStdString();
    std::cout << "tracks " << result.tracks << ", copied " << result.copied << ", playlists "
              << result.playlists << ", without waveform " << result.withoutWaveform << ", covers "
              << result.withArtwork << ", warnings "
              << result.warnings.join(QStringLiteral("; ")).toStdString() << std::endl;
    keep();
    parseStick();
    EXPECT_EQ(result.tracks, count(QStringLiteral("SELECT COUNT(*) FROM rekordbox_library")));
    QSqlQuery query(dbConnection());
    ASSERT_TRUE(query.exec(QStringLiteral("SELECT title, analyze_path, bpm, duration FROM rekordbox_library")));
    while (query.next()) {
        const QString anlz = query.value(1).toString();
        ASSERT_TRUE(QFile::exists(anlz)) << anlz.toStdString();
        TrackPointer pTrack = Track::newTemporary();
        pTrack->setAudioProperties(mixxx::audio::ChannelCount(2),
                mixxx::audio::SampleRate(44100),
                mixxx::audio::Bitrate(1411),
                mixxx::Duration::fromSeconds(query.value(3).toInt()));
        mixxx::rekordboxtest::readAnalysis(pTrack, mixxx::audio::SampleRate(44100), anlz);
        std::cout << query.value(0).toString().toStdString() << ": bpm " << query.value(2).toDouble()
                  << " grid " << pTrack->getBpm() << ", cues " << pTrack->getCuePoints().size()
                  << ", waveform " << (pTrack->getWaveformSummary() ? "yes" : "no") << std::endl;
        // The tempo of the list is that of the grid (also when FLXXX3 had none).
        EXPECT_NEAR(query.value(2).toDouble(), pTrack->getBpm(), 1.0);
    }
}

TEST_F(CdjExportTest, LibraryPlusOfAnEmptyManifest) {
    const QString path = m_stick.filePath(QStringLiteral("exportLibrary.db"));
    EXPECT_EQ(QString(), CdjExport::writeLibraryPlus(QByteArrayLiteral("{}"), path));
    EXPECT_TRUE(QFile::exists(path));
    // The second copy (rekordbox merges without it).
    EXPECT_TRUE(QFile::exists(m_stick.filePath(QStringLiteral("exportSyncCore.db"))));
}

TEST_F(CdjExportTest, CoverOfAFileWithout) {
    const QString file = writeFile(QStringLiteral("c.mp3"), 4000);
    EXPECT_TRUE(CoverArtUtils::extractEmbeddedCover(Track::newTemporary(file)).isNull());
}

// The row of table 19 as rekordbox writes it: 0x280, place, number of tracks, 0, then the day
// (the texts follow right after 12 bytes).
TEST_F(CdjExportTest, ExportStateRowLikeRekordbox) {
    const QByteArray pdb = CdjExport::buildPdb(QByteArrayLiteral("{}"));
    const auto le32 = [&pdb](int at) {
        return quint32(quint8(pdb[at])) | quint32(quint8(pdb[at + 1])) << 8 |
                quint32(quint8(pdb[at + 2])) << 16 | quint32(quint8(pdb[at + 3])) << 24;
    };
    // The table entry of type 19: its last page has the row.
    int last = -1;
    for (int i = 0; i < 20; ++i) {
        if (le32(0x1c + 16 * i) == 19) {
            last = static_cast<int>(le32(0x1c + 16 * i + 12));
        }
    }
    ASSERT_GT(last, 0);
    const int row = last * 4096 + 0x28;
    EXPECT_EQ(char(0x80), pdb[row]);
    EXPECT_EQ(char(0x02), pdb[row + 1]);
    EXPECT_EQ(0u, le32(row + 4)); // no tracks
    EXPECT_EQ(0u, le32(row + 8));
    EXPECT_EQ(char(0x17), pdb[row + 12]); // "yyyy-MM-dd": 10 characters
    EXPECT_EQ(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")).toLatin1(),
            pdb.mid(row + 13, 10));
    EXPECT_EQ(char(0x19), pdb[row + 23]);
    EXPECT_EQ(char(0x1e), pdb[row + 24]);
}

TEST_F(CdjExportTest, PdbOfAnEmptyManifest) {
    const QByteArray pdb = CdjExport::buildPdb(QByteArrayLiteral("{}"));
    ASSERT_GE(pdb.size(), 4096 * 41);
    EXPECT_EQ(0, pdb.size() % 4096);
}

} // namespace
