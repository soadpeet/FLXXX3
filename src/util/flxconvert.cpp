#include "util/flxconvert.h"

#include <aifffile.h>
#include <attachedpictureframe.h>
#include <commentsframe.h>
#include <fileref.h>
#include <flacfile.h>
#include <id3v2header.h>
#include <id3v2tag.h>
#include <infotag.h>
#include <lame/lame.h>
#include <mpegfile.h>
#include <sndfile.h>
#include <textidentificationframe.h>
#include <tfilestream.h>
#include <tpropertymap.h>
#include <wavfile.h>
#include <xiphcomment.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "sources/soundsourceproxy.h"
#include "track/taglib/trackmetadata_file.h"
#include "track/track.h"
#include "util/flxdither.h"
#include "util/logger.h"
#include "util/samplebuffer.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace {

const mixxx::Logger kLogger("FlxConvert");

constexpr SINT kPiece = 16384;
constexpr int kMp3Bitrate = 320;
// The new file may be off by this much in the drop (MP3: the encoder changes a little).
constexpr double kCheckDb = 0.1;
constexpr double kCheckMp3Db = 0.5;

// ---- libsndfile on a QFile (names with any letters) ----

sf_count_t fileLength(void* pUser) {
    return static_cast<QFile*>(pUser)->size();
}
sf_count_t fileSeek(sf_count_t offset, int whence, void* pUser) {
    auto* const pFile = static_cast<QFile*>(pUser);
    const qint64 from = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? pFile->pos() : pFile->size();
    pFile->seek(std::max<qint64>(0, from + offset));
    return pFile->pos();
}
sf_count_t fileRead(void* pTo, sf_count_t count, void* pUser) {
    return std::max<qint64>(0, static_cast<QFile*>(pUser)->read(static_cast<char*>(pTo), count));
}
sf_count_t fileWrite(const void* pFrom, sf_count_t count, void* pUser) {
    return std::max<qint64>(
            0, static_cast<QFile*>(pUser)->write(static_cast<const char*>(pFrom), count));
}
sf_count_t fileTell(void* pUser) {
    return static_cast<QFile*>(pUser)->pos();
}
SF_VIRTUAL_IO kFileIo{fileLength, fileSeek, fileRead, fileWrite, fileTell};

// 16 bits stay 16, everything else without loss gets 24. Lossy files (MP3, M4A, OGG): 16.
int bitsOf(const QString& path) {
    const FlxLevelKind kind = flxLevelKind(path);
    if (kind == FlxLevelKind::None || kind == FlxLevelKind::Mp3) {
        return 16;
    }
    QFile file(path);
    SF_INFO info{};
    if (!file.open(QIODevice::ReadOnly)) {
        return 24;
    }
    SNDFILE* const pIn = sf_open_virtual(&kFileIo, SFM_READ, &info, &file);
    if (!pIn) {
        return 24;
    }
    sf_close(pIn);
    const int sub = info.format & SF_FORMAT_SUBMASK;
    return sub == SF_FORMAT_PCM_16 || sub == SF_FORMAT_PCM_S8 || sub == SF_FORMAT_PCM_U8 ? 16 : 24;
}

// ---- where the samples go ----

class Writer {
  public:
    virtual ~Writer() = default;
    // Interleaved, 1.0 = full scale.
    virtual bool write(const CSAMPLE* pSamples, SINT frames) = 0;
    virtual bool close() = 0;
};

