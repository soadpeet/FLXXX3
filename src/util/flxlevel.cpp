#include "util/flxlevel.h"

#include <sndfile.h>

#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

#include "sources/soundsourceproxy.h"
#include "track/track.h"
#include "util/samplebuffer.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace {

// ---- samples (AIFF, WAV, FLAC) ----

// Triangular dither of +-1 of the last bit: rounding makes no distortion. Always the same
// numbers, so the same change of the same file gives the same file.
class Dither {
  public:
    double next() {
        return uniform() - uniform();
    }

  private:
    double uniform() {
        m_state ^= m_state << 13;
        m_state ^= m_state >> 7;
        m_state ^= m_state << 17;
        return static_cast<double>(m_state >> 11) * 0x1.0p-53;
    }
    quint64 m_state = 0x9E3779B97F4A7C15ULL;
};

qint32 scaled(qint32 sample, double gain, qint64 limit, Dither* pDither) {
    if (sample == 0) {
        return 0; // silence stays silence
    }
    const double value = std::nearbyint(sample * gain + pDither->next());
    return static_cast<qint32>(std::clamp(
            value, static_cast<double>(-limit), static_cast<double>(limit - 1)));
}

// `pData`: `count` samples of `bytes` bytes each.
void scalePcm(uchar* pData, qint64 count, int bytes, bool bigEndian, double gain) {
    Dither dither;
    if (bytes == 2) {
        for (qint64 i = 0; i < count; ++i, pData += 2) {
            const qint16 in = bigEndian ? qFromBigEndian<qint16>(pData)
                                        : qFromLittleEndian<qint16>(pData);
            const auto out = static_cast<qint16>(scaled(in, gain, 1LL << 15, &dither));
            bigEndian ? qToBigEndian(out, pData) : qToLittleEndian(out, pData);
        }
    } else if (bytes == 3) {
        const int high = bigEndian ? 0 : 2;
        const int low = bigEndian ? 2 : 0;
        for (qint64 i = 0; i < count; ++i, pData += 3) {
            const qint32 in = (static_cast<qint32>(static_cast<qint8>(pData[high])) * 65536) +
                    (pData[1] << 8) + pData[low];
            const qint32 out = scaled(in, gain, 1LL << 23, &dither);
            pData[high] = static_cast<uchar>((out >> 16) & 0xff);
            pData[1] = static_cast<uchar>((out >> 8) & 0xff);
            pData[low] = static_cast<uchar>(out & 0xff);
        }
    } else {
        for (qint64 i = 0; i < count; ++i, pData += 4) {
            const qint32 in = bigEndian ? qFromBigEndian<qint32>(pData)
                                        : qFromLittleEndian<qint32>(pData);
            const qint32 out = scaled(in, gain, 1LL << 31, &dither);
            bigEndian ? qToBigEndian(out, pData) : qToLittleEndian(out, pData);
        }
    }
}

void scaleFloat(uchar* pData, qint64 count, bool bigEndian, double gain) {
    for (qint64 i = 0; i < count; ++i, pData += 4) {
        const quint32 bits = bigEndian ? qFromBigEndian<quint32>(pData)
                                       : qFromLittleEndian<quint32>(pData);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        value = static_cast<float>(value * gain);
        quint32 out;
        std::memcpy(&out, &value, sizeof(out));
        bigEndian ? qToBigEndian(out, pData) : qToLittleEndian(out, pData);
    }
}

