#include "library/flxxx3/cdjexport.h"

#include <QCryptographicHash>
#include <QDate>
#include <QDateTime>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QSqlQuery>
#include <QStorageInfo>
#include <algorithm>
#include <cmath>

#include "library/flxxx3/cdjexportrows.h"
#ifdef FLXXX3_CDJ_LIBRARY_PLUS
// SQLite3 Multiple Ciphers (lib/sqlite3mc) behind its dispatch table (not the SQLite of Qt).
#include "sqlite3mc_amalgamation.h"
#endif
#include "library/coverartutils.h"
#include "library/flxxx3/flxxx3db.h"
#include "library/rekordbox/rekordboxfeature.h"
#include "track/beats.h"
#include "track/track.h"
#include "waveform/waveform.h"
#include "util/fileaccess.h"
#include "util/fileinfo.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace mixxx {
namespace flxxx3db {

namespace {

const QString kManifest = QStringLiteral("PIONEER/rekordbox/flxxx3-export.json");
const QString kPdb = QStringLiteral("PIONEER/rekordbox/export.pdb");
const QString kLibraryPlus = QStringLiteral("PIONEER/rekordbox/exportLibrary.db");

// The track colours of rekordbox (colour id 1..8 on the stick).
constexpr int kTrackColors[] = {
        0xf870f8, 0xf02828, 0xff8c00, 0xf0dc00, 0x30d040, 0x20d0d0, 0x3070ff, 0x9640e0};

// ---------------------------------------------------------------------------------------------
// Bytes

void setLe16(QByteArray* pBytes, int pos, quint32 value) {
    (*pBytes)[pos] = static_cast<char>(value & 0xff);
    (*pBytes)[pos + 1] = static_cast<char>((value >> 8) & 0xff);
}

void setLe32(QByteArray* pBytes, int pos, quint32 value) {
    setLe16(pBytes, pos, value & 0xffff);
    setLe16(pBytes, pos + 2, value >> 16);
}

void addLe16(QByteArray* pBytes, quint32 value) {
    pBytes->append(static_cast<char>(value & 0xff));
    pBytes->append(static_cast<char>((value >> 8) & 0xff));
}

void addLe32(QByteArray* pBytes, quint32 value) {
    addLe16(pBytes, value & 0xffff);
    addLe16(pBytes, value >> 16);
}

void addBe16(QByteArray* pBytes, quint32 value) {
    pBytes->append(static_cast<char>((value >> 8) & 0xff));
    pBytes->append(static_cast<char>(value & 0xff));
}

void addBe32(QByteArray* pBytes, quint32 value) {
    addBe16(pBytes, value >> 16);
    addBe16(pBytes, value & 0xffff);
}

quint32 be32(const QByteArray& bytes, int pos) {
    const auto* p = reinterpret_cast<const unsigned char*>(bytes.constData()) + pos;
    return (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
}

void setBe32(QByteArray* pBytes, int pos, quint32 value) {
    (*pBytes)[pos] = static_cast<char>(value >> 24);
    (*pBytes)[pos + 1] = static_cast<char>((value >> 16) & 0xff);
    (*pBytes)[pos + 2] = static_cast<char>((value >> 8) & 0xff);
    (*pBytes)[pos + 3] = static_cast<char>(value & 0xff);
}

int align4(int n) {
    return (n + 3) & ~3;
}

// A string as the players read it: short ASCII, long ASCII or UTF-16LE.
QByteArray deviceString(const QString& text) {
    bool ascii = true;
    for (const QChar c : text) {
        if (c.unicode() >= 0x80 || c.unicode() < 0x20) {
            ascii = false;
            break;
        }
    }
    QByteArray out;
    if (ascii) {
        const QByteArray bytes = text.toLatin1();
        if (bytes.size() <= 126) {
            out.append(static_cast<char>(((bytes.size() + 1) << 1) | 1));
        } else {
            out.append(static_cast<char>(0x40));
            addLe16(&out, bytes.size() + 4);
            out.append('\0');
        }
        out.append(bytes);
        return out;
    }
    QByteArray utf16;
    for (const QChar c : text) {
        addLe16(&utf16, c.unicode());
    }
    out.append(static_cast<char>(0x90));
    addLe16(&out, utf16.size() + 4);
    out.append('\0');
    out.append(utf16);
    return out;
}

QByteArray utf16Be(const QString& text) {
    QByteArray out;
    for (const QChar c : text) {
        addBe16(&out, c.unicode());
    }
    addBe16(&out, 0);
    return out;
}

// ---------------------------------------------------------------------------------------------
// export.pdb: pages of 4096 bytes; each table is a header page and data pages in a chain.

constexpr int kPageSize = 4096;
constexpr int kHeapStart = 0x28;
constexpr int kGroupSize = 0x24; // 16 row offsets, the present flags, one more word
constexpr int kNumTables = 20;

enum TableType {
    kTracks = 0,
    kGenres = 1,
    kArtists = 2,
    kAlbums = 3,
    kLabels = 4,
    kKeys = 5,
    kColors = 6,
    kPlaylistTree = 7,
    kPlaylistEntries = 8,
    kArtwork = 13,
    kColumns = 16,
    kTable17 = 17,
    kTable18 = 18,
    kHistory = 19,
};

struct Table {
    QList<QByteArray> rows;
    // Rows with their place on the page at byte 2 (index_shift: row on the page * 0x20).
    bool indexShift = false;
    // Colours, columns, 17, 18: the page header counts differently.
    bool fixed = false;
};

// Rows into pages (as many as fit).
QList<QList<int>> packRows(const QList<QByteArray>& rows) {
    QList<QList<int>> pages;
    QList<int> page;
    int used = 0;
    for (int i = 0; i < rows.size(); ++i) {
        const int size = align4(static_cast<int>(rows[i].size()));
        const int groups = (static_cast<int>(page.size()) + 1 + 15) / 16;
        if (!page.isEmpty() && kHeapStart + used + size + groups * kGroupSize > kPageSize) {
            pages.append(page);
            page.clear();
            used = 0;
        }
        page.append(i);
        used += size;
    }
    if (!page.isEmpty()) {
        pages.append(page);
    }
    return pages;
}

QByteArray dataPage(quint32 index, int type, quint32 next, const Table& table, const QList<int>& rowIds) {
    QByteArray page(kPageSize, '\0');
    setLe32(&page, 0x04, index);
    setLe32(&page, 0x08, type);
    setLe32(&page, 0x0c, next);
    setLe32(&page, 0x10, 1);
    int pos = kHeapStart;
    QList<int> offsets;
    for (int i = 0; i < rowIds.size(); ++i) {
        QByteArray row = table.rows[rowIds[i]];
        if (table.indexShift) {
            setLe16(&row, 2, static_cast<quint32>(i) * 0x20);
        }
        page.replace(pos, row.size(), row);
        offsets.append(pos - kHeapStart);
        pos += align4(static_cast<int>(row.size()));
    }
    const int n = static_cast<int>(rowIds.size());
    const int groups = (n + 15) / 16;
    const int used = pos - kHeapStart;
    setLe32(&page, 0x18, static_cast<quint32>(n) | (static_cast<quint32>(n) << 13) | (0x24u << 24));
    setLe16(&page, 0x1c, kPageSize - kHeapStart - used - (n * 2 + groups * 4));
    setLe16(&page, 0x1e, used);
    setLe16(&page, 0x20, table.fixed ? n : 1);
    setLe16(&page, 0x22, table.fixed ? 0 : std::max(0, n - 1));
    for (int g = 0; g < groups; ++g) {
        const int base = kPageSize - g * kGroupSize;
        quint32 present = 0;
        int last = 0;
        for (int i = 0; i < 16 && g * 16 + i < n; ++i) {
            setLe16(&page, base - 6 - 2 * i, offsets[g * 16 + i]);
            present |= 1u << i;
            last = i;
        }
        setLe16(&page, base - 4, present);
        setLe16(&page, base - 2, present == 0xffff ? 0 : (1u << last));
    }
    return page;
}

QByteArray headerPage(quint32 index, int type, quint32 next, quint32 firstData) {
    QByteArray page(kPageSize, '\0');
    setLe32(&page, 0x04, index);
    setLe32(&page, 0x08, type);
    setLe32(&page, 0x0c, next);
    setLe32(&page, 0x10, 1);
    page[0x1b] = static_cast<char>(0x64);
    setLe16(&page, 0x20, 0x1fff);
    setLe16(&page, 0x22, 0x1fff);
    setLe16(&page, 0x24, 0x3ec);
    // The index of the table: empty.
    int pos = kHeapStart;
    setLe32(&page, pos, index);
    setLe32(&page, pos + 4, firstData);
    setLe32(&page, pos + 8, 0x03ffffff);
    setLe32(&page, pos + 12, 0);
    setLe16(&page, pos + 16, 0);
    setLe16(&page, pos + 18, 0x1fff);
    pos += 20;
    for (int i = 0; i < 1004; ++i) {
        setLe32(&page, pos + 4 * i, 0x1ffffff8);
    }
    return page;
}

QByteArray writePdb(const QList<Table>& tables) {
    QByteArray file(kPageSize, '\0');
    quint32 next = 1;
    QByteArray body;
    QByteArray entries;
    for (int type = 0; type < kNumTables; ++type) {
        const Table& table = tables[type];
        const QList<QList<int>> pages = packRows(table.rows);
        const quint32 header = next++;
        QList<quint32> dataIndexes;
        for (int i = 0; i < pages.size(); ++i) {
            dataIndexes.append(next++);
        }
        const quint32 empty = next++;
        body.append(headerPage(header,
                type,
                dataIndexes.isEmpty() ? empty : dataIndexes.first(),
                dataIndexes.isEmpty() ? 0x03ffffff : dataIndexes.first()));
        for (int i = 0; i < pages.size(); ++i) {
            const quint32 following = i + 1 < pages.size() ? dataIndexes[i + 1] : empty;
            body.append(dataPage(dataIndexes[i], type, following, table, pages[i]));
        }
        body.append(QByteArray(kPageSize, '\0'));
        addLe32(&entries, type);
        addLe32(&entries, empty);
        addLe32(&entries, header);
        addLe32(&entries, dataIndexes.isEmpty() ? header : dataIndexes.last());
    }
    setLe32(&file, 0x04, kPageSize);
    setLe32(&file, 0x08, kNumTables);
    setLe32(&file, 0x0c, next);
    setLe32(&file, 0x10, 5);
    setLe32(&file, 0x14, next + 16);
    file.replace(0x1c, entries.size(), entries);
    file.append(body);
    return file;
}

// Names to ids (1, 2, ...) in the order they come.
struct NameIds {
    QHash<QString, quint32> ids;
    QStringList names;
    quint32 id(const QString& name) {
        const QString key = name.trimmed();
        if (key.isEmpty()) {
            return 0;
        }
        auto it = ids.constFind(key);
        if (it != ids.constEnd()) {
            return it.value();
        }
        names.append(key);
        const quint32 id = static_cast<quint32>(names.size());
        ids.insert(key, id);
        return id;
    }
};

int fileType(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("mp3")) {
        return 1;
    }
    if (suffix == QLatin1String("m4a") || suffix == QLatin1String("mp4") ||
            suffix == QLatin1String("aac")) {
        return 4;
    }
    if (suffix == QLatin1String("flac")) {
        return 5;
    }
    if (suffix == QLatin1String("wav")) {
        return 11;
    }
    if (suffix == QLatin1String("aif") || suffix == QLatin1String("aiff")) {
        return 12;
    }
    return 0;
}

QByteArray trackRow(const QJsonObject& t,
        quint32 id,
        quint32 artist,
        quint32 album,
        quint32 genre,
        quint32 label,
        quint32 remixer,
        quint32 composer,
        quint32 key,
        quint32 artwork) {
    QByteArray row(0x88, '\0');
    const QString path = t.value(QStringLiteral("path")).toString();
    const QByteArray hash = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5);
    setLe16(&row, 0x00, 0x24);
    setLe32(&row, 0x04, 0xC0700);
    setLe32(&row, 0x08, t.value(QStringLiteral("sampleRate")).toInt());
    setLe32(&row, 0x0c, composer);
    setLe32(&row, 0x10, static_cast<quint32>(t.value(QStringLiteral("fileSize")).toDouble()));
    setLe32(&row,
            0x14,
            (quint32(quint8(hash[0])) << 24) | (quint32(quint8(hash[1])) << 16) |
                    (quint32(quint8(hash[2])) << 8) | quint32(quint8(hash[3])));
    setLe16(&row, 0x18, 0x1e99);
    setLe16(&row, 0x1a, 0x5391);
    setLe32(&row, 0x1c, artwork);
    setLe32(&row, 0x20, key);
    setLe32(&row, 0x28, label);
    setLe32(&row, 0x2c, remixer);
    setLe32(&row, 0x30, t.value(QStringLiteral("bitrate")).toInt());
    setLe32(&row, 0x38, static_cast<quint32>(std::lround(t.value(QStringLiteral("bpm")).toDouble() * 100)));
    setLe32(&row, 0x3c, genre);
    setLe32(&row, 0x40, album);
    setLe32(&row, 0x44, artist);
    setLe32(&row, 0x48, id);
    setLe16(&row, 0x4e, std::clamp(t.value(QStringLiteral("playCount")).toInt(), 0, 0xffff));
    setLe16(&row, 0x50, std::clamp(t.value(QStringLiteral("year")).toInt(), 0, 0xffff));
    setLe16(&row, 0x52, t.value(QStringLiteral("depth")).toInt());
    setLe16(&row, 0x54, std::clamp(static_cast<int>(std::lround(t.value(QStringLiteral("durationMs")).toDouble() / 1000)), 0, 0xffff));
    setLe16(&row, 0x56, 0x29);
    row[0x58] = static_cast<char>(t.value(QStringLiteral("color")).toInt());
    row[0x59] = static_cast<char>(std::clamp(t.value(QStringLiteral("rating")).toInt(), 0, 5));
    setLe16(&row, 0x5a, fileType(path));
    setLe16(&row, 0x5c, 3);
    QStringList strings(21);
    strings[6] = QStringLiteral("ON");
    strings[7] = QStringLiteral("ON");
    strings[10] = t.value(QStringLiteral("dateAdded")).toString();
    strings[14] = t.value(QStringLiteral("anlz")).toString();
    strings[15] = t.value(QStringLiteral("analyzed")).toString();
    strings[16] = t.value(QStringLiteral("comment")).toString();
    strings[17] = t.value(QStringLiteral("title")).toString();
    strings[19] = QFileInfo(path).fileName();
    strings[20] = path;
    for (int i = 0; i < 21; ++i) {
        setLe16(&row, 0x5e + 2 * i, static_cast<quint32>(row.size()));
        row.append(deviceString(strings[i]));
    }
    return row;
}

// ---------------------------------------------------------------------------------------------
// The manifest: what FLXXX3 exported onto this target.
//   { "format": 1, "tracks": { uuid: {...} }, "tree": [ {name, folder, children} | {name, tracks} ] }

// Puts the list at path/name (replaces a list of the same name there).
QJsonArray insertList(QJsonArray nodes,
        const QStringList& path,
        const QString& name,
        const QJsonArray& tracks) {
    if (!path.isEmpty()) {
        const QString folder = path.first();
        int at = -1;
        for (int i = 0; i < nodes.size(); ++i) {
            const QJsonObject node = nodes.at(i).toObject();
            if (node.value(QStringLiteral("folder")).toBool() &&
                    node.value(QStringLiteral("name")).toString() == folder) {
                at = i;
                break;
            }
        }
        QJsonObject node;
        if (at >= 0) {
            node = nodes.at(at).toObject();
        } else {
            node.insert(QStringLiteral("name"), folder);
            node.insert(QStringLiteral("folder"), true);
        }
        node.insert(QStringLiteral("children"),
                insertList(node.value(QStringLiteral("children")).toArray(),
                        path.mid(1),
                        name,
                        tracks));
        if (at >= 0) {
            nodes.replace(at, node);
        } else {
            nodes.append(node);
        }
        return nodes;
    }
    QJsonObject list;
    list.insert(QStringLiteral("name"), name);
    list.insert(QStringLiteral("tracks"), tracks);
    for (int i = 0; i < nodes.size(); ++i) {
        const QJsonObject node = nodes.at(i).toObject();
        if (!node.value(QStringLiteral("folder")).toBool() &&
                node.value(QStringLiteral("name")).toString() == name) {
            nodes.replace(i, list);
            return nodes;
        }
    }
    nodes.append(list);
    return nodes;
}

void collectTrackKeys(const QJsonArray& nodes, QStringList* pKeys, QSet<QString>* pSeen) {
    for (const auto& value : nodes) {
        const QJsonObject node = value.toObject();
        if (node.value(QStringLiteral("folder")).toBool()) {
            collectTrackKeys(node.value(QStringLiteral("children")).toArray(), pKeys, pSeen);
            continue;
        }
        for (const auto& key : node.value(QStringLiteral("tracks")).toArray()) {
            const QString k = key.toString();
            if (!pSeen->contains(k)) {
                pSeen->insert(k);
                pKeys->append(k);
            }
        }
    }
}

// What is on the target, with the ids of both databases (export.pdb and exportLibrary.db use
// the same ones).
struct Model {
    struct Ids {
        quint32 artist = 0;
        quint32 album = 0;
        quint32 genre = 0;
        quint32 label = 0;
        quint32 remixer = 0;
        quint32 composer = 0;
        quint32 key = 0;
        quint32 image = 0;
    };
    struct Node {
        quint32 id = 0;
        quint32 parent = 0;
        quint32 sort = 0;
        bool folder = false;
        QString name;
    };
    struct Entry {
        quint32 list = 0;
        quint32 track = 0;
        quint32 index = 0; // 1, 2, ...
    };
    QList<QJsonObject> tracks; // id = index + 1
    QList<Ids> ids;
    NameIds artists;
    NameIds albums;
    NameIds genres;
    NameIds labels;
    NameIds keys;
    NameIds images;
    QList<Node> nodes;
    QList<Entry> entries;
    int lists = 0;
};

void addNodes(const QJsonArray& nodes,
        quint32 parent,
        const QHash<QString, quint32>& trackIds,
        Model* pModel,
        quint32* pNextId) {
    quint32 sort = 0;
    for (const auto& value : nodes) {
        const QJsonObject node = value.toObject();
        Model::Node n;
        n.id = (*pNextId)++;
        n.parent = parent;
        n.sort = sort++;
        n.folder = node.value(QStringLiteral("folder")).toBool();
        n.name = node.value(QStringLiteral("name")).toString();
        pModel->nodes.append(n);
        if (n.folder) {
            addNodes(node.value(QStringLiteral("children")).toArray(), n.id, trackIds, pModel, pNextId);
            continue;
        }
        ++pModel->lists;
        quint32 index = 1;
        for (const auto& key : node.value(QStringLiteral("tracks")).toArray()) {
            const quint32 track = trackIds.value(key.toString());
            if (track != 0) {
                pModel->entries.append(Model::Entry{n.id, track, index++});
            }
        }
    }
}

Model buildModel(const QByteArray& manifestJson) {
    Model model;
    const QJsonObject manifest = QJsonDocument::fromJson(manifestJson).object();
    const QJsonObject tracks = manifest.value(QStringLiteral("tracks")).toObject();
    const QJsonArray tree = manifest.value(QStringLiteral("tree")).toArray();
    // Only the tracks of the playlists, ids in the order of the lists.
    QStringList keys;
    QSet<QString> seen;
    collectTrackKeys(tree, &keys, &seen);
    QHash<QString, quint32> trackIds;
    for (const QString& key : std::as_const(keys)) {
        const QJsonObject t = tracks.value(key).toObject();
        if (t.isEmpty()) {
            continue;
        }
        model.tracks.append(t);
        trackIds.insert(key, static_cast<quint32>(model.tracks.size()));
        Model::Ids ids;
        ids.artist = model.artists.id(t.value(QStringLiteral("artist")).toString());
        ids.album = model.albums.id(t.value(QStringLiteral("album")).toString());
        ids.genre = model.genres.id(t.value(QStringLiteral("genre")).toString());
        ids.label = model.labels.id(t.value(QStringLiteral("label")).toString());
        ids.remixer = model.artists.id(t.value(QStringLiteral("remixer")).toString());
        ids.composer = model.artists.id(t.value(QStringLiteral("composer")).toString());
        ids.key = model.keys.id(t.value(QStringLiteral("key")).toString());
        ids.image = model.images.id(t.value(QStringLiteral("art")).toString());
        model.ids.append(ids);
    }
    quint32 nextId = 1;
    addNodes(tree, 0, trackIds, &model, &nextId);
    return model;
}

// ---------------------------------------------------------------------------------------------
// ANLZ files (big endian): a header (PMAI) and tagged sections.

struct Section {
    QByteArray tag;
    QByteArray bytes;
};

bool parseAnlz(const QByteArray& file, QByteArray* pHeader, QList<Section>* pSections) {
    if (file.size() < 28 || !file.startsWith("PMAI")) {
        return false;
    }
    const int headerLength = static_cast<int>(be32(file, 4));
    if (headerLength < 12 || headerLength > file.size()) {
        return false;
    }
    *pHeader = file.left(headerLength);
    int pos = headerLength;
    while (pos + 12 <= file.size()) {
        const int length = static_cast<int>(be32(file, pos + 8));
        if (length < 12 || pos + length > file.size()) {
            break;
        }
        pSections->append(Section{file.mid(pos, 4), file.mid(pos, length)});
        pos += length;
    }
    return true;
}

QByteArray newAnlzHeader() {
    QByteArray header("PMAI");
    addBe32(&header, 28);
    addBe32(&header, 0);
    const char rest[] = {0, 0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0};
    header.append(rest, sizeof(rest));
    return header;
}

QByteArray assembleAnlz(QByteArray header, const QList<QByteArray>& sections) {
    QByteArray file = header;
    for (const auto& section : sections) {
        file.append(section);
    }
    setBe32(&file, 8, static_cast<quint32>(file.size()));
    return file;
}

QByteArray pathSection(const QString& path) {
    const QByteArray text = utf16Be(path);
    QByteArray s("PPTH");
    addBe32(&s, 16);
    addBe32(&s, 16 + text.size());
    addBe32(&s, text.size());
    s.append(text);
    return s;
}

struct ExportCue {
    int hot = 0; // 0: memory cue, 1 = A, ...
    bool loop = false;
    quint32 timeMs = 0;
    quint32 endMs = 0;
    QString name;
    QVariant color;
};

QByteArray cueSection(int listType, const QList<ExportCue>& cues) {
    QByteArray s("PCOB");
    addBe32(&s, 24);
    addBe32(&s, 24 + 56 * cues.size());
    addBe32(&s, listType);
    addBe16(&s, 0);
    addBe16(&s, cues.size());
    addBe32(&s, listType == 0 && !cues.isEmpty() ? cues.size() - 1 : 0xffffffff);
    for (int i = 0; i < cues.size(); ++i) {
        const ExportCue& cue = cues[i];
        s.append("PCPT");
        addBe32(&s, 0x1c);
        addBe32(&s, 0x38);
        addBe32(&s, cue.hot);
        addBe32(&s, 0);
        addBe32(&s, 0x10000);
        // Memory cues are a chain: the one before and the one after (0xffff: none).
        // With the same 0xffff in every cue, rekordbox drops the analysis (grid, waveform).
        const bool chain = listType == 0;
        addBe16(&s, chain && i > 0 ? i - 1 : 0xffff);
        addBe16(&s, chain && i + 1 < cues.size() ? i + 1 : 0xffff);
        s.append(static_cast<char>(cue.loop ? 2 : 1));
        s.append('\0');
        addBe16(&s, 1000);
        addBe32(&s, cue.timeMs);
        addBe32(&s, cue.loop ? cue.endMs : 0xffffffff);
        s.append(QByteArray(16, '\0'));
    }
    return s;
}

QByteArray extendedCueSection(int listType, const QList<ExportCue>& cues) {
    QByteArray entries;
    for (const auto& cue : cues) {
        const QByteArray comment = cue.name.isEmpty() ? QByteArray() : utf16Be(cue.name);
        const int length = 0x2c + static_cast<int>(comment.size()) + 44;
        QByteArray e("PCP2");
        addBe32(&e, 0x10);
        addBe32(&e, length);
        addBe32(&e, cue.hot);
        e.append(static_cast<char>(cue.loop ? 2 : 1));
        e.append('\0');
        addBe16(&e, 1000);
        addBe32(&e, cue.timeMs);
        addBe32(&e, cue.loop ? cue.endMs : 0xffffffff);
        e.append('\0'); // colour of a memory cue: none
        const char pad[] = {1, 0, 0, 0, 0, 0, 0};
        e.append(pad, sizeof(pad));
        addBe16(&e, 0);
        addBe16(&e, 0);
        addBe32(&e, comment.size());
        e.append(comment);
        if (cue.hot > 0 && cue.color.isValid()) {
            const int rgb = cue.color.toInt();
            e.append(static_cast<char>(RekordboxFeature::hotCueColorCode(rgb)));
            e.append(static_cast<char>((rgb >> 16) & 0xff));
            e.append(static_cast<char>((rgb >> 8) & 0xff));
            e.append(static_cast<char>(rgb & 0xff));
        } else if (cue.hot > 0) {
            // rekordbox: a hot cue without a colour of its own (green on the players).
            const char none[] = {0x00, 0x1a, static_cast<char>(0xff), 0x00};
            e.append(none, sizeof(none));
        } else {
            e.append(QByteArray(4, '\0'));
        }
        e.append(QByteArray(length - e.size(), '\0'));
        entries.append(e);
    }
    QByteArray s("PCO2");
    addBe32(&s, 20);
    addBe32(&s, 20 + entries.size());
    addBe32(&s, listType);
    addBe16(&s, cues.size());
    addBe16(&s, 0);
    s.append(entries);
    return s;
}

QByteArray beatGridSection(const QList<std::pair<quint32, double>>& beats) {
    QByteArray s("PQTZ");
    addBe32(&s, 24);
    addBe32(&s, 24 + 8 * beats.size());
    addBe32(&s, 0);
    addBe32(&s, 0x80000);
    addBe32(&s, beats.size());
    int number = 0;
    for (const auto& beat : beats) {
        addBe16(&s, number % 4 + 1);
        addBe16(&s, static_cast<quint32>(std::lround(beat.second * 100)));
        addBe32(&s, beat.first);
        ++number;
    }
    return s;
}

// ---------------------------------------------------------------------------------------------
// Waveforms of FLXXX3 for songs rekordbox did not analyse. The waveform of FLXXX3 holds the three
// bands of rekordbox (PWV7: low, mid, high 0..127, 150 columns per second, see
// waveform/rekordbox3banddetector.h); the other waveforms of rekordbox follow from them. The
// formulas were fitted on 8 songs analysed by rekordbox 7.3 (mean error: height 3.8 of 31,
// colours about 1 of 7, overviews a few percent): close to rekordbox, not the same pixels.

// The bands of the song (3 bytes per column) from the waveform of FLXXX3 (settings/analysis/<id>).
QByteArray bandsOfWaveformFile(const QString& file, qint64 durationMs, int sampleRate) {
    QFile in(file);
    if (durationMs <= 0 || !in.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    const QByteArray data = qUncompress(in.readAll());
    if (data.isEmpty()) {
        return QByteArray();
    }
    const Waveform waveform(data);
    const int frames = waveform.getDataSize() / 2; // two channels
    // Points per second (audio rate / audio-visual ratio; else from the length).
    const double rate = sampleRate > 0 && waveform.getAudioVisualRatio() > 0
            ? sampleRate / waveform.getAudioVisualRatio()
            : frames * 1000.0 / durationMs;
    if (rate <= 0 || frames <= 0) {
        return QByteArray();
    }
    const int columns = static_cast<int>(durationMs * 150 / 1000);
    QByteArray bands;
    bands.reserve(columns * 3);
    for (int c = 0; c < columns; ++c) {
        const int frame = std::clamp(
                static_cast<int>(std::lround((c + 0.5) / 150.0 * rate - 0.5)), 0, frames - 1);
        bands.append(static_cast<char>(std::min<int>(127, waveform.getLow(frame * 2))));
        bands.append(static_cast<char>(std::min<int>(127, waveform.getMid(frame * 2))));
        bands.append(static_cast<char>(std::min<int>(127, waveform.getHigh(frame * 2))));
    }
    return bands;
}

int clampRound(double value, int high) {
    return std::clamp(static_cast<int>(std::lround(value)), 0, high);
}

// The sections PWAV, PWV2 (.DAT), PWV3, PWV4, PWV5 (.EXT), PWV7, PWV6, PWVC (.2EX).
QHash<QByteArray, QByteArray> waveformSections(const QByteArray& bands) {
    QHash<QByteArray, QByteArray> out;
    const int n = static_cast<int>(bands.size() / 3);
    if (n < 10) {
        return out;
    }
    QList<int> low(n);
    QList<int> mid(n);
    QList<int> high(n);
    QList<double> rms(n);
    QList<int> height(n);
    QByteArray pwv3;
    QByteArray pwv5;
    for (int i = 0; i < n; ++i) {
        low[i] = quint8(bands[3 * i]);
        mid[i] = quint8(bands[3 * i + 1]);
        high[i] = quint8(bands[3 * i + 2]);
        rms[i] = std::sqrt(double(low[i]) * low[i] + double(mid[i]) * mid[i] + double(high[i]) * high[i]);
        const int sum = low[i] + mid[i] + high[i];
        const int top = std::max({low[i], mid[i], high[i]});
        height[i] = sum == 0 ? 0 : clampRound(0.2564 * rms[i] - 1.13, 31);
        const int white = sum == 0 ? 0 : clampRound(7.12 - 9.1639 * low[i] / sum, 7);
        pwv3.append(static_cast<char>(height[i] | white << 5));
        int r = 0;
        int g = 0;
        int b = 0;
        if (top > 0) {
            r = clampRound(7.8951 * low[i] / top - 1.56, 7);
            g = clampRound(4.4296 * mid[i] / top + 0.16, 7);
            b = clampRound(3.7248 * high[i] / top + 4.10, 7);
        }
        addBe16(&pwv5, quint32(r) << 13 | quint32(g) << 10 | quint32(b) << 7 | quint32(height[i]) << 2);
    }
    const auto header = [](const char* tag, int headerSize, int bodySize) {
        QByteArray s(tag);
        addBe32(&s, headerSize);
        addBe32(&s, headerSize + bodySize);
        return s;
    };
    // Windows of the overviews.
    const auto window = [n](int i, int count) {
        const int first = static_cast<int>(qint64(i) * n / count);
        return std::pair<int, int>{first, std::max(first + 1, static_cast<int>(qint64(i + 1) * n / count))};
    };
    {
        QByteArray s = header("PWV3", 24, n);
        addBe32(&s, 1);
        addBe32(&s, n);
        addBe32(&s, 0x00960000);
        out.insert("PWV3", s + pwv3);
    }
    {
        QByteArray s = header("PWV5", 24, 2 * n);
        addBe32(&s, 2);
        addBe32(&s, n);
        addBe32(&s, 0x00960305);
        out.insert("PWV5", s + pwv5);
    }
    {
        QByteArray s = header("PWV7", 24, 3 * n);
        addBe32(&s, 3);
        addBe32(&s, n);
        addBe32(&s, 0x00960000);
        out.insert("PWV7", s + bands.left(3 * n));
    }
    {
        QByteArray s = header("PWV6", 20, 3 * 1200);
        addBe32(&s, 3);
        addBe32(&s, 1200);
        QByteArray s4 = header("PWV4", 24, 6 * 1200);
        addBe32(&s4, 6);
        addBe32(&s4, 1200);
        addBe32(&s4, 0);
        for (int i = 0; i < 1200; ++i) {
            const auto [first, end] = window(i, 1200);
            double sumLow = 0;
            double sumMid = 0;
            double sumHigh = 0;
            int maxLow = 0;
            int maxMid = 0;
            int maxHigh = 0;
            int maxHeight = 0;
            for (int k = first; k < end; ++k) {
                sumLow += low[k];
                sumMid += mid[k];
                sumHigh += high[k];
                maxLow = std::max(maxLow, low[k]);
                maxMid = std::max(maxMid, mid[k]);
                maxHigh = std::max(maxHigh, high[k]);
                maxHeight = std::max(maxHeight, height[k]);
            }
            const double count = end - first;
            const bool silent = maxLow + maxMid + maxHigh == 0;
            s.append(static_cast<char>(silent ? 0 : clampRound(0.6295 * sumLow / count - 0.28, 127)));
            s.append(static_cast<char>(silent ? 0 : clampRound(0.4925 * sumMid / count + 4.10, 127)));
            s.append(static_cast<char>(silent ? 0 : clampRound(0.5370 * sumHigh / count + 12.02, 127)));
            s4.append(static_cast<char>(silent ? 0 : clampRound(3.7765 * maxHeight - 4.02, 127)));
            s4.append(static_cast<char>(clampRound(239.95 - 3.0439 * maxHeight, 255)));
            s4.append(static_cast<char>(silent ? 0 : clampRound(1.2132 * maxLow - 2.08, 127)));
            s4.append(static_cast<char>(silent ? 0 : clampRound(1.4153 * sumLow / count - 10.93, 127)));
            s4.append(static_cast<char>(silent ? 0 : clampRound(0.6449 * maxMid - 4.16, 127)));
            s4.append(static_cast<char>(silent ? 0 : clampRound(0.6422 * maxHigh + 2.38, 127)));
        }
        out.insert("PWV6", s);
        out.insert("PWV4", s4);
    }
    {
        QByteArray wave = header("PWAV", 20, 400);
        addBe32(&wave, 400);
        addBe32(&wave, 0x10000);
        QByteArray tiny = header("PWV2", 20, 100);
        addBe32(&tiny, 100);
        addBe32(&tiny, 0x10000);
        for (int i = 0; i < 400; ++i) {
            const auto [first, end] = window(i, 400);
            const double top = *std::max_element(rms.cbegin() + first, rms.cbegin() + end);
            const int h = top <= 0 ? 0 : clampRound(0.1726 * top - 3.68, 31);
            const int w = top <= 0 ? 0 : clampRound(5.63 - 0.0181 * top, 7);
            wave.append(static_cast<char>(h | w << 5));
        }
        for (int i = 0; i < 100; ++i) {
            const auto [first, end] = window(i, 100);
            double sum = 0;
            for (int k = first; k < end; ++k) {
                sum += rms[k];
            }
            tiny.append(static_cast<char>(sum <= 0 ? 0 : clampRound(0.1222 * sum / (end - first) + 1.95, 15)));
        }
        out.insert("PWAV", wave);
        out.insert("PWV2", tiny);
    }
    {
        // Three values that change from song to song (meaning unknown); typical ones.
        QByteArray s("PWVC");
        addBe32(&s, 14);
        addBe32(&s, 20);
        addBe16(&s, 0);
        addBe16(&s, 0x50);
        addBe16(&s, 0x64);
        addBe16(&s, 0x64);
        out.insert("PWVC", s);
    }
    return out;
}

// The beat grid of FLXXX3 as rekordbox writes it: every beat (ms, bpm).
QList<std::pair<quint32, double>> beatsOf(const QByteArray& data,
        const QString& version,
        int sampleRate,
        qint64 durationMs) {
    QList<std::pair<quint32, double>> out;
    if (data.isEmpty() || sampleRate <= 0 || durationMs <= 0) {
        return out;
    }
    const auto rate = audio::SampleRate(sampleRate);
    const BeatsPointer pBeats = Beats::fromByteArray(rate, version, QString(), data);
    if (!pBeats) {
        return out;
    }
    const double endFrame = static_cast<double>(durationMs) * sampleRate / 1000.0;
    auto it = pBeats->iteratorFrom(audio::FramePos(0));
    for (int guard = 0; guard < 20000; ++guard, ++it) {
        const double frame = (*it).value();
        if (frame >= endFrame) {
            break;
        }
        const double length = it.beatLengthFrames();
        const double bpm = length > 0 ? 60.0 * sampleRate / length : 0.0;
        out.append({static_cast<quint32>(std::lround(frame * 1000.0 / sampleRate)), bpm});
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Files

QString safeName(QString name, const QString& fallback) {
    name = name.trimmed();
    for (QChar& c : name) {
        if (c.unicode() < 0x20 || QStringLiteral("<>:\"/\\|?*").contains(c)) {
            c = QLatin1Char('_');
        }
    }
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' '))) {
        name.chop(1);
    }
    if (name.size() > 80) {
        name = name.left(80).trimmed();
    }
    return name.isEmpty() ? fallback : name;
}

bool copyFile(const QString& from, const QString& to, QString* pError) {
    QDir().mkpath(QFileInfo(to).absolutePath());
    const QString part = to + QStringLiteral(".part");
    QFile::remove(part);
    if (!QFile::copy(from, part)) {
        *pError = QStringLiteral("Cannot copy %1").arg(QFileInfo(from).fileName());
        return false;
    }
    QFile::remove(to);
    if (!QFile::rename(part, to)) {
        QFile::remove(part);
        *pError = QStringLiteral("Cannot write %1").arg(to);
        return false;
    }
    return true;
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    file.write(bytes);
    return file.commit();
}

QString withSuffix(const QString& path, const QString& suffix) {
    const int dot = static_cast<int>(path.lastIndexOf(QLatin1Char('.')));
    return (dot > 0 ? path.left(dot) : path) + QLatin1Char('.') + suffix;
}

// The cover of a song as rekordbox writes it: <name>.jpg (80 x 80) and <name>_m.jpg (240 x 240).
// The same picture is written once (by its content). Path on the target, or empty.
QString writeArtwork(const QString& source, const QDir& target, QJsonObject* pManifest) {
    // A temporary track (not through the global track cache: also in a worker thread, also
    // without a library).
    const QImage cover = CoverArtUtils::extractEmbeddedCover(Track::newTemporary(source));
    if (cover.isNull()) {
        return QString();
    }
    const auto jpeg = [&cover](int size) {
        QImage image = cover.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        image = image.copy((image.width() - size) / 2, (image.height() - size) / 2, size, size)
                        .convertToFormat(QImage::Format_RGB888);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "JPG", 90);
        return bytes;
    };
    const QByteArray big = jpeg(240);
    if (big.isEmpty()) {
        return QString();
    }
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(big, QCryptographicHash::Md5).toHex());
    QJsonObject known = pManifest->value(QStringLiteral("artwork")).toObject();
    QString path = known.value(hash).toString();
    if (!path.isEmpty() && QFileInfo::exists(target.filePath(path.mid(1)))) {
        return path;
    }
    if (path.isEmpty()) {
        const int number = std::max(1, pManifest->value(QStringLiteral("nextArtwork")).toInt());
        pManifest->insert(QStringLiteral("nextArtwork"), number + 1);
        path = QStringLiteral("/PIONEER/Artwork/%1/a%2.jpg")
                       .arg((number - 1) / 1000 + 1, 5, 10, QLatin1Char('0'))
                       .arg(number);
        known.insert(hash, path);
        pManifest->insert(QStringLiteral("artwork"), known);
    }
    const QString smallPath = target.filePath(path.mid(1));
    if (!writeFile(smallPath, jpeg(80)) || !writeFile(smallPath.chopped(4) + QStringLiteral("_m.jpg"), big)) {
        return QString();
    }
    return path;
}