class PcmWriter : public Writer {
  public:
    PcmWriter(QFile* pFile, FlxLevelKind kind, int rate, int channels, int bits, double gain)
            : m_channels(channels),
              m_shift(32 - bits),
              m_scale(std::ldexp(1.0, bits - 1)),
              m_gain(gain),
              m_dithered(std::abs(gain - 1.0) > 1e-9) {
        SF_INFO info{};
        info.samplerate = rate;
        info.channels = channels;
        info.format = (kind == FlxLevelKind::Aiff      ? SF_FORMAT_AIFF
                              : kind == FlxLevelKind::Wav ? SF_FORMAT_WAV
                                                          : SF_FORMAT_FLAC) |
                (bits == 16 ? SF_FORMAT_PCM_16 : SF_FORMAT_PCM_24);
        m_pOut = sf_open_virtual(&kFileIo, SFM_WRITE, &info, pFile);
        if (m_pOut && kind == FlxLevelKind::Flac) {
            double compression = 5.0 / 8.0; // the usual level
            sf_command(m_pOut, SFC_SET_COMPRESSION_LEVEL, &compression, sizeof(compression));
        }
    }
    ~PcmWriter() override {
        close();
    }
    bool isOpen() const {
        return m_pOut != nullptr;
    }
    bool write(const CSAMPLE* pSamples, SINT frames) override {
        const SINT count = frames * m_channels;
        m_buffer.resize(static_cast<size_t>(count));
        for (SINT i = 0; i < count; ++i) {
            double value = pSamples[i] * m_scale;
            // (Without a change of the loudness every sample comes out as it was.)
            if (m_dithered && value != 0.0) {
                value = value * m_gain + m_dither.next();
            }
            value = std::clamp(std::nearbyint(value), -m_scale, m_scale - 1.0);
            m_buffer[static_cast<size_t>(i)] = static_cast<int>(value) * (1 << m_shift);
        }
        return sf_writef_int(m_pOut, m_buffer.data(), frames) == frames;
    }
    bool close() override {
        return !m_pOut || sf_close(std::exchange(m_pOut, nullptr)) == 0;
    }

  private:
    SNDFILE* m_pOut = nullptr;
    const int m_channels;
    const int m_shift;
    const double m_scale;
    const double m_gain;
    const bool m_dithered;
    FlxDither m_dither;
    std::vector<int> m_buffer;
};

class Mp3Writer : public Writer {
  public:
    Mp3Writer(QFile* pFile, int rate, int channels, double gain)
            : m_pFile(pFile),
              m_channels(channels),
              m_gain(static_cast<CSAMPLE>(gain)),
              m_pLame(lame_init()) {
        if (!m_pLame) {
            return;
        }
        lame_set_in_samplerate(m_pLame, rate);
        lame_set_out_samplerate(m_pLame, outRate(rate));
        lame_set_num_channels(m_pLame, channels);
        lame_set_mode(m_pLame, channels == 1 ? MONO : JOINT_STEREO);
        lame_set_VBR(m_pLame, vbr_off);
        lame_set_brate(m_pLame, kMp3Bitrate);
        lame_set_quality(m_pLame, 2);
        lame_set_write_id3tag_automatic(m_pLame, 0);
        lame_set_bWriteVbrTag(m_pLame, 1); // length and silence at the ends, for players
        m_ok = lame_init_params(m_pLame) >= 0;
    }
    ~Mp3Writer() override {
        if (m_pLame) {
            lame_close(m_pLame);
        }
    }
    // MP3 knows 32, 44.1 and 48 kHz at 320 kbit/s.
    static int outRate(int rate) {
        if (rate == 32000 || rate == 44100 || rate == 48000) {
            return rate;
        }
        return rate > 48000 && rate % 48000 == 0 ? 48000 : 44100;
    }
    bool isOpen() const {
        return m_ok;
    }
    bool write(const CSAMPLE* pSamples, SINT frames) override {
        const auto count = static_cast<size_t>(frames * m_channels);
        m_samples.resize(count);
        for (size_t i = 0; i < count; ++i) {
            m_samples[i] = pSamples[i] * m_gain;
        }
        m_bytes.resize(static_cast<size_t>(frames) * 5 / 4 + 7200);
        const int size = static_cast<int>(m_bytes.size());
        const int samples = static_cast<int>(frames);
        const int got = m_channels == 1
                ? lame_encode_buffer_ieee_float(m_pLame,
                          m_samples.data(),
                          m_samples.data(),
                          samples,
                          m_bytes.data(),
                          size)
                : lame_encode_buffer_interleaved_ieee_float(
                          m_pLame, m_samples.data(), samples, m_bytes.data(), size);
        return put(got);
    }
    bool close() override {
        m_bytes.resize(7200);
        if (!put(lame_encode_flush(m_pLame, m_bytes.data(), static_cast<int>(m_bytes.size())))) {
            return false;
        }
        // The first frame was left empty for the length.
        const size_t size = lame_get_lametag_frame(m_pLame, m_bytes.data(), m_bytes.size());
        return size > 0 && size <= m_bytes.size() && m_pFile->seek(0) &&
                put(static_cast<int>(size)) && m_pFile->seek(m_pFile->size());
    }