bool changeAiff(QByteArray* pFile, double gain, QString* pError) {
    auto* const p = reinterpret_cast<uchar*>(pFile->data());
    const qint64 size = pFile->size();
    const bool aifc = size >= 12 && std::memcmp(p + 8, "AIFC", 4) == 0;
    if (size < 12 || std::memcmp(p, "FORM", 4) != 0 ||
            (!aifc && std::memcmp(p + 8, "AIFF", 4) != 0)) {
        *pError = QStringLiteral("not a proper AIFF file");
        return false;
    }
    int channels = 0;
    int bits = 0;
    qint64 frames = 0;
    bool bigEndian = true;
    bool isFloat = false;
    qint64 data = -1;
    qint64 dataEnd = 0;
    for (qint64 at = 12; at + 8 <= size;) {
        const qint64 length = qFromBigEndian<quint32>(p + at + 4);
        const uchar* const chunk = p + at + 8;
        if (std::memcmp(p + at, "COMM", 4) == 0 && length >= 18 && at + 8 + length <= size) {
            channels = qFromBigEndian<qint16>(chunk);
            frames = qFromBigEndian<quint32>(chunk + 2);
            bits = qFromBigEndian<qint16>(chunk + 6);
            if (aifc && length >= 22) {
                const QByteArray type(reinterpret_cast<const char*>(chunk + 18), 4);
                if (type == "sowt") {
                    bigEndian = false;
                } else if (type == "fl32" || type == "FL32") {
                    isFloat = true;
                } else if (type != "NONE" && type != "twos") {
                    *pError = QStringLiteral("this kind of AIFF is compressed");
                    return false;
                }
            }
        } else if (std::memcmp(p + at, "SSND", 4) == 0 && length >= 8 && at + 16 <= size) {
            data = at + 16 + qFromBigEndian<quint32>(chunk);
            dataEnd = std::min(size, at + 8 + length);
        }
        at += 8 + length + (length & 1);
    }
    const int bytes = (bits + 7) / 8;
    if (channels <= 0 || frames <= 0 || data < 0 ||
            !(isFloat ? bits == 32 : bits == 16 || bits == 24 || bits == 32) ||
            data + frames * channels * bytes > dataEnd) {
        *pError = QStringLiteral("this kind of AIFF is not known");
        return false;
    }
    if (isFloat) {
        scaleFloat(p + data, frames * channels, bigEndian, gain);
    } else {
        scalePcm(p + data, frames * channels, bytes, bigEndian, gain);
    }
    return true;
}

bool changeWav(QByteArray* pFile, double gain, QString* pError) {
    auto* const p = reinterpret_cast<uchar*>(pFile->data());
    const qint64 size = pFile->size();
    if (size < 12 || std::memcmp(p, "RIFF", 4) != 0 || std::memcmp(p + 8, "WAVE", 4) != 0) {
        *pError = QStringLiteral("not a proper WAV file");
        return false;
    }
    int format = 0;
    int bits = 0;
    int align = 0;
    qint64 data = -1;
    qint64 length = 0;
    for (qint64 at = 12; at + 8 <= size;) {
        const qint64 chunk = qFromLittleEndian<quint32>(p + at + 4);
        if (std::memcmp(p + at, "fmt ", 4) == 0 && chunk >= 16 && at + 8 + chunk <= size) {
            format = qFromLittleEndian<quint16>(p + at + 8);
            align = qFromLittleEndian<quint16>(p + at + 20);
            bits = qFromLittleEndian<quint16>(p + at + 22);
            if (format == 0xFFFE && chunk >= 26) {
                format = qFromLittleEndian<quint16>(p + at + 32);
            }
        } else if (std::memcmp(p + at, "data", 4) == 0 && data < 0) {
            data = at + 8;
            length = std::min(chunk, size - data);
        }
        at += 8 + chunk + (chunk & 1);
    }
    const int bytes = bits / 8;
    if (data < 0 || align <= 0 || length < align ||
            !((format == 1 && (bits == 16 || bits == 24 || bits == 32)) ||
                    (format == 3 && bits == 32))) {
        *pError = QStringLiteral("this kind of WAV is not known");
        return false;
    }
    const qint64 count = length / align * (align / bytes);
    if (format == 3) {
        scaleFloat(p + data, count, false, gain);
    } else {
        scalePcm(p + data, count, bytes, false, gain);
    }
    return true;
}

// ---- FLAC ----