#ifdef FLXXX3_CDJ_LIBRARY_PLUS
// ---------------------------------------------------------------------------------------------
// exportLibrary.db ("Device Library Plus" / "One Library", CDJ-3000X, OPUS-QUAD, XDJ-AZ, ...):
// SQLite, encrypted with SQLCipher 4. The key is the same on every stick (publicly known, see
// the projects pyrekordbox and rbox). rekordbox leaves the cue table empty (the players read
// the cues from the analysis files), and so does this.

const char kLibraryPlusKeyPragma[] =
        "PRAGMA cipher='sqlcipher'; PRAGMA legacy=4; "
        "PRAGMA key='r8gddnr4k847830ar6cqzbkk0el6qytmb3trbbx805jm74vez64i5o8fnrqryqls';";

// The tables as rekordbox 7.3 creates them.
const char* const kLibraryPlusSchema[] = {
        "CREATE TABLE content(content_id integer primary key, title varchar, titleForSearch varchar, subtitle varchar, bpmx100 integer, length integer, trackNo integer, discNo integer, artist_id_artist integer, artist_id_remixer integer, artist_id_originalArtist integer, artist_id_composer integer, artist_id_lyricist integer, album_id integer, genre_id integer, label_id integer, key_id integer, color_id integer, image_id integer, djComment varchar, rating integer, releaseYear integer, releaseDate varchar, dateCreated varchar, dateAdded varchar, path varchar, fileName varchar, fileSize integer, fileType integer, bitrate integer, bitDepth integer, samplingRate integer, isrc varchar, djPlayCount integer, isHotCueAutoLoadOn integer, isKuvoDeliverStatusOn integer, kuvoDeliveryComment varchar, masterDbId integer, masterContentId integer, analysisDataFilePath varchar, analysedBits integer, contentLink integer, hasModified integer, cueUpdateCount integer, analysisDataUpdateCount integer, informationUpdateCount integer)",
        "CREATE TABLE genre(genre_id integer primary key, name varchar)",
        "CREATE TABLE artist(artist_id integer primary key, name varchar, nameForSearch varchar)",
        "CREATE TABLE album(album_id integer primary key, name varchar, artist_id integer, image_id integer, isComplation integer, nameForSearch varchar)",
        "CREATE TABLE label(label_id integer primary key, name varchar)",
        "CREATE TABLE key(key_id integer primary key, name varchar)",
        "CREATE TABLE color(color_id integer primary key, name varchar)",
        "CREATE TABLE playlist(playlist_id integer primary key, sequenceNo integer, name varchar, image_id integer, attribute integer, playlist_id_parent integer)",
        "CREATE TABLE playlist_content(playlist_id integer, content_id integer, sequenceNo integer)",
        "CREATE TABLE hotCueBankList(hotCueBankList_id integer primary key, sequenceNo integer, name varchar, image_id integer, attribute integer, hotCueBankList_id_parent integer)",
        "CREATE TABLE hotCueBankList_cue(hotCueBankList_id integer, cue_id integer, sequenceNo integer)",
        "CREATE TABLE history(history_id integer primary key, sequenceNo integer, name varchar, attribute integer, history_id_parent integer)",
        "CREATE TABLE history_content(history_id integer, content_id integer, sequenceNo integer)",
        "CREATE TABLE image(image_id integer primary key, path varchar)",
        "CREATE TABLE cue(cue_id integer primary key, content_id integer, kind integer, colorTableIndex integer, cueComment varchar, isActiveLoop integer, beatLoopNumerator integer, beatLoopDenominator integer, inUsec integer, outUsec integer, in150FramePerSec integer, out150FramePerSec integer, inMpegFrameNumber integer, outMpegFrameNumber integer, inMpegAbs integer, outMpegAbs integer, inDecodingStartFramePosition integer, outDecodingStartFramePosition integer, inFileOffsetInBlock integer, OutFileOffsetInBlock integer, inNumberOfSampleInBlock integer, outNumberOfSampleInBlock integer)",
        "CREATE TABLE menuItem(menuItem_id integer primary key, kind integer, name varchar)",
        "CREATE TABLE category(category_id integer primary key, menuItem_id integer, sequenceNo integer, isVisible integer)",
        "CREATE TABLE sort(sort_id integer primary key, menuItem_id integer, sequenceNo integer, isVisible integer, isSelectedAsSubColumn integer)",
        "CREATE TABLE property(deviceName varchar, dbVersion varchar, numberOfContents integer, createdDate varchar, backGroundColorType integer, myTagMasterDBID integer, appName varchar, appVersion varchar)",
        "CREATE TABLE recommendedLike(content_id_1 integer, content_id_2 integer, rating integer, createdDate integer)",
        "CREATE TABLE myTag(myTag_id integer primary key, sequenceNo integer, name varchar, attribute integer, myTag_id_parent integer)",
        "CREATE TABLE myTag_content(myTag_id integer, content_id integer)",
        "CREATE INDEX index_playlist_content_playlist_id on playlist_content(playlist_id)",
        "CREATE INDEX index_myTag_content_myTag_id on myTag_content(myTag_id)",
        "CREATE INDEX index_myTag_content_content_id on myTag_content(content_id)",
        "CREATE INDEX index_hotCueBankList_cue_hotCueBankList_id on hotCueBankList_cue(hotCueBankList_id)",
};