  private:
    bool put(int count) {
        return count >= 0 &&
                m_pFile->write(reinterpret_cast<const char*>(m_bytes.data()), count) == count;
    }
    QFile* const m_pFile;
    const int m_channels;
    const CSAMPLE m_gain;
    lame_t m_pLame;
    bool m_ok = false;
    std::vector<float> m_samples;
    std::vector<unsigned char> m_bytes;
};

// ---- tags ----

// Belongs to the old file, not to the song.
bool isOfTheFile(const TagLib::ByteVector& id) {
    for (const char* pId : {"TLEN", "TSSE", "TENC", "TSIZ", "TFLT", "MLLT", "SEEK", "ASPI", "RVA2",
                 "RVAD", "EQU2", "EQUA", "RGAD", "ETCO", "SYTC", "RBUF"}) {
        if (id == pId) {
            return true;
        }
    }
    return false;
}
bool isOfTheFile(const TagLib::String& name) {
    const TagLib::String key = name.upper();
    return key.startsWith("REPLAYGAIN_") || key.startsWith("R128_") ||
            key.startsWith("COMMENT:ITUN") || key.startsWith("ITUN") || key == "ENCODER" ||
            key == "ENCODING" || key == "ENCODEDBY" || key == "LENGTH" || key == "TAGGING TIME" ||
            key == "WAVEFORMATEXTENSIBLE_CHANNEL_MASK";
}
bool isOfTheFile(TagLib::ID3v2::Frame* pFrame) {
    if (isOfTheFile(pFrame->frameID())) {
        return true;
    }
    if (const auto* pText =
                    dynamic_cast<TagLib::ID3v2::UserTextIdentificationFrame*>(pFrame)) {
        return isOfTheFile(pText->description());
    }
    if (const auto* pComment = dynamic_cast<TagLib::ID3v2::CommentsFrame*>(pFrame)) {
        return pComment->description().upper().startsWith("ITUN");
    }
    return false;
}

struct Tags {
    std::shared_ptr<TagLib::FileStream> pStream;
    std::shared_ptr<TagLib::File> pFile; // owns pId3, reads from pStream
    TagLib::ID3v2::Tag* pId3 = nullptr;  // MP3, AIFF, WAV
    TagLib::PropertyMap texts;
    TagLib::List<TagLib::VariantMap> pictures;
};

Tags readTags(const QString& path) {
    Tags tags;
    // Only to read: the songs of the user are not even opened for writing.
    tags.pStream = std::make_shared<TagLib::FileStream>(TAGLIB_FILENAME_FROM_QSTRING(path), true);
    const FlxLevelKind kind = flxLevelKind(path);
    if (!tags.pStream->isOpen()) {
        return tags;
    }
    if (kind == FlxLevelKind::Aiff) {
        const auto pFile = std::make_shared<TagLib::RIFF::AIFF::File>(tags.pStream.get());
        tags.pId3 = pFile->isValid() && pFile->hasID3v2Tag() ? pFile->tag() : nullptr;
        tags.pFile = pFile;
    } else if (kind == FlxLevelKind::Wav) {
        const auto pFile = std::make_shared<TagLib::RIFF::WAV::File>(tags.pStream.get());
        tags.pId3 = pFile->isValid() && pFile->hasID3v2Tag() ? pFile->ID3v2Tag() : nullptr;
        tags.pFile = pFile;
    } else if (kind == FlxLevelKind::Mp3) {
        const auto pFile = std::make_shared<TagLib::MPEG::File>(tags.pStream.get());
        tags.pId3 = pFile->isValid() && pFile->hasID3v2Tag() ? pFile->ID3v2Tag() : nullptr;
        tags.pFile = pFile;
    } else {
        // (A FileRef keeps its file for itself.)
        const auto pRef = std::make_shared<TagLib::FileRef>(tags.pStream.get());
        tags.pFile = std::shared_ptr<TagLib::File>(pRef, pRef->file());
    }
    if (!tags.pFile || !tags.pFile->isValid()) {
        return tags;
    }
    const TagLib::PropertyMap all = tags.pFile->properties();
    for (const auto& [key, values] : all) {
        if (!isOfTheFile(key)) {
            tags.texts.insert(key, values);
        }
    }
    // Some programs write the comment of a FLAC or OGG file under the other name.
    if (!tags.texts.contains("COMMENT") && tags.texts.contains("DESCRIPTION")) {
        tags.texts.insert("COMMENT", tags.texts.value("DESCRIPTION"));
        tags.texts.erase("DESCRIPTION");
    }
    tags.pictures = tags.pFile->complexProperties("PICTURE");
    return tags;
}