struct Memory {
    QByteArray bytes;
    sf_count_t at = 0;
};
sf_count_t memoryLength(void* pUser) {
    return static_cast<Memory*>(pUser)->bytes.size();
}
sf_count_t memorySeek(sf_count_t offset, int whence, void* pUser) {
    auto* const pMemory = static_cast<Memory*>(pUser);
    const sf_count_t from = whence == SEEK_SET ? 0
            : whence == SEEK_CUR               ? pMemory->at
                                               : pMemory->bytes.size();
    pMemory->at = std::max<sf_count_t>(0, from + offset);
    return pMemory->at;
}
sf_count_t memoryRead(void* pTo, sf_count_t count, void* pUser) {
    auto* const pMemory = static_cast<Memory*>(pUser);
    count = std::clamp<sf_count_t>(pMemory->bytes.size() - pMemory->at, 0, count);
    std::memcpy(pTo, pMemory->bytes.constData() + pMemory->at, static_cast<size_t>(count));
    pMemory->at += count;
    return count;
}
sf_count_t memoryWrite(const void* pFrom, sf_count_t count, void* pUser) {
    auto* const pMemory = static_cast<Memory*>(pUser);
    if (pMemory->at + count > pMemory->bytes.size()) {
        pMemory->bytes.resize(pMemory->at + count);
    }
    std::memcpy(pMemory->bytes.data() + pMemory->at, pFrom, static_cast<size_t>(count));
    pMemory->at += count;
    return count;
}
sf_count_t memoryTell(void* pUser) {
    return static_cast<Memory*>(pUser)->at;
}

struct FlacParts {
    QByteArray streamInfo; // the block without its header
    QByteArray others;     // all other blocks but the seek table (it does not fit any more)
    qint64 music = -1;     // where the frames begin
};
bool readFlac(const QByteArray& file, qint64 from, FlacParts* pParts) {
    qint64 at = from + 4;
    while (at + 4 <= file.size()) {
        const auto head = static_cast<uchar>(file.at(at));
        const qint64 length = (static_cast<uchar>(file.at(at + 1)) << 16) |
                (static_cast<uchar>(file.at(at + 2)) << 8) | static_cast<uchar>(file.at(at + 3));
        const int type = head & 0x7f;
        if (at + 4 + length > file.size() || type == 0x7f) {
            return false;
        }
        if (type == 0) {
            pParts->streamInfo = file.mid(at + 4, length);
        } else if (type != 3) {
            pParts->others.append(static_cast<char>(type)); // (not marked as the last one)
            pParts->others.append(file.mid(at + 1, 3 + length));
        }
        at += 4 + length;
        if (head & 0x80) {
            pParts->music = at;
            return pParts->streamInfo.size() == 34;
        }
    }
    return false;
}