// Menus and sorting of the browser, colours: the same on every stick.
const char* const kLibraryPlusFixedRows[] = {
        "INSERT INTO menuItem VALUES (1, 128, char(65530) || 'GENRE' || char(65531))",
        "INSERT INTO menuItem VALUES (2, 129, char(65530) || 'ARTIST' || char(65531))",
        "INSERT INTO menuItem VALUES (3, 130, char(65530) || 'ALBUM' || char(65531))",
        "INSERT INTO menuItem VALUES (4, 131, char(65530) || 'TRACK' || char(65531))",
        "INSERT INTO menuItem VALUES (5, 133, char(65530) || 'BPM' || char(65531))",
        "INSERT INTO menuItem VALUES (6, 134, char(65530) || 'RATING' || char(65531))",
        "INSERT INTO menuItem VALUES (7, 135, char(65530) || 'YEAR' || char(65531))",
        "INSERT INTO menuItem VALUES (8, 136, char(65530) || 'REMIXER' || char(65531))",
        "INSERT INTO menuItem VALUES (9, 137, char(65530) || 'LABEL' || char(65531))",
        "INSERT INTO menuItem VALUES (10, 138, char(65530) || 'ORIGINAL ARTIST' || char(65531))",
        "INSERT INTO menuItem VALUES (11, 139, char(65530) || 'KEY' || char(65531))",
        "INSERT INTO menuItem VALUES (12, 141, char(65530) || 'CUE' || char(65531))",
        "INSERT INTO menuItem VALUES (13, 142, char(65530) || 'COLOR' || char(65531))",
        "INSERT INTO menuItem VALUES (14, 146, char(65530) || 'TIME' || char(65531))",
        "INSERT INTO menuItem VALUES (15, 147, char(65530) || 'BITRATE' || char(65531))",
        "INSERT INTO menuItem VALUES (16, 148, char(65530) || 'FILE NAME' || char(65531))",
        "INSERT INTO menuItem VALUES (17, 132, char(65530) || 'PLAYLIST' || char(65531))",
        "INSERT INTO menuItem VALUES (18, 152, char(65530) || 'HOT CUE BANK' || char(65531))",
        "INSERT INTO menuItem VALUES (19, 149, char(65530) || 'HISTORY' || char(65531))",
        "INSERT INTO menuItem VALUES (20, 145, char(65530) || 'SEARCH' || char(65531))",
        "INSERT INTO menuItem VALUES (21, 150, char(65530) || 'COMMENTS' || char(65531))",
        "INSERT INTO menuItem VALUES (22, 140, char(65530) || 'DATE ADDED' || char(65531))",
        "INSERT INTO menuItem VALUES (23, 151, char(65530) || 'DJ PLAY COUNT' || char(65531))",
        "INSERT INTO menuItem VALUES (24, 144, char(65530) || 'FOLDER' || char(65531))",
        "INSERT INTO menuItem VALUES (25, 161, char(65530) || 'DEFAULT' || char(65531))",
        "INSERT INTO menuItem VALUES (26, 162, char(65530) || 'ALPHABET' || char(65531))",
        "INSERT INTO menuItem VALUES (27, 170, char(65530) || 'MATCHING' || char(65531))",
        "INSERT INTO category VALUES (1, 1, 0, 0)",
        "INSERT INTO category VALUES (2, 2, 1, 1)",
        "INSERT INTO category VALUES (3, 3, 0, 0)",
        "INSERT INTO category VALUES (4, 4, 2, 1)",
        "INSERT INTO category VALUES (5, 17, 4, 1)",
        "INSERT INTO category VALUES (6, 5, 0, 0)",
        "INSERT INTO category VALUES (7, 6, 0, 0)",
        "INSERT INTO category VALUES (8, 7, 0, 0)",
        "INSERT INTO category VALUES (9, 8, 0, 0)",
        "INSERT INTO category VALUES (10, 9, 0, 0)",
        "INSERT INTO category VALUES (11, 10, 0, 0)",
        "INSERT INTO category VALUES (12, 11, 3, 1)",
        "INSERT INTO category VALUES (15, 13, 0, 0)",
        "INSERT INTO category VALUES (17, 24, 8, 1)",
        "INSERT INTO category VALUES (18, 20, 6, 1)",
        "INSERT INTO category VALUES (19, 14, 0, 0)",
        "INSERT INTO category VALUES (20, 15, 0, 0)",
        "INSERT INTO category VALUES (21, 16, 0, 0)",
        "INSERT INTO category VALUES (22, 19, 5, 1)",
        "INSERT INTO category VALUES (23, 18, 0, 0)",
        "INSERT INTO category VALUES (26, 27, 7, 1)",
        "INSERT INTO category VALUES (27, 22, 9, 1)",
        "INSERT INTO sort VALUES (0, 25, 1, 1, 0)",
        "INSERT INTO sort VALUES (1, 26, 2, 1, 0)",
        "INSERT INTO sort VALUES (2, 2, 3, 1, 0)",
        "INSERT INTO sort VALUES (3, 3, 4, 1, 0)",
        "INSERT INTO sort VALUES (4, 5, 5, 1, 0)",
        "INSERT INTO sort VALUES (5, 6, 6, 1, 0)",
        "INSERT INTO sort VALUES (6, 1, 0, 0, 0)",
        "INSERT INTO sort VALUES (7, 21, 0, 0, 0)",
        "INSERT INTO sort VALUES (8, 14, 0, 0, 0)",
        "INSERT INTO sort VALUES (9, 8, 0, 0, 0)",
        "INSERT INTO sort VALUES (10, 9, 0, 0, 0)",
        "INSERT INTO sort VALUES (11, 10, 0, 0, 0)",
        "INSERT INTO sort VALUES (12, 11, 7, 1, 0)",
        "INSERT INTO sort VALUES (13, 15, 0, 0, 0)",
        "INSERT INTO sort VALUES (15, 13, 0, 0, 0)",
        "INSERT INTO sort VALUES (16, 23, 0, 0, 0)",
        "INSERT INTO sort VALUES (17, 22, 0, 0, 0)",
        "INSERT INTO color VALUES (1, 'Pink')",
        "INSERT INTO color VALUES (2, 'Red')",
        "INSERT INTO color VALUES (3, 'Orange')",
        "INSERT INTO color VALUES (4, 'Yellow')",
        "INSERT INTO color VALUES (5, 'Green')",
        "INSERT INTO color VALUES (6, 'Aqua')",
        "INSERT INTO color VALUES (7, 'Blue')",
        "INSERT INTO color VALUES (8, 'Purple')",
};