void fillId3(TagLib::ID3v2::Tag* pTo, const Tags& tags) {
    if (tags.pId3) {
        // Every frame as it is (stars, cues of other programs ...). They move into the new tag.
        // (Not a copy of the TagLib list: it would delete the frames when it goes.)
        std::vector<TagLib::ID3v2::Frame*> frames;
        for (auto* pFrame : tags.pId3->frameList()) {
            frames.push_back(pFrame);
        }
        for (auto* pFrame : frames) {
            if (!isOfTheFile(pFrame)) {
                tags.pId3->removeFrame(pFrame, false);
                pTo->addFrame(pFrame);
            }
        }
        return;
    }
    pTo->setProperties(tags.texts);
    // (Without a language some programs do not show the comment.)
    for (auto* pFrame : pTo->frameList("COMM")) {
        if (auto* pComment = dynamic_cast<TagLib::ID3v2::CommentsFrame*>(pFrame)) {
            pComment->setLanguage("eng");
        }
    }
    if (!tags.pictures.isEmpty()) {
        pTo->setComplexProperties("PICTURE", tags.pictures);
    }
}

bool writeTags(const QString& path, FlxLevelKind kind, const Tags& tags) {
    // 2.3 is what every player reads; 2.4 only when the old file has it.
    const auto version = tags.pId3 && tags.pId3->header()->majorVersion() == 4
            ? TagLib::ID3v2::v4
            : TagLib::ID3v2::v3;
    switch (kind) {
    case FlxLevelKind::Mp3: {
        TagLib::MPEG::File file(TAGLIB_FILENAME_FROM_QSTRING(path));
        if (!file.isValid()) {
            return false;
        }
        fillId3(file.ID3v2Tag(true), tags);
        return file.save(TagLib::MPEG::File::ID3v2,
                TagLib::File::StripOthers,
                version,
                TagLib::File::DoNotDuplicate);
    }
    case FlxLevelKind::Aiff: {
        TagLib::RIFF::AIFF::File file(TAGLIB_FILENAME_FROM_QSTRING(path));
        if (!file.isValid()) {
            return false;
        }
        fillId3(file.tag(), tags);
        return file.save(version);
    }
    case FlxLevelKind::Wav: {
        TagLib::RIFF::WAV::File file(TAGLIB_FILENAME_FROM_QSTRING(path));
        if (!file.isValid()) {
            return false;
        }
        TagLib::ID3v2::Tag* const pTag = file.ID3v2Tag();
        fillId3(pTag, tags);
        // Some programs only read the short texts of a WAV.
        TagLib::RIFF::Info::Tag* const pInfo = file.InfoTag();
        pInfo->setTitle(pTag->title());
        pInfo->setArtist(pTag->artist());
        pInfo->setAlbum(pTag->album());
        pInfo->setGenre(pTag->genre());
        pInfo->setYear(pTag->year());
        pInfo->setComment(pTag->comment());
        return file.save(TagLib::RIFF::WAV::File::AllTags, TagLib::File::StripNone, version);
    }
    case FlxLevelKind::Flac: {
        TagLib::FLAC::File file(TAGLIB_FILENAME_FROM_QSTRING(path));
        if (!file.isValid()) {
            return false;
        }
        TagLib::PropertyMap texts;
        for (const auto& [key, values] : tags.texts) {
            if (TagLib::Ogg::XiphComment::checkKey(key)) {
                texts.insert(key, values);
            }
        }
        file.xiphComment(true)->setProperties(texts);
        if (!tags.pictures.isEmpty()) {
            file.setComplexProperties("PICTURE", tags.pictures);
        }
        return file.save();
    }
    case FlxLevelKind::None:
        break;
    }
    return false;
}

