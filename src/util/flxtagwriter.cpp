#include "util/flxtagwriter.h"

#include <aifffile.h>
#include <apetag.h>
#include <commentsframe.h>
#include <flacfile.h>
#include <id3v1tag.h>
#include <id3v2header.h>
#include <id3v2tag.h>
#include <infotag.h>
#include <mp4file.h>
#include <mpegfile.h>
#include <opusfile.h>
#include <textidentificationframe.h>
#include <vorbisfile.h>
#include <wavfile.h>
#include <xiphcomment.h>

#include <QFile>
#include <QFileInfo>
#include <cstdlib>
#include <memory>

#include "track/taglib/trackmetadata_file.h"
#include "util/logger.h"
#include "util/safelywritablefile.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace {

const mixxx::Logger kLogger("FlxTagWriter");

enum class Kind {
    None,
    Mp3,
    Aiff,
    Wav,
    Flac,
    Mp4,
    Ogg,
    Opus,
};

Kind kindOf(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("mp3")) {
        return Kind::Mp3;
    } else if (suffix == QLatin1String("aif") || suffix == QLatin1String("aiff")) {
        return Kind::Aiff;
    } else if (suffix == QLatin1String("wav")) {
        return Kind::Wav;
    } else if (suffix == QLatin1String("flac")) {
        return Kind::Flac;
    } else if (suffix == QLatin1String("m4a") || suffix == QLatin1String("mp4")) {
        return Kind::Mp4;
    } else if (suffix == QLatin1String("ogg")) {
        return Kind::Ogg;
    } else if (suffix == QLatin1String("opus")) {
        return Kind::Opus;
    }
    return Kind::None;
}

TagLib::String toTag(const QString& text) {
    return TagLib::String(text.toUtf8().constData(), TagLib::String::UTF8);
}

QString fromTag(const TagLib::String& text) {
    return QString::fromUtf8(text.toCString(true));
}

// ---- ID3v2 (MP3, AIFF, WAV) ----
TagLib::ByteVector frameOf(const QString& field) {
    if (field == QLatin1String("title")) {
        return "TIT2";
    } else if (field == QLatin1String("artist")) {
        return "TPE1";
    } else if (field == QLatin1String("album")) {
        return "TALB";
    } else if (field == QLatin1String("genre")) {
        return "TCON";
    } else if (field == QLatin1String("year")) {
        return "TDRC"; // (TagLib makes TYER of it for ID3v2.3)
    }
    return {};
}

// The comment programs show: the one without a description (the others are of iTunes etc.).
TagLib::ID3v2::CommentsFrame* commentOf(TagLib::ID3v2::Tag* pTag) {
    for (auto* pFrame : pTag->frameList("COMM")) {
        auto* pComment = dynamic_cast<TagLib::ID3v2::CommentsFrame*>(pFrame);
        if (pComment && pComment->description().isEmpty()) {
            return pComment;
        }
    }
    return nullptr;
}

QString readId3v2(TagLib::ID3v2::Tag* pTag, const QString& field) {
    if (field == QLatin1String("comment")) {
        const auto* pComment = commentOf(pTag);
        return pComment ? fromTag(pComment->text()) : QString();
    }
    if (field == QLatin1String("genre")) {
        return fromTag(pTag->genre()); // (numbers as names)
    }
    const TagLib::ID3v2::FrameList frames = pTag->frameList(frameOf(field));
    return frames.isEmpty() ? QString() : fromTag(frames.front()->toString());
}

void writeId3v2(TagLib::ID3v2::Tag* pTag, const QString& field, const QString& value) {
    if (field == QLatin1String("comment")) {
        auto* pComment = commentOf(pTag);
        if (value.isEmpty()) {
            if (pComment) {
                pTag->removeFrame(pComment);
            }
            return;
        }
        if (!pComment) {
            pComment = new TagLib::ID3v2::CommentsFrame(TagLib::String::UTF16);
            pComment->setLanguage("eng");
            pTag->addFrame(pComment); // (belongs to the tag now)
        }
        pComment->setTextEncoding(TagLib::String::UTF16);
        pComment->setText(toTag(value));
        return;
    }
    const TagLib::ByteVector id = frameOf(field);
    pTag->removeFrames(id);
    if (!value.isEmpty()) {
        auto* pFrame = new TagLib::ID3v2::TextIdentificationFrame(id, TagLib::String::UTF16);
        pFrame->setText(toTag(value));
        pTag->addFrame(pFrame);
    }
}