class PlusDb {
  public:
    ~PlusDb() {
        if (m_pDb) {
            sqlite3_close(m_pDb);
        }
    }
    bool open(const QString& path) {
        return sqlite3_open_v2(QDir::toNativeSeparators(path).toUtf8().constData(),
                       &m_pDb,
                       SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                       nullptr) == SQLITE_OK;
    }
    bool exec(const char* sql) {
        char* pMessage = nullptr;
        if (sqlite3_exec(m_pDb, sql, nullptr, nullptr, &pMessage) != SQLITE_OK) {
            m_error = pMessage ? QString::fromUtf8(pMessage) : QStringLiteral("SQL error");
            sqlite3_free(pMessage);
            return false;
        }
        return true;
    }
    // Inserts one row: values are int (qint64/int/quint32) or QString.
    bool insert(const char* sql, const QVariantList& values) {
        sqlite3_stmt* pStmt = nullptr;
        if (sqlite3_prepare_v2(m_pDb, sql, -1, &pStmt, nullptr) != SQLITE_OK) {
            m_error = QString::fromUtf8(sqlite3_errmsg(m_pDb));
            return false;
        }
        for (int i = 0; i < values.size(); ++i) {
            const QVariant& value = values[i];
            if (value.typeId() == QMetaType::QString) {
                const QByteArray utf8 = value.toString().toUtf8();
                sqlite3_bind_text(pStmt, i + 1, utf8.constData(), static_cast<int>(utf8.size()), SQLITE_TRANSIENT);
            } else {
                sqlite3_bind_int64(pStmt, i + 1, value.toLongLong());
            }
        }
        const bool ok = sqlite3_step(pStmt) == SQLITE_DONE;
        if (!ok) {
            m_error = QString::fromUtf8(sqlite3_errmsg(m_pDb));
        }
        sqlite3_finalize(pStmt);
        return ok;
    }
    QString error() const {
        return m_error;
    }
    void close() {
        if (m_pDb) {
            sqlite3_close(m_pDb);
            m_pDb = nullptr;
        }
    }