// Title, artist and the number of pictures. (Several values may come out as one.)
bool sameSong(const Tags& before, const QString& path) {
    const Tags now = readTags(path);
    for (const char* pKey : {"TITLE", "ARTIST", "ALBUM", "COMMENT"}) {
        const TagLib::String old = before.texts.value(pKey).toString("/").stripWhiteSpace();
        const TagLib::String text = now.texts.value(pKey).toString("/").stripWhiteSpace();
        if (old != text) {
            kLogger.warning() << path << pKey << "was" << QString::fromStdWString(old.toWString())
                              << "is" << QString::fromStdWString(text.toWString());
            return false;
        }
    }
    if (before.pictures.size() != now.pictures.size()) {
        kLogger.warning() << path << "pictures:" << before.pictures.size() << "now"
                          << now.pictures.size();
        return false;
    }
    return true;
}

// Another file of the same kind: every byte but the loudness stays.
bool copyChanged(const QString& from, QFile* pTo, FlxLevelKind kind, double db, QString* pError) {
    QFile file(from);
    if (!file.open(QIODevice::ReadOnly)) {
        *pError = QStringLiteral("cannot be read");
        return false;
    }
    QByteArray bytes = file.readAll();
    if (bytes.size() != file.size()) {
        *pError = QStringLiteral("cannot be read");
        return false;
    }
    if (std::abs(db) > 1e-6) {
        bytes = flxChangeLevel(bytes, kind, db, pError);
        if (bytes.isEmpty()) {
            return false;
        }
    }
    if (pTo->write(bytes) != bytes.size()) {
        *pError = QStringLiteral("cannot be written: ") + pTo->errorString();
        return false;
    }
    return true;
}

} // namespace

QString flxSuffixOf(FlxLevelKind kind) {
    switch (kind) {
    case FlxLevelKind::Aiff:
        return QStringLiteral("aif");
    case FlxLevelKind::Wav:
        return QStringLiteral("wav");
    case FlxLevelKind::Flac:
        return QStringLiteral("flac");
    case FlxLevelKind::Mp3:
        return QStringLiteral("mp3");
    case FlxLevelKind::None:
        break;
    }
    return {};
}