// Decoded, changed and packed again (no loss); all tags and pictures of the old file stay.
bool changeFlac(QByteArray* pFile, double gain, QString* pError) {
    // (Some programs put an ID3 tag in front.)
    qint64 start = 0;
    if (pFile->startsWith("ID3") && pFile->size() > 10) {
        const auto* p = reinterpret_cast<const uchar*>(pFile->constData());
        start = 10 + ((p[6] << 21) | (p[7] << 14) | (p[8] << 7) | p[9]) + (p[5] & 0x10 ? 10 : 0);
    }
    FlacParts old;
    if (pFile->mid(start, 4) != "fLaC" || !readFlac(*pFile, start, &old)) {
        *pError = QStringLiteral("not a proper FLAC file");
        return false;
    }
    SF_VIRTUAL_IO io{memoryLength, memorySeek, memoryRead, memoryWrite, memoryTell};
    Memory in;
    in.bytes = pFile->mid(start);
    SF_INFO info{};
    SNDFILE* const pIn = sf_open_virtual(&io, SFM_READ, &info, &in);
    if (!pIn) {
        *pError = QStringLiteral("the FLAC file cannot be read");
        return false;
    }
    const int sub = info.format & SF_FORMAT_SUBMASK;
    if (sub != SF_FORMAT_PCM_16 && sub != SF_FORMAT_PCM_24) {
        sf_close(pIn);
        *pError = QStringLiteral("this kind of FLAC is not known");
        return false;
    }
    Memory out;
    SF_INFO outInfo{};
    outInfo.samplerate = info.samplerate;
    outInfo.channels = info.channels;
    outInfo.format = SF_FORMAT_FLAC | sub;
    SNDFILE* const pOut = sf_open_virtual(&io, SFM_WRITE, &outInfo, &out);
    if (!pOut) {
        sf_close(pIn);
        *pError = QStringLiteral("the FLAC file cannot be written");
        return false;
    }
    double compression = 5.0 / 8.0; // the usual level
    sf_command(pOut, SFC_SET_COMPRESSION_LEVEL, &compression, sizeof(compression));
    const int shift = sub == SF_FORMAT_PCM_16 ? 16 : 8;
    const qint64 limit = 1LL << (31 - shift);
    Dither dither;
    std::vector<int> buffer(static_cast<size_t>(65536) * info.channels);
    sf_count_t total = 0;
    bool ok = true;
    for (;;) {
        const sf_count_t got = sf_readf_int(pIn, buffer.data(), 65536);
        if (got <= 0) {
            break;
        }
        const sf_count_t samples = got * info.channels;
        for (sf_count_t i = 0; i < samples; ++i) {
            // (Multiplied, not shifted to the left: the value can be negative.)
            buffer[i] = scaled(buffer[i] >> shift, gain, limit, &dither) * (1 << shift);
        }
        if (sf_writef_int(pOut, buffer.data(), got) != got) {
            ok = false;
            break;
        }
        total += got;
    }
    ok = ok && sf_error(pIn) == SF_ERR_NO_ERROR && total == info.frames;
    sf_close(pIn);
    ok = sf_close(pOut) == 0 && ok;
    FlacParts packed;
    if (!ok || !readFlac(out.bytes, 0, &packed)) {
        *pError = QStringLiteral("the FLAC file could not be packed again");
        return false;
    }
    QByteArray result = pFile->left(start);
    result.append("fLaC");
    const bool alone = old.others.isEmpty();
    result.append(static_cast<char>(alone ? 0x80 : 0x00));
    result.append(QByteArray::fromHex("000022"));
    result.append(packed.streamInfo);
    if (!alone) {
        // The last block is marked as such.
        qint64 at = 0;
        qint64 last = 0;
        while (at + 4 <= old.others.size()) {
            last = at;
            at += 4 +
                    ((static_cast<uchar>(old.others.at(at + 1)) << 16) |
                            (static_cast<uchar>(old.others.at(at + 2)) << 8) |
                            static_cast<uchar>(old.others.at(at + 3)));
        }
        old.others[last] = static_cast<char>(old.others.at(last) | 0x80);
        result.append(old.others);
    }
    result.append(out.bytes.mid(packed.music));
    *pFile = result;
    return true;
}

// ---- MP3 ----