// The version stays; a new tag becomes ID3v2.3 (every player and Windows read it).
TagLib::ID3v2::Version versionOf(TagLib::ID3v2::Tag* pTag, bool hadTag) {
    return hadTag && pTag->header() && pTag->header()->majorVersion() == 4 ? TagLib::ID3v2::v4
                                                                          : TagLib::ID3v2::v3;
}

// ---- all others ----
QString readPlain(const TagLib::Tag* pTag, const QString& field) {
    // The year as it is written there ("2018-03-23"): undo puts it back like that.
    if (field == QLatin1String("year")) {
        if (const auto* pXiph = dynamic_cast<const TagLib::Ogg::XiphComment*>(pTag)) {
            const auto& all = pXiph->fieldListMap();
            return all.contains("DATE") && !all["DATE"].isEmpty() ? fromTag(all["DATE"].front())
                                                                 : QString();
        }
        if (const auto* pMp4 = dynamic_cast<const TagLib::MP4::Tag*>(pTag)) {
            const auto list = pMp4->item("\251day").toStringList();
            return pMp4->contains("\251day") && !list.isEmpty() ? fromTag(list.front()) : QString();
        }
    }
    if (field == QLatin1String("title")) {
        return fromTag(pTag->title());
    } else if (field == QLatin1String("artist")) {
        return fromTag(pTag->artist());
    } else if (field == QLatin1String("album")) {
        return fromTag(pTag->album());
    } else if (field == QLatin1String("genre")) {
        return fromTag(pTag->genre());
    } else if (field == QLatin1String("comment")) {
        return fromTag(pTag->comment());
    } else if (field == QLatin1String("year")) {
        return pTag->year() > 0 ? QString::number(pTag->year()) : QString();
    }
    return {};
}

void writePlain(TagLib::Tag* pTag, const QString& field, const QString& value) {
    if (field == QLatin1String("year") && !value.isEmpty()) {
        if (auto* pXiph = dynamic_cast<TagLib::Ogg::XiphComment*>(pTag)) {
            pXiph->addField("DATE", toTag(value), true);
            return;
        }
        if (auto* pMp4 = dynamic_cast<TagLib::MP4::Tag*>(pTag)) {
            pMp4->setItem("\251day", TagLib::StringList(toTag(value)));
            return;
        }
    }
    if (field == QLatin1String("title")) {
        pTag->setTitle(toTag(value));
    } else if (field == QLatin1String("artist")) {
        pTag->setArtist(toTag(value));
    } else if (field == QLatin1String("album")) {
        pTag->setAlbum(toTag(value));
    } else if (field == QLatin1String("genre")) {
        pTag->setGenre(toTag(value));
    } else if (field == QLatin1String("comment")) {
        pTag->setComment(toTag(value));
    } else if (field == QLatin1String("year")) {
        pTag->setYear(value.left(4).toUInt());
    }
}

int lengthOf(const TagLib::File& file) {
    return file.audioProperties() ? file.audioProperties()->lengthInMilliseconds() : 0;
}