FlxConvertResult flxConvert(const QString& from,
        const QString& to,
        FlxLevelKind kind,
        const FlxLevelResult& before,
        double db,
        const std::atomic<bool>* pStop) {
    FlxConvertResult result;
    const QString suffix = flxSuffixOf(kind);
    if (suffix.isEmpty()) {
        result.error = QStringLiteral("no format chosen");
        return result;
    }
    const QFileInfo target(to);
    // (Twice: another thread may be making the same folder.)
    const QString folder = target.absolutePath();
    if (!QDir().mkpath(folder) && !QDir().mkpath(folder) && !QFileInfo(folder).isDir()) {
        result.error = QStringLiteral("the folder cannot be made: ") + target.absolutePath();
        return result;
    }
    // Next to its place under another name, so a half one never looks like a song.
    const QString part = target.absoluteDir().filePath(
            QStringLiteral("~flxxx3-%1.%2")
                    .arg(reinterpret_cast<quintptr>(QThread::currentThreadId()), 0, 16)
                    .arg(suffix));
    QFile::remove(part);
    const auto fail = [&](const QString& error) {
        QFile::remove(part);
        result.error = error;
        return result;
    };
    QFile file(part);
    if (!file.open(QIODevice::ReadWrite | QIODevice::NewOnly)) {
        return fail(QStringLiteral("cannot be written: ") + file.errorString());
    }
    const double gain = std::pow(10.0, db / 20.0);
    bool sameKind = flxLevelKind(from) == kind;
    if (sameKind) {
        QString error;
        if (!copyChanged(from, &file, kind, db, &error)) {
            if (kind == FlxLevelKind::Mp3) {
                file.close();
                return fail(error);
            }
            // A rare kind of AIFF, WAV or FLAC: decoded and written as a usual one.
            sameKind = false;
            file.resize(0);
            file.seek(0);
        }
    }
    double lengthFactor = 1.0;
    if (!sameKind) {
        const TrackPointer pTrack = Track::newTemporary(from);
        mixxx::AudioSource::OpenParams params;
        params.setChannelCount(mixxx::audio::ChannelCount::stereo());
        const mixxx::AudioSourcePointer pSource = SoundSourceProxy(pTrack).openAudioSource(params);
        if (!pSource) {
            file.close();
            return fail(QStringLiteral("cannot be read"));
        }
        const int channels = pSource->getSignalInfo().getChannelCount();
        const int rate =
                static_cast<int>(pSource->getSignalInfo().getSampleRate().value());
        if (channels != 1 && channels != 2) {
            file.close();
            return fail(QStringLiteral("%1 channels, only mono and stereo go").arg(channels));
        }
        std::unique_ptr<Writer> pWriter;
        bool open = false;
        if (kind == FlxLevelKind::Mp3) {
            auto pMp3 = std::make_unique<Mp3Writer>(&file, rate, channels, gain);
            open = pMp3->isOpen();
            lengthFactor = static_cast<double>(Mp3Writer::outRate(rate)) / rate;
            pWriter = std::move(pMp3);
        } else {
            auto pPcm = std::make_unique<PcmWriter>(
                    &file, kind, rate, channels, bitsOf(from), gain);
            open = pPcm->isOpen();
            pWriter = std::move(pPcm);
        }
        if (!open) {
            pWriter.reset();
            file.close();
            return fail(QStringLiteral("%1 Hz cannot be written as %2").arg(rate).arg(suffix));
        }
        mixxx::SampleBuffer buffer(kPiece * channels);
        auto left = pSource->frameIndexRange();
        QString error;
        while (!left.empty() && error.isEmpty()) {
            if (pStop && *pStop) {
                error = QStringLiteral("stopped");
                break;
            }
            const auto piece = left.splitAndShrinkFront(std::min(kPiece, left.length()));
            const auto read = pSource->readSampleFrames(mixxx::WritableSampleFrames(
                    piece, mixxx::SampleBuffer::WritableSlice(buffer)));
            const SINT frames = read.frameIndexRange().length();
            if (frames <= 0) {
                break;
            }
            if (!pWriter->write(read.readableData(), frames)) {
                error = QStringLiteral("cannot be written (is the disk full?)");
            }
        }
        if (error.isEmpty() && !pWriter->close()) {
            error = QStringLiteral("cannot be written (is the disk full?)");
        }
        pWriter.reset();
        if (!error.isEmpty()) {
            file.close();
            return fail(error);
        }
    }
    const bool written = file.flush() && file.error() == QFileDevice::NoError;
    file.close();
    if (!written) {
        return fail(QStringLiteral("cannot be written: ") + file.errorString());
    }
    if (!sameKind) {
        const Tags tags = readTags(from);
        // (Read before: the frames move into the new file.)
        const Tags compare = readTags(from);
        if (!writeTags(part, kind, tags) || !sameSong(compare, part)) {
            return fail(QStringLiteral("the tags could not be taken over"));
        }
    }
    // Is it what it should be?
    result.after = flxMeasureLevel(part, pStop);
    if (!result.after.ok) {
        return fail(result.after.error);
    }
    const double wantedFrames = static_cast<double>(before.frames) * lengthFactor;
    // An MP3 consists of whole pieces, with a little silence at both ends.
    const double more = kind == FlxLevelKind::Mp3 && !sameKind ? 4608.0 : 0.0;
    const double off = result.after.loudness.dropLufs - (before.loudness.dropLufs + db);
    if (result.after.frames < wantedFrames - 1.0 ||
            result.after.frames > wantedFrames + more + 1.0 ||
            std::abs(off) > (kind == FlxLevelKind::Mp3 ? kCheckMp3Db : kCheckDb)) {
        kLogger.warning() << "check failed:" << from << "frames" << result.after.frames << "of"
                          << wantedFrames << "drop" << result.after.loudness.dropLufs << "off by"
                          << off;
        return fail(QStringLiteral("the new file is not in order"));
    }
    if (QFileInfo::exists(to) || !QFile::rename(part, to)) {
        return fail(QStringLiteral("there is a file with this name already"));
    }
    result.ok = true;
    return result;
}