struct Mp3Frame {
    qint64 length = 0;
    int version = 0; // 3: MPEG 1, 2: MPEG 2, 0: MPEG 2.5
    bool crc = false;
    int channels = 2;
};
bool mp3Frame(const uchar* p, qint64 left, Mp3Frame* pFrame) {
    static constexpr std::array<int, 15> kRates1{
            0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    static constexpr std::array<int, 15> kRates2{
            0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    static constexpr std::array<int, 3> kSamples{44100, 48000, 32000};
    if (left < 4 || p[0] != 0xff || (p[1] & 0xe0) != 0xe0) {
        return false;
    }
    const int version = (p[1] >> 3) & 3;
    const int rate = p[2] >> 4;
    const int samples = (p[2] >> 2) & 3;
    // Layer III only (01).
    if (version == 1 || ((p[1] >> 1) & 3) != 1 || rate == 0 || rate == 15 || samples == 3) {
        return false;
    }
    const int hz = kSamples[samples] / (version == 3 ? 1 : version == 2 ? 2 : 4);
    pFrame->version = version;
    pFrame->crc = !(p[1] & 1);
    pFrame->channels = (p[3] >> 6) == 3 ? 1 : 2;
    pFrame->length = (version == 3 ? 144 : 72) * (version == 3 ? kRates1 : kRates2)[rate] *
                    1000 / hz +
            ((p[2] >> 1) & 1);
    return true;
}

quint16 mp3Crc(const uchar* pData, int count, quint16 crc) {
    for (int i = 0; i < count; ++i) {
        crc = static_cast<quint16>(crc ^ (pData[i] << 8));
        for (int bit = 0; bit < 8; ++bit) {
            crc = static_cast<quint16>(crc & 0x8000 ? (crc << 1) ^ 0x8005 : crc << 1);
        }
    }
    return crc;
}

int readBits8(const uchar* p, int bit) {
    return ((p[bit / 8] << 8 | p[bit / 8 + 1]) >> (8 - bit % 8)) & 0xff;
}
void writeBits8(uchar* p, int bit, int value) {
    const int shift = 8 - bit % 8;
    const int both = ((p[bit / 8] << 8 | p[bit / 8 + 1]) & ~(0xff << shift)) | (value << shift);
    p[bit / 8] = static_cast<uchar>(both >> 8);
    p[bit / 8 + 1] = static_cast<uchar>(both & 0xff);
}

bool changeMp3(QByteArray* pFile, int step, QString* pError) {
    auto* const p = reinterpret_cast<uchar*>(pFile->data());
    const qint64 size = pFile->size();
    qint64 at = 0;
    if (size > 10 && std::memcmp(p, "ID3", 3) == 0) {
        at = 10 + ((p[6] << 21) | (p[7] << 14) | (p[8] << 7) | p[9]) + (p[5] & 0x10 ? 10 : 0);
    }
    const qint64 start = at;
    qint64 end = start;
    qint64 music = 0;
    int frames = 0;
    while (at + 4 < size) {
        Mp3Frame frame;
        Mp3Frame next;
        const auto isTag = [&](qint64 place) {
            return size - place >= 4 &&
                    (std::memcmp(p + place, "TAG", 3) == 0 ||
                            std::memcmp(p + place, "APET", 4) == 0 ||
                            std::memcmp(p + place, "LYRI", 4) == 0 ||
                            std::memcmp(p + place, "ID3", 3) == 0);
        };
        // A frame counts when the next one (or the end, or a tag) follows it.
        if (!mp3Frame(p + at, size - at, &frame) ||
                (at + frame.length + 4 < size && !isTag(at + frame.length) &&
                        !mp3Frame(p + at + frame.length, size - at - frame.length, &next))) {
            if (isTag(at)) {
                break;
            }
            ++at;
            continue;
        }
        const bool one = frame.version == 3; // MPEG 1
        const int side = (one ? (frame.channels == 1 ? 17 : 32) : (frame.channels == 1 ? 9 : 17));
        uchar* const pSide = p + at + 4 + (frame.crc ? 2 : 0);
        if (pSide + side > p + size || at + frame.length > size) {
            break; // cut off at the end
        }
        const bool info = frames == 0 && pSide + side + 4 <= p + size &&
                (std::memcmp(pSide + side, "Xing", 4) == 0 ||
                        std::memcmp(pSide + side, "Info", 4) == 0);
        if (!info) {
            // MPEG 1: 9 bits, private bits, 4 bits per channel; two granules of 59 bits per
            // channel. MPEG 2: 8 bits, private bits; one granule of 63 bits per channel.
            // global_gain is behind the first 21 bits of a granule.
            const int first = one ? 9 + (frame.channels == 1 ? 5 : 3) + 4 * frame.channels
                                  : 8 + (frame.channels == 1 ? 1 : 2);
            const int width = one ? 59 : 63;
            for (int g = 0; g < (one ? 2 : 1) * frame.channels; ++g) {
                const int bit = first + g * width + 21;
                const int gain = readBits8(pSide, bit);
                if (gain != 0) { // (0: a silent piece)
                    writeBits8(pSide, bit, std::clamp(gain + step, 0, 255));
                }
            }
            if (frame.crc) {
                const quint16 crc = mp3Crc(pSide, side, mp3Crc(p + at + 2, 2, 0xffff));
                p[at + 4] = static_cast<uchar>(crc >> 8);
                p[at + 5] = static_cast<uchar>(crc & 0xff);
            }
            music += frame.length;
        }
        ++frames;
        at += frame.length;
        end = at;
    }
    // Other kinds of MPEG audio or a damaged file: hands off.
    if (frames < 10 || music < (end - start) * 9 / 10 || music < (size - start) / 2) {
        *pError = QStringLiteral("this kind of MP3 is not known");
        return false;
    }
    return true;
}

} // namespace

FlxLevelKind flxLevelKind(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("aif") || suffix == QLatin1String("aiff")) {
        return FlxLevelKind::Aiff;
    } else if (suffix == QLatin1String("wav")) {
        return FlxLevelKind::Wav;
    } else if (suffix == QLatin1String("flac")) {
        return FlxLevelKind::Flac;
    } else if (suffix == QLatin1String("mp3")) {
        return FlxLevelKind::Mp3;
    }
    return FlxLevelKind::None;
}