  private:
    sqlite3* m_pDb = nullptr;
    QString m_error;
};

QString writeLibraryPlusFile(const Model& model, const QString& path) {
    const QString temp = path + QStringLiteral(".new");
    for (const QString& suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
        QFile::remove(temp + suffix);
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    {
        PlusDb db;
        if (!db.open(temp) || !db.exec(kLibraryPlusKeyPragma)) {
            return QStringLiteral("exportLibrary.db cannot be created: ") + db.error();
        }
        for (const char* sql : kLibraryPlusSchema) {
            if (!db.exec(sql)) {
                return QStringLiteral("exportLibrary.db: ") + db.error();
            }
        }
        db.exec("BEGIN");
        for (const char* sql : kLibraryPlusFixedRows) {
            if (!db.exec(sql)) {
                return QStringLiteral("exportLibrary.db: ") + db.error();
            }
        }
        const auto names = [&db](const char* sql, const NameIds& ids, bool search) {
            for (int i = 0; i < ids.names.size(); ++i) {
                QVariantList values{i + 1, ids.names[i]};
                if (search) {
                    values.append(QString());
                }
                if (!db.insert(sql, values)) {
                    return false;
                }
            }
            return true;
        };
        bool ok = names("INSERT INTO artist VALUES (?, ?, ?)", model.artists, true) &&
                names("INSERT INTO genre VALUES (?, ?)", model.genres, false) &&
                names("INSERT INTO label VALUES (?, ?)", model.labels, false) &&
                names("INSERT INTO key VALUES (?, ?)", model.keys, false) &&
                names("INSERT INTO image VALUES (?, ?)", model.images, false);
        for (int i = 0; ok && i < model.albums.names.size(); ++i) {
            ok = db.insert("INSERT INTO album VALUES (?, ?, 0, 0, 0, '')",
                    {i + 1, model.albums.names[i]});
        }
        for (int i = 0; ok && i < model.tracks.size(); ++i) {
            const QJsonObject& t = model.tracks[i];
            const Model::Ids& ids = model.ids[i];
            const QString trackPath = t.value(QStringLiteral("path")).toString();
            const QByteArray hash = QCryptographicHash::hash(trackPath.toUtf8(), QCryptographicHash::Md5);
            const qint64 contentHash = (qint64(quint8(hash[0])) << 24) | (qint64(quint8(hash[1])) << 16) |
                    (qint64(quint8(hash[2])) << 8) | qint64(quint8(hash[3]));
            const QString added = t.value(QStringLiteral("dateAdded")).toString();
            ok = db.insert(
                    "INSERT INTO content VALUES (?, ?, '', '', ?, ?, 0, 0, ?, ?, 0, ?, 0, ?, ?, ?, ?, "
                    "?, ?, ?, ?, ?, '', ?, ?, ?, ?, ?, ?, ?, ?, ?, '', ?, 1, 1, '', 0, ?, ?, 41, "
                    "788224, 0, 0, 0, 0)",
                    {i + 1,
                            t.value(QStringLiteral("title")).toString(),
                            static_cast<qint64>(std::lround(t.value(QStringLiteral("bpm")).toDouble() * 100)),
                            static_cast<qint64>(std::lround(t.value(QStringLiteral("durationMs")).toDouble() / 1000)),
                            ids.artist,
                            ids.remixer,
                            ids.composer,
                            ids.album,
                            ids.genre,
                            ids.label,
                            ids.key,
                            t.value(QStringLiteral("color")).toInt(),
                            ids.image,
                            t.value(QStringLiteral("comment")).toString(),
                            std::clamp(t.value(QStringLiteral("rating")).toInt(), 0, 5),
                            t.value(QStringLiteral("year")).toInt(),
                            added,
                            added,
                            trackPath,
                            QFileInfo(trackPath).fileName(),
                            static_cast<qint64>(t.value(QStringLiteral("fileSize")).toDouble()),
                            fileType(trackPath),
                            t.value(QStringLiteral("bitrate")).toInt(),
                            t.value(QStringLiteral("depth")).toInt(),
                            t.value(QStringLiteral("sampleRate")).toInt(),
                            t.value(QStringLiteral("playCount")).toInt(),
                            contentHash,
                            t.value(QStringLiteral("anlz")).toString()});
        }
        for (int i = 0; ok && i < model.nodes.size(); ++i) {
            const auto& node = model.nodes[i];
            ok = db.insert("INSERT INTO playlist VALUES (?, ?, ?, 0, ?, ?)",
                    {node.id, node.sort, node.name, node.folder ? 1 : 0, node.parent});
        }
        for (int i = 0; ok && i < model.entries.size(); ++i) {
            const auto& entry = model.entries[i];
            ok = db.insert("INSERT INTO playlist_content VALUES (?, ?, ?)",
                    {entry.list, entry.track, entry.index});
        }
        if (ok) {
            ok = db.insert("INSERT INTO property VALUES ('', '1000', ?, ?, 0, 0, 'FLXXX3', '70300')",
                    {static_cast<qint64>(model.tracks.size()),
                            QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"))});
        }
        if (!ok || !db.exec("COMMIT") || !db.exec("PRAGMA journal_mode=WAL")) {
            return QStringLiteral("exportLibrary.db: ") + db.error();
        }
        db.close();
    }
    // An old one away, with what SQLite kept next to it (a -shm of the old file does not fit
    // the new one).
    for (const QString& suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
        QFile::remove(path + suffix);
    }
    if (!QFile::rename(temp, path)) {
        return QStringLiteral("exportLibrary.db cannot be written.");
    }
    return QString();
}

// exportLibrary.db and exportSyncCore.db: rekordbox keeps the state of the export twice. With
// the second one it finds what was changed on the players since (plays, cues); without it,
// it takes everything for changed and merges it into its own library (rekordbox 7.3 crashed
// on that).
QString writeLibraryPlusFiles(const Model& model, const QString& path) {
    const QString error = writeLibraryPlusFile(model, path);
    if (!error.isEmpty()) {
        return error;
    }
    return writeLibraryPlusFile(model,
            QFileInfo(path).absolutePath() + QStringLiteral("/exportSyncCore.db"));
}
#endif // FLXXX3_CDJ_LIBRARY_PLUS

} // namespace

CdjExport::Target CdjExport::targetKind(const QString& root) {
    const QDir dir(root);
    if (!QFileInfo::exists(dir.filePath(kPdb))) {
        return Target::Empty;
    }
    return QFileInfo::exists(dir.filePath(kManifest)) ? Target::Flxxx3 : Target::Rekordbox;
}

QByteArray CdjExport::buildPdb(const QByteArray& manifestJson) {
    const Model model = buildModel(manifestJson);

    QList<Table> tables(kNumTables);
    tables[kTracks].indexShift = true;
    tables[kArtists].indexShift = true;
    tables[kAlbums].indexShift = true;
    tables[kHistory].indexShift = true;
    for (int type : {kColors, kColumns, kTable17, kTable18}) {
        tables[type].fixed = true;
    }
    for (int i = 0; i < 8; ++i) {
        tables[kColors].rows.append(QByteArray(kColorRows[i], kColorRowsSize[i]));
    }
    for (int i = 0; i < 27; ++i) {
        tables[kColumns].rows.append(QByteArray(kColumnRows[i], kColumnRowsSize[i]));
    }
    for (int i = 0; i < 22; ++i) {
        tables[kTable17].rows.append(QByteArray(kTable17Rows[i], kTable17RowsSize[i]));
    }
    for (int i = 0; i < 17; ++i) {
        tables[kTable18].rows.append(QByteArray(kTable18Rows[i], kTable18RowsSize[i]));
    }
    for (int i = 0; i < model.tracks.size(); ++i) {
        const auto& ids = model.ids[i];
        tables[kTracks].rows.append(trackRow(model.tracks[i],
                static_cast<quint32>(i + 1),
                ids.artist,
                ids.album,
                ids.genre,
                ids.label,
                ids.remixer,
                ids.composer,
                ids.key,
                ids.image));
    }
    for (int i = 0; i < model.artists.names.size(); ++i) {
        QByteArray row;
        addLe16(&row, 0x60);
        addLe16(&row, 0);
        addLe32(&row, i + 1);
        row.append(static_cast<char>(0x03));
        row.append(static_cast<char>(0x0a));
        row.append(deviceString(model.artists.names[i]));
        tables[kArtists].rows.append(row);
    }
    for (int i = 0; i < model.albums.names.size(); ++i) {
        QByteArray row;
        addLe16(&row, 0x80);
        addLe16(&row, 0);
        addLe32(&row, 0);
        addLe32(&row, 0);
        addLe32(&row, i + 1);
        addLe32(&row, 0);
        row.append(static_cast<char>(0x03));
        row.append(static_cast<char>(0x16));
        row.append(deviceString(model.albums.names[i]));
        tables[kAlbums].rows.append(row);
    }
    const auto simple = [](const NameIds& names, Table* pTable, bool twice) {
        for (int i = 0; i < names.names.size(); ++i) {
            QByteArray row;
            addLe32(&row, i + 1);
            if (twice) {
                addLe32(&row, i + 1);
            }
            row.append(deviceString(names.names[i]));
            pTable->rows.append(row);
        }
    };
    simple(model.genres, &tables[kGenres], false);
    simple(model.labels, &tables[kLabels], false);
    simple(model.keys, &tables[kKeys], true);
    simple(model.images, &tables[kArtwork], false);

    for (const auto& node : model.nodes) {
        QByteArray row;
        addLe32(&row, node.parent);
        addLe32(&row, 0);
        addLe32(&row, node.sort);
        addLe32(&row, node.id);
        addLe32(&row, node.folder ? 1 : 0);
        row.append(deviceString(node.name));
        tables[kPlaylistTree].rows.append(row);
    }
    for (const auto& entry : model.entries) {
        QByteArray row;
        addLe32(&row, entry.index);
        addLe32(&row, entry.track);
        addLe32(&row, entry.list);
        tables[kPlaylistEntries].rows.append(row);
    }

    // Table 19 (rekordbox: the state of the export): the number of tracks and the day, the
    // texts right after the 12 bytes in front (rekordbox 7.3 crashed when they were 2 bytes
    // further back: it updates this row when the stick comes in).
    {
        QByteArray row;
        addLe16(&row, 0x280);
        addLe16(&row, 0);
        addLe32(&row, static_cast<quint32>(model.tracks.size()));
        addLe32(&row, 0);
        row.append(deviceString(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"))));
        row.append(static_cast<char>(0x19));
        row.append(static_cast<char>(0x1e));
        row.append(deviceString(QStringLiteral("1000")));
        row.append(deviceString(QString()));
        row.append(QByteArray(std::max(0, 40 - static_cast<int>(row.size())), '\0'));
        tables[kHistory].rows.append(row);
    }
    return writePdb(tables);
}

QString CdjExport::writeLibraryPlus(const QByteArray& manifestJson, const QString& path) {
#ifdef FLXXX3_CDJ_LIBRARY_PLUS
    return writeLibraryPlusFiles(buildModel(manifestJson), path);
#else
    Q_UNUSED(manifestJson);
    Q_UNUSED(path);
    return QStringLiteral("not available here");
#endif
}

QString CdjExport::looseKey(const QString& path) {
    return QDir::fromNativeSeparators(path).toLower();
}

CdjExport::Result CdjExport::run(const QString& dbPath,
        const QString& root,
        const QList<qint64>& playlistIds,
        const Progress& progress,
        const ListContents& contents) {
    Result result;
    const QDir target(root);
    if (root.isEmpty() || !target.exists()) {
        result.error = QStringLiteral("The target folder does not exist.");
        return result;
    }
    Database db;
    QString error;
    if (!db.open(dbPath, &error)) {
        result.error = QStringLiteral("Cannot open the library: ") + error;
        return result;
    }

    // The lists: chosen ones, of a chosen folder everything inside.
    const QList<Database::Playlist> all = db.playlists();
    QHash<qint64, Database::Playlist> byId;
    QHash<qint64, QList<Database::Playlist>> children;
    for (const auto& p : all) {
        byId.insert(p.id, p);
        children[p.parentId].append(p);
    }
    for (auto& list : children) {
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
            return a.seq < b.seq;
        });
    }
    QList<qint64> lists;
    QSet<qint64> listSet;
    std::function<void(qint64)> addList = [&](qint64 id) {
        const auto p = byId.value(id);
        if (p.id == 0) {
            return;
        }
        if (p.folder) {
            for (const auto& child : children.value(id)) {
                addList(child.id);
            }
        } else if (p.smartRules.isEmpty() && !listSet.contains(id)) {
            listSet.insert(id);
            lists.append(id);
        }
    };
    for (qint64 id : playlistIds) {
        addList(id);
    }
    if (lists.isEmpty()) {
        result.error = QStringLiteral("No playlist chosen (smart playlists cannot be exported).");
        return result;
    }

    // What is there already.
    QJsonObject manifest;
    const Target kind = targetKind(root);
    if (kind == Target::Flxxx3) {
        QFile file(target.filePath(kManifest));
        if (file.open(QIODevice::ReadOnly)) {
            manifest = QJsonDocument::fromJson(file.readAll()).object();
        }
    }
    QJsonObject tracks = manifest.value(QStringLiteral("tracks")).toObject();
    QJsonArray tree = manifest.value(QStringLiteral("tree")).toArray();
    QSet<QString> usedPaths;
    QSet<QString> usedAnlz;
    for (auto it = tracks.constBegin(); it != tracks.constEnd(); ++it) {
        const QJsonObject t = it.value().toObject();
        usedPaths.insert(t.value(QStringLiteral("path")).toString().toLower());
        usedAnlz.insert(t.value(QStringLiteral("anlz")).toString().toLower());
    }

    // The tracks of the chosen lists. Songs only in the music folders get ids below 0.
    QHash<QString, qint64> idOfPath;
    if (!contents.paths.isEmpty()) {
        QSqlQuery query(db.database());
        if (query.exec(QStringLiteral("SELECT track_id, path FROM track_files WHERE device = 'pc'"))) {
            while (query.next()) {
                idOfPath.insert(looseKey(query.value(1).toString()), query.value(0).toLongLong());
            }
        }
    }
    QHash<qint64, LooseTrack> looseOfId;
    QHash<QString, qint64> looseIds;
    QList<qint64> trackIds;
    QSet<qint64> trackSet;
    QHash<qint64, QList<qint64>> listTracks;
    for (qint64 list : std::as_const(lists)) {
        QList<qint64> ids;
        if (contents.paths.contains(list)) {
            for (const QString& path : contents.paths.value(list)) {
                const QString pathKey = looseKey(path);
                qint64 id = idOfPath.value(pathKey);
                if (id == 0 && contents.loose.contains(pathKey)) {
                    id = looseIds.value(pathKey);
                    if (id == 0) {
                        id = -(looseIds.size() + 1);
                        looseIds.insert(pathKey, id);
                        looseOfId.insert(id, contents.loose.value(pathKey));
                    }
                }
                if (id == 0) {
                    result.warnings.append(QStringLiteral("Not in the library: ") + path);
                    continue;
                }
                ids.append(id);
            }
        } else {
            ids = db.playlistTracks(list);
        }
        listTracks.insert(list, ids);
        for (qint64 id : ids) {
            if (!trackSet.contains(id)) {
                trackSet.insert(id);
                trackIds.append(id);
            }
        }
    }

    // Enough room? (songs not on the target yet)
    struct Job {
        qint64 id = 0;
        Database::Track track;
        QString source;
        QString dest; // "/Contents/..."
        bool copy = false;
    };
    QList<Job> jobs;
    qint64 needed = 0;
    QHash<qint64, QString> keyOfTrack;
    for (qint64 id : std::as_const(trackIds)) {
        const auto track = id < 0 ? std::optional<Database::Track>(looseOfId.value(id).track) : db.track(id);
        if (!track) {
            continue;
        }
        const QString source = id < 0 ? looseOfId.value(id).path : db.trackFile(id, QStringLiteral("pc"));
        if (source.isEmpty() || !QFileInfo::exists(source)) {
            result.warnings.append(QStringLiteral("Not found: %1 - %2").arg(track->artist, track->title));
            continue;
        }
        Job job;
        job.id = id;
        job.track = *track;
        job.source = source;
        const QString key = track->uuid;
        keyOfTrack.insert(id, key);
        const QJsonObject before = tracks.value(key).toObject();
        QString dest = before.value(QStringLiteral("path")).toString();
        const QFileInfo sourceInfo(source);
        if (dest.isEmpty()) {
            const QString folder = QStringLiteral("/Contents/") +
                    safeName(track->artist, QStringLiteral("UnknownArtist")) + QLatin1Char('/') +
                    safeName(track->album, QStringLiteral("UnknownAlbum")) + QLatin1Char('/');
            const QString base = safeName(sourceInfo.completeBaseName(), QStringLiteral("Track"));
            const QString suffix = sourceInfo.suffix();
            dest = folder + base + QLatin1Char('.') + suffix;
            for (int n = 2; usedPaths.contains(dest.toLower()); ++n) {
                dest = folder + base + QStringLiteral(" (%1).").arg(n) + suffix;
            }
            usedPaths.insert(dest.toLower());
        }
        job.dest = dest;
        const QFileInfo destInfo(target.filePath(dest.mid(1)));
        job.copy = !destInfo.exists() || destInfo.size() != sourceInfo.size();
        if (job.copy) {
            needed += sourceInfo.size();
        }
        jobs.append(job);
    }
    if (jobs.isEmpty()) {
        result.error = QStringLiteral("None of the songs was found on this computer.");
        return result;
    }
    const QStorageInfo storage(root);
    if (storage.isValid() && needed + 50 * 1024 * 1024 > storage.bytesAvailable()) {
        result.error = QStringLiteral("Not enough room: %1 GB needed, %2 GB free.")
                               .arg(needed / 1e9, 0, 'f', 1)
                               .arg(storage.bytesAvailable() / 1e9, 0, 'f', 1);
        return result;
    }

    // A library of rekordbox there: moved aside (nothing is deleted).
    if (kind == Target::Rekordbox) {
        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        const QString aside = QStringLiteral("PIONEER/rekordbox-before-flxxx3-") + stamp;
        if (!QDir(root).rename(QStringLiteral("PIONEER/rekordbox"), aside)) {
            result.error = QStringLiteral("Cannot move the rekordbox library on the target aside.");
            return result;
        }
        result.movedAside = aside;
        // Its covers too (the new ones get the same names).
        if (QFileInfo::exists(QDir(root).filePath(QStringLiteral("PIONEER/Artwork"))) &&
                !QDir(root).rename(QStringLiteral("PIONEER/Artwork"),
                        QStringLiteral("PIONEER/Artwork-before-flxxx3-") + stamp)) {
            result.warnings.append(QStringLiteral("The covers of rekordbox could not be moved aside."));
        }
    }

    const QString today = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    const int total = static_cast<int>(jobs.size()) + 1;
    int done = 0;
    for (const Job& job : std::as_const(jobs)) {
        const Database::Track& t = job.track;
        if (progress && !progress(done, total, t.artist.isEmpty() ? t.title : t.artist + QStringLiteral(" - ") + t.title)) {
            result.error = QStringLiteral("Stopped.");
            break;
        }
        ++done;
        if (job.copy) {
            if (!copyFile(job.source, target.filePath(job.dest.mid(1)), &error)) {
                result.warnings.append(error);
                continue;
            }
            ++result.copied;
        }
        const QString key = t.uuid;
        QJsonObject before = tracks.value(key).toObject();

        // The analysis files: next to the others of rekordbox, a folder of its own per song.
        QString anlz = before.value(QStringLiteral("anlz")).toString();
        if (anlz.isEmpty()) {
            const QByteArray hash = QCryptographicHash::hash(job.dest.toUtf8(), QCryptographicHash::Md5);
            for (int n = 0; anlz.isEmpty() || usedAnlz.contains(anlz.toLower()); ++n) {
                const quint32 a = (quint8(hash[n % 16]) + n) & 0xff;
                const quint32 b = (quint32(quint8(hash[4])) << 24 | quint32(quint8(hash[5])) << 16 |
                                          quint32(quint8(hash[6])) << 8 | quint8(hash[7])) +
                        static_cast<quint32>(n);
                anlz = QStringLiteral("/PIONEER/USBANLZ/P%1/%2/ANLZ0000.DAT")
                               .arg(QString::number(a, 16).toUpper().rightJustified(3, QLatin1Char('0')),
                                       QString::number(b, 16).toUpper().rightJustified(8, QLatin1Char('0')));
            }
            usedAnlz.insert(anlz.toLower());
        }

        QList<ExportCue> hotSmall; // A..C: the old players
        QList<ExportCue> hotMore;  // D..H
        QList<ExportCue> hotAll;
        QList<ExportCue> memory;
        const LooseTrack loose = looseOfId.value(job.id);
        for (const auto& cue : job.id < 0 ? loose.cues : db.cues(job.id)) {
            ExportCue c;
            c.timeMs = static_cast<quint32>(std::max<qint64>(0, std::llround(cue.positionMs)));
            c.loop = cue.lengthMs > 0;
            c.endMs = c.timeMs + static_cast<quint32>(std::llround(cue.lengthMs));
            c.name = cue.name;
            c.color = cue.color;
            if (cue.kind == Database::Cue::Kind::Hot && cue.slot >= 0 && cue.slot < 8) {
                c.hot = cue.slot + 1;
                hotAll.append(c);
                (cue.slot < 3 ? hotSmall : hotMore).append(c);
            } else if (cue.kind != Database::Cue::Kind::Hot) {
                memory.append(c);
            }
        }

        // Memory cues in the order of the song (as rekordbox).
        std::stable_sort(memory.begin(), memory.end(), [](const ExportCue& a, const ExportCue& b) {
            return a.timeMs < b.timeMs;
        });

        QString gridVersion = loose.gridVersion;
        QString gridOrigin = QStringLiteral("flxxx3");
        const QByteArray grid = job.id < 0 ? loose.grid : db.beatgrid(job.id, &gridVersion, &gridOrigin);
        QString rekordboxAnlz;
        if (job.id > 0) {
            QSqlQuery query(db.database());
            query.prepare(QStringLiteral(
                    "SELECT analysis_path FROM track_sources WHERE track_id = ? AND source = 'rekordbox'"));
            query.addBindValue(job.id);
            if (query.exec() && query.next()) {
                rekordboxAnlz = query.value(0).toString();
            }
        }
        const bool haveSource = !rekordboxAnlz.isEmpty() && QFileInfo::exists(rekordboxAnlz);
        // Grid of FLXXX3 (moved in FLXXX3, or not analysed by rekordbox): written new.
        const bool ownGrid = !grid.isEmpty() && (gridOrigin != QLatin1String("rekordbox") || !haveSource);
        const QList<std::pair<quint32, double>> beats = ownGrid
                ? beatsOf(grid, gridVersion, t.sampleRate, t.durationMs)
                : QList<std::pair<quint32, double>>();

        const QString destDat = target.filePath(anlz.mid(1));
        // Waveforms of FLXXX3 when rekordbox has none for the song.
        bool sourceWaveform = false;
        if (haveSource) {
            QFile file(withSuffix(rekordboxAnlz, QStringLiteral("EXT")));
            if (file.open(QIODevice::ReadOnly)) {
                QByteArray header;
                QList<Section> sections;
                parseAnlz(file.readAll(), &header, &sections);
                for (const auto& section : std::as_const(sections)) {
                    sourceWaveform = sourceWaveform || section.tag.startsWith("PWV");
                }
            }
        }
        QHash<QByteArray, QByteArray> ownWaveform;
        if (!sourceWaveform) {
            const QString waveformFile = contents.waveformFiles.value(looseKey(job.source));
            if (!waveformFile.isEmpty()) {
                ownWaveform = waveformSections(bandsOfWaveformFile(waveformFile, t.durationMs, t.sampleRate));
            }
        }
        bool waveform = false;
        double gridBpm = beats.isEmpty() ? 0.0 : beats.first().second;
        for (const QString& ext : {QStringLiteral("DAT"), QStringLiteral("EXT"), QStringLiteral("2EX")}) {
            const bool dat = ext == QLatin1String("DAT");
            const bool extFile = ext == QLatin1String("EXT");
            QByteArray header;
            QList<Section> sections;
            if (haveSource) {
                QFile file(withSuffix(rekordboxAnlz, ext));
                if (file.open(QIODevice::ReadOnly)) {
                    parseAnlz(file.readAll(), &header, &sections);
                }
            }
            const bool own = !ownWaveform.isEmpty();
            if (header.isEmpty()) {
                if (ext == QLatin1String("2EX") && !own) {
                    continue;
                }
                // The order of rekordbox.
                header = newAnlzHeader();
                sections.append(Section{"PPTH", QByteArray()});
                if (dat) {
                    // In every .DAT of rekordbox (for AIFF, WAV, FLAC only zeros).
                    sections.append(Section{"PVBR", QByteArray()});
                }
                if (dat && !beats.isEmpty()) {
                    sections.append(Section{"PQTZ", QByteArray()});
                }
                if (dat && own) {
                    sections.append(Section{"PWAV", QByteArray()});
                    sections.append(Section{"PWV2", QByteArray()});
                }
                if (extFile && own) {
                    sections.append(Section{"PWV3", QByteArray()});
                }
                if (dat || extFile) {
                    sections.append(Section{"PCOB", QByteArray()});
                }
                if (extFile) {
                    sections.append(Section{"PCO2", QByteArray()});
                }
                if (extFile && own) {
                    sections.append(Section{"PWV5", QByteArray()});
                    sections.append(Section{"PWV4", QByteArray()});
                }
                if (!dat && !extFile) {
                    sections.append(Section{"PWV7", QByteArray()});
                    sections.append(Section{"PWV6", QByteArray()});
                    sections.append(Section{"PWVC", QByteArray()});
                }
            }
            QList<QByteArray> out;
            bool cuesWritten = false;
            bool extendedWritten = false;
            bool gridWritten = false;
            for (const auto& section : std::as_const(sections)) {
                if (section.tag == "PPTH") {
                    out.append(pathSection(job.dest));
                } else if (section.tag == "PQTZ") {
                    if (!beats.isEmpty()) {
                        out.append(beatGridSection(beats));
                        gridWritten = true;
                    } else if (!section.bytes.isEmpty()) {
                        out.append(section.bytes);
                        // No tempo in FLXXX3: the one of the first beat of rekordbox.
                        if (gridBpm <= 0 && section.bytes.size() >= 32) {
                            gridBpm = ((quint8(section.bytes[26]) << 8) | quint8(section.bytes[27])) / 100.0;
                        }
                    }
                } else if (section.tag == "PQT2") {
                    if (beats.isEmpty()) {
                        out.append(section.bytes);
                    }
                } else if (section.tag == "PCOB") {
                    if (!cuesWritten) {
                        out.append(cueSection(1, dat ? hotSmall : hotMore));
                        out.append(cueSection(0, dat ? memory : QList<ExportCue>()));
                        cuesWritten = true;
                    }
                } else if (section.tag == "PCO2") {
                    if (!extendedWritten) {
                        out.append(extendedCueSection(1, hotAll));
                        out.append(extendedCueSection(0, memory));
                        extendedWritten = true;
                    }
                } else if (section.tag == "PVBR" && section.bytes.isEmpty()) {
                    QByteArray vbr("PVBR");
                    addBe32(&vbr, 16);
                    addBe32(&vbr, 16 + 1604);
                    addBe32(&vbr, 0);
                    out.append(vbr + QByteArray(1604, '\0'));
                } else if (section.bytes.isEmpty() && ownWaveform.contains(section.tag)) {
                    out.append(ownWaveform.value(section.tag));
                    waveform = true;
                } else {
                    if (section.tag.startsWith("PWV") || section.tag == "PWAV") {
                        waveform = true;
                    }
                    out.append(section.bytes);
                }
            }
            if (dat && !gridWritten && !beats.isEmpty()) {
                out.insert(std::min<qsizetype>(1, out.size()), beatGridSection(beats));
            }
            if (!writeFile(withSuffix(destDat, ext), assembleAnlz(header, out))) {
                result.warnings.append(QStringLiteral("Cannot write %1").arg(withSuffix(anlz, ext)));
            }
        }
        if (!waveform) {
            ++result.withoutWaveform;
        }

        QJsonObject record;
        record.insert(QStringLiteral("title"), t.title);
        record.insert(QStringLiteral("artist"), t.artist);
        record.insert(QStringLiteral("album"), t.album);
        record.insert(QStringLiteral("genre"), t.genre);
        record.insert(QStringLiteral("label"), t.label);
        record.insert(QStringLiteral("remixer"), t.remixer);
        record.insert(QStringLiteral("composer"), t.composer);
        record.insert(QStringLiteral("year"), t.year);
        record.insert(QStringLiteral("bpm"), t.bpm > 0 ? t.bpm : gridBpm);
        record.insert(QStringLiteral("key"), t.keyText);
        record.insert(QStringLiteral("durationMs"), static_cast<double>(t.durationMs));
        record.insert(QStringLiteral("rating"), t.rating);
        record.insert(QStringLiteral("comment"), t.comment);
        int color = 0;
        if (t.color.isValid()) {
            for (int i = 0; i < 8; ++i) {
                if (kTrackColors[i] == (t.color.toInt() & 0xffffff)) {
                    color = i + 1;
                }
            }
        }
        record.insert(QStringLiteral("color"), color);
        const QFileInfo destInfo(target.filePath(job.dest.mid(1)));
        const int type = fileType(job.dest);
        int bitrate = t.bitrate;
        int depth = 16;
        if ((type == 11 || type == 12) && t.sampleRate > 0 && bitrate > 0) {
            // Uncompressed: kbit/s = rate * depth * 2 channels.
            depth = static_cast<int>(std::lround(bitrate * 1000.0 / (t.sampleRate * 2.0)));
            if (depth != 16 && depth != 24 && depth != 32) {
                depth = 16;
            }
        }
        record.insert(QStringLiteral("bitrate"), bitrate);
        record.insert(QStringLiteral("sampleRate"), t.sampleRate);
        record.insert(QStringLiteral("depth"), depth);
        record.insert(QStringLiteral("fileSize"), static_cast<double>(destInfo.size()));
        record.insert(QStringLiteral("dateAdded"), t.dateAdded.isEmpty() ? today : t.dateAdded.left(10));
        record.insert(QStringLiteral("analyzed"), today);
        record.insert(QStringLiteral("playCount"), t.playCount);
        record.insert(QStringLiteral("path"), job.dest);
        record.insert(QStringLiteral("anlz"), anlz);
        const QString art = writeArtwork(job.source, target, &manifest);
        if (!art.isEmpty()) {
            record.insert(QStringLiteral("art"), art);
            ++result.withArtwork;
        }
        tracks.insert(key, record);
        ++result.tracks;
    }
    if (!result.error.isEmpty()) {
        return result;
    }

    // The lists into the tree (like in FLXXX3: the folders above them).
    for (qint64 list : std::as_const(lists)) {
        const auto p = byId.value(list);
        QStringList path;
        for (qint64 parent = p.parentId; parent != 0;) {
            const auto folder = byId.value(parent);
            if (folder.id == 0) {
                break;
            }
            path.prepend(folder.name);
            parent = folder.parentId;
        }
        QJsonArray keys;
        for (qint64 id : listTracks.value(list)) {
            const QString key = keyOfTrack.value(id);
            if (!key.isEmpty() && tracks.contains(key)) {
                keys.append(key);
            }
        }
        tree = insertList(tree, path, p.name, keys);
        ++result.playlists;
    }
    manifest.insert(QStringLiteral("format"), 1);
    manifest.insert(QStringLiteral("tracks"), tracks);
    manifest.insert(QStringLiteral("tree"), tree);
    manifest.insert(QStringLiteral("written"), QDateTime::currentDateTime().toString(Qt::ISODate));
    const QByteArray manifestJson = QJsonDocument(manifest).toJson(QJsonDocument::Indented);

    if (progress) {
        progress(done, total, QStringLiteral("export.pdb"));
    }
    if (!writeFile(target.filePath(kPdb), buildPdb(manifestJson)) ||
            !writeFile(target.filePath(kManifest), manifestJson)) {
        result.error = QStringLiteral("Cannot write the library onto the target.");
        return result;
    }
#ifdef FLXXX3_CDJ_LIBRARY_PLUS
    // The newer players (CDJ-3000X, OPUS-QUAD, XDJ-AZ) read exportLibrary.db.
    const QString plusError = writeLibraryPlus(manifestJson, target.filePath(kLibraryPlus));
    if (!plusError.isEmpty()) {
        result.warnings.append(plusError);
    }
#endif
    if (progress) {
        progress(total, total, QString());
    }
    return result;
}

} // namespace flxxx3db
} // namespace mixxx