/// Opens `fileName` as `kind`; reads the fields into *pRead and the length into *pLength, then
/// writes them if `pWrite` is given. False: cannot be opened or saved.
bool openTags(const QString& fileName,
        Kind kind,
        const QMap<QString, QString>& fields,
        bool write,
        QMap<QString, QString>* pRead,
        int* pLength) {
    const auto id3v2 = [&](TagLib::ID3v2::Tag* pTag) {
        for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
            pRead->insert(it.key(), readId3v2(pTag, it.key()));
            if (write) {
                writeId3v2(pTag, it.key(), it.value());
            }
        }
    };
    const auto plain = [&](TagLib::Tag* pTag, bool read) {
        for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
            if (read) {
                pRead->insert(it.key(), readPlain(pTag, it.key()));
            }
            if (write) {
                writePlain(pTag, it.key(), it.value());
            }
        }
    };
    switch (kind) {
    case Kind::Mp3: {
        TagLib::MPEG::File file(TAGLIB_FILENAME_FROM_QSTRING(fileName));
        if (!file.isValid()) {
            return false;
        }
        *pLength = lengthOf(file);
        const bool hadTag = file.hasID3v2Tag();
        int tags = TagLib::MPEG::File::ID3v2;
        auto* pTag = file.ID3v2Tag(true);
        const auto version = versionOf(pTag, hadTag);
        id3v2(pTag);
        // The old kinds of tags only when the file has them.
        if (file.hasID3v1Tag()) {
            plain(file.ID3v1Tag(), false);
            tags |= TagLib::MPEG::File::ID3v1;
        }
        if (file.hasAPETag()) {
            plain(file.APETag(), false);
            tags |= TagLib::MPEG::File::APE;
        }
        return !write ||
                file.save(tags,
                        TagLib::File::StripNone,
                        version,
                        TagLib::File::DoNotDuplicate);
    }
    case Kind::Aiff: {
        TagLib::RIFF::AIFF::File file(TAGLIB_FILENAME_FROM_QSTRING(fileName));
        if (!file.isValid()) {
            return false;
        }
        *pLength = lengthOf(file);
        const auto version = versionOf(file.tag(), file.hasID3v2Tag());
        id3v2(file.tag());
        return !write || file.save(version);
    }
    case Kind::Wav: {
        TagLib::RIFF::WAV::File file(TAGLIB_FILENAME_FROM_QSTRING(fileName));
        if (!file.isValid()) {
            return false;
        }
        *pLength = lengthOf(file);
        // Into the kinds of tags the file has (none: ID3v2).
        const bool info = file.hasInfoTag();
        const bool id3 = file.hasID3v2Tag() || !info;
        const auto version = versionOf(file.ID3v2Tag(), file.hasID3v2Tag());
        if (id3) {
            id3v2(file.ID3v2Tag());
        }
        if (info) {
            plain(file.InfoTag(), !id3);
        }
        return !write ||
                file.save(id3 && info ? TagLib::RIFF::WAV::File::AllTags
                                : info ? TagLib::RIFF::WAV::File::Info
                                       : TagLib::RIFF::WAV::File::ID3v2,
                        TagLib::File::StripNone,
                        version);
    }
    case Kind::Flac: {
        TagLib::FLAC::File file(TAGLIB_FILENAME_FROM_QSTRING(fileName));
        if (!file.isValid()) {
            return false;
        }
        *pLength = lengthOf(file);
        plain(file.xiphComment(true), true);
        return !write || file.save();
    }
    case Kind::Mp4: {
        TagLib::MP4::File file(TAGLIB_FILENAME_FROM_QSTRING(fileName));
        if (!file.isValid() || !file.tag()) {
            return false;
        }
        *pLength = lengthOf(file);
        plain(file.tag(), true);
        return !write || file.save();
    }
    case Kind::Ogg: {
        TagLib::Ogg::Vorbis::File file(TAGLIB_FILENAME_FROM_QSTRING(fileName));
        if (!file.isValid() || !file.tag()) {
            return false;
        }
        *pLength = lengthOf(file);
        plain(file.tag(), true);
        return !write || file.save();
    }
    case Kind::Opus: {
        TagLib::Ogg::Opus::File file(TAGLIB_FILENAME_FROM_QSTRING(fileName));
        if (!file.isValid() || !file.tag()) {
            return false;
        }
        *pLength = lengthOf(file);
        plain(file.tag(), true);
        return !write || file.save();
    }
    case Kind::None:
        break;
    }
    return false;
}

} // namespace

bool flxTagsWritable(const QString& path) {
    return kindOf(path) != Kind::None;
}

FlxTagResult flxWriteTags(const QString& path, const QMap<QString, QString>& fields) {
    FlxTagResult result;
    const Kind kind = kindOf(path);
    const auto fail = [&](const QString& error) {
        result.error = error;
        kLogger.warning() << "tags not written:" << path << error;
        return result;
    };
    if (kind == Kind::None) {
        return fail(QStringLiteral("this kind of file has no tags FLXXX3 can write"));
    }
    if (!QFileInfo::exists(path)) {
        return fail(QStringLiteral("the file is not there"));
    }
    if (!QFileInfo(path).isWritable()) {
        return fail(QStringLiteral("the file is write-protected"));
    }
    mixxx::SafelyWritableFile copy(path, mixxx::SafelyWritableFile::SafetyMode::Edit);
    if (!copy.isReady()) {
        return fail(QStringLiteral("no copy could be made (is the disk full?)"));
    }
    int length = 0;
    if (!openTags(copy.fileName(), kind, fields, true, &result.before, &length)) {
        return fail(QStringLiteral("the tags cannot be written"));
    }
    // Look at the copy again before it takes the place of the file.
    QMap<QString, QString> now;
    int lengthNow = 0;
    if (!openTags(copy.fileName(), kind, fields, false, &now, &lengthNow) ||
            std::abs(lengthNow - length) > 1) {
        return fail(QStringLiteral("the changed file is not in order, the old one stays"));
    }
    for (auto it = fields.cbegin(); it != fields.cend(); ++it) {
        if (now.value(it.key()).trimmed() != it.value().trimmed()) {
            return fail(QStringLiteral("the %1 did not arrive in the file, the old one stays")
                                .arg(it.key()));
        }
    }
    if (!copy.commit()) {
        return fail(QStringLiteral("the file is in use by another program"));
    }
    result.ok = true;
    return result;
}