FlxLevelResult flxMeasureLevel(const QString& path, const std::atomic<bool>* pStop) {
    FlxLevelResult result;
    const TrackPointer pTrack = Track::newTemporary(path);
    mixxx::AudioSource::OpenParams params;
    params.setChannelCount(mixxx::audio::ChannelCount::stereo());
    mixxx::AudioSourcePointer pSource = SoundSourceProxy(pTrack).openAudioSource(params);
    if (!pSource) {
        result.error = QStringLiteral("cannot be read");
        return result;
    }
    const auto channels = pSource->getSignalInfo().getChannelCount();
    FlxDropMeter meter(pSource->getSignalInfo().getSampleRate().toDouble(), channels);
    const SINT piece = 16384;
    mixxx::SampleBuffer buffer(piece * channels);
    auto left = pSource->frameIndexRange();
    while (!left.empty()) {
        if (pStop && *pStop) {
            result.error = QStringLiteral("stopped");
            return result;
        }
        const auto wanted = left.splitAndShrinkFront(std::min(piece, left.length()));
        const auto read = pSource->readSampleFrames(mixxx::WritableSampleFrames(
                wanted, mixxx::SampleBuffer::WritableSlice(buffer)));
        const SINT frames = read.frameIndexRange().length();
        if (frames <= 0) {
            break;
        }
        result.frames += frames;
        if (!meter.add(read.readableData(), static_cast<size_t>(frames))) {
            result.error = QStringLiteral("cannot be measured");
            return result;
        }
    }
    result.loudness = meter.result();
    result.ok = result.loudness.ok;
    if (!result.ok) {
        result.error = QStringLiteral("no sound in it");
    }
    return result;
}

QByteArray flxChangeLevel(
        const QByteArray& file, FlxLevelKind kind, double db, QString* pError) {
    QByteArray changed = file;
    const double gain = std::pow(10.0, db / 20.0);
    bool ok = false;
    switch (kind) {
    case FlxLevelKind::Aiff:
        ok = changeAiff(&changed, gain, pError);
        break;
    case FlxLevelKind::Wav:
        ok = changeWav(&changed, gain, pError);
        break;
    case FlxLevelKind::Flac:
        ok = changeFlac(&changed, gain, pError);
        break;
    case FlxLevelKind::Mp3:
        ok = changeMp3(&changed, static_cast<int>(std::lround(db / kFlxMp3StepDb)), pError);
        break;
    case FlxLevelKind::None:
        *pError = QStringLiteral("this kind of file cannot be changed");
        break;
    }
    return ok ? changed : QByteArray();
}
