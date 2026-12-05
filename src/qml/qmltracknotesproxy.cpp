#include "qml/qmltracknotesproxy.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QPointer>
#include <QThreadPool>
#include <algorithm>
#include <cmath>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUrl>

#include "moc_qmltracknotesproxy.cpp"
#include "util/logger.h"
#include "sources/soundsourceproxy.h"
#include "track/track.h"
#include "util/samplebuffer.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace mixxx {
namespace qml {

namespace {
const Logger kLogger("QmlTrackNotesProxy");
const QString kFileName = QStringLiteral("flxxx3_track_notes.json");
constexpr int kFileVersion = 1;
} // namespace

QmlTrackNotesProxy::QmlTrackNotesProxy(QObject* parent)
        : QObject(parent) {
    load();
}

QString QmlTrackNotesProxy::keyOf(const QString& urlOrPath) {
    QString path = urlOrPath;
    if (path.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
        path = QUrl(path).toLocalFile();
    }
    path = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    path = path.toLower();
#endif
    return path;
}

QString QmlTrackNotesProxy::filePath() const {
    if (!s_pConfig) {
        return QString();
    }
    return QDir(s_pConfig->getSettingsPath()).filePath(kFileName);
}

void QmlTrackNotesProxy::load() {
    m_loaded = true;
    const QString path = filePath();
    if (path.isEmpty()) {
        kLogger.warning() << "No settings path, the notes are not stored";
        return;
    }
    QFile file(path);
    if (!file.exists()) {
        return;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        kLogger.warning() << "Cannot read" << path << file.errorString();
        return;
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    file.close();
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        // Never overwrite a file that could not be read: keep it under another name.
        const QString kept = path + QStringLiteral(".broken-") +
                QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        QFile::rename(path, kept);
        kLogger.warning() << "Unreadable notes file kept as" << kept << error.errorString();
        return;
    }
    const QJsonArray notes = doc.object().value(QStringLiteral("notes")).toArray();
    for (const QJsonValue& value : notes) {
        const QVariantMap note = value.toObject().toVariantMap();
        const QString key = note.value(QStringLiteral("key")).toString();
        if (!key.isEmpty()) {
            m_notes.insert(key, note);
        }
    }
}

bool QmlTrackNotesProxy::save() {
    const QString path = filePath();
    if (path.isEmpty()) {
        return false;
    }
    // Once per start: a copy of the file as it was, in case something goes wrong.
    if (!m_backupDone) {
        m_backupDone = true;
        if (QFile::exists(path)) {
            const QString backup = path + QStringLiteral(".bak");
            QFile::remove(backup);
            QFile::copy(path, backup);
        }
    }
    QJsonArray notes;
    for (auto it = m_notes.constBegin(); it != m_notes.constEnd(); ++it) {
        notes.append(QJsonObject::fromVariantMap(it.value()));
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), kFileVersion);
    root.insert(QStringLiteral("notes"), notes);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        kLogger.warning() << "Cannot write" << path << file.errorString();
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        kLogger.warning() << "Cannot save" << path << file.errorString();
        return false;
    }
    return true;
}

int QmlTrackNotesProxy::pendingCount() const {
    int count = 0;
    for (auto it = m_notes.constBegin(); it != m_notes.constEnd(); ++it) {
        if (!it.value().value(QStringLiteral("synced")).toBool()) {
            ++count;
        }
    }
    return count;
}

QVariantMap QmlTrackNotesProxy::note(const QString& url) const {
    return m_notes.value(keyOf(url));
}

bool QmlTrackNotesProxy::hasNote(const QString& url) const {
    return m_notes.contains(keyOf(url));
}

QVariantMap QmlTrackNotesProxy::startNote(const QVariantMap& track) const {
    const QString key = keyOf(track.value(QStringLiteral("url")).toString());
    QVariantMap note = m_notes.value(key);
    if (note.isEmpty()) {
        // The values the track had before the first change here.
        const int baseRating = qBound(0, track.value(QStringLiteral("rating")).toInt(), 5);
        const QString baseComment = track.value(QStringLiteral("comment")).toString();
        note.insert(QStringLiteral("baseRating"), baseRating);
        note.insert(QStringLiteral("baseComment"), baseComment);
        note.insert(QStringLiteral("rating"), baseRating);
        note.insert(QStringLiteral("comment"), baseComment);
    }
    return note;
}

void QmlTrackNotesProxy::storeNote(const QVariantMap& track, QVariantMap note) {
    const QString key = keyOf(track.value(QStringLiteral("url")).toString());
    if (key.isEmpty()) {
        return;
    }
    const bool unchanged =
            note.value(QStringLiteral("rating")).toInt() ==
                    note.value(QStringLiteral("baseRating")).toInt() &&
            note.value(QStringLiteral("comment")).toString() ==
                    note.value(QStringLiteral("baseComment")).toString() &&
            note.value(QStringLiteral("fields")).toMap().isEmpty();
    if (unchanged) {
        // Back to what it was: nothing to synchronise.
        if (m_notes.remove(key) > 0) {
            save();
            ++m_revision;
            emit changed();
        }
        return;
    }
    note.insert(QStringLiteral("key"), key);
    note.insert(QStringLiteral("file"), QFileInfo(key).fileName());
    note.insert(QStringLiteral("artist"), track.value(QStringLiteral("artist")).toString());
    note.insert(QStringLiteral("title"), track.value(QStringLiteral("title")).toString());
    note.insert(QStringLiteral("duration"), track.value(QStringLiteral("duration")).toDouble());
    note.insert(QStringLiteral("modified"),
            QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    note.insert(QStringLiteral("synced"), false);
    m_notes.insert(key, note);
    save();
    ++m_revision;
    emit changed();
}

void QmlTrackNotesProxy::setNote(const QVariantMap& track, int rating, const QString& comment) {
    if (keyOf(track.value(QStringLiteral("url")).toString()).isEmpty()) {
        return;
    }
    QVariantMap note = startNote(track);
    note.insert(QStringLiteral("rating"), qBound(0, rating, 5));
    note.insert(QStringLiteral("comment"), comment);
    storeNote(track, note);
}

void QmlTrackNotesProxy::setField(
        const QVariantMap& track, const QString& name, const QString& value) {
    static const QStringList kFields = {QStringLiteral("title"),
            QStringLiteral("artist"),
            QStringLiteral("album"),
            QStringLiteral("genre")};
    if (keyOf(track.value(QStringLiteral("url")).toString()).isEmpty() ||
            !kFields.contains(name)) {
        return;
    }
    QVariantMap note = startNote(track);
    QVariantMap fields = note.value(QStringLiteral("fields")).toMap();
    QVariantMap baseFields = note.value(QStringLiteral("baseFields")).toMap();
    if (!baseFields.contains(name)) {
        baseFields.insert(name, track.value(name).toString());
    }
    if (value == baseFields.value(name).toString()) {
        fields.remove(name);
        baseFields.remove(name);
    } else {
        fields.insert(name, value);
    }
    note.insert(QStringLiteral("fields"), fields);
    note.insert(QStringLiteral("baseFields"), baseFields);
    storeNote(track, note);
}

QVariantList QmlTrackNotesProxy::pendingNotes() const {
    QVariantList list;
    for (auto it = m_notes.constBegin(); it != m_notes.constEnd(); ++it) {
        if (!it.value().value(QStringLiteral("synced")).toBool()) {
            list.append(it.value());
        }
    }
    return list;
}

void QmlTrackNotesProxy::sketch(const QString& url, int points) {
    const QString path = QUrl(url).isLocalFile() ? QUrl(url).toLocalFile() : url;
    if (path.isEmpty() || points <= 0) {
        return;
    }
    const auto cached = m_sketches.constFind(url);
    if (cached != m_sketches.constEnd()) {
        emit sketchReady(url, cached.value());
        return;
    }
    QPointer<QmlTrackNotesProxy> pThis(this);
    QThreadPool::globalInstance()->start([pThis, url, path, points]() {
        QVariantList levels;
        {
            TrackPointer pTrack = Track::newTemporary(path);
            mixxx::AudioSource::OpenParams params;
            params.setChannelCount(mixxx::audio::ChannelCount::stereo());
            mixxx::AudioSourcePointer pSource = SoundSourceProxy(pTrack).openAudioSource(params);
            if (pSource) {
                const auto range = pSource->frameIndexRange();
                const SINT channels = pSource->getSignalInfo().getChannelCount();
                const SINT total = range.length();
                // A short piece at each place: about 23 ms at 44.1 kHz.
                const SINT piece = 1024;
                if (total > piece * 2 && channels > 0) {
                    mixxx::SampleBuffer buffer(piece * channels);
                    QList<float> peaks;
                    float maxPeak = 0;
                    for (int i = 0; i < points; ++i) {
                        const SINT start = range.start() +
                                static_cast<SINT>((total - piece) * (i + 0.5) / points);
                        const auto read = pSource->readSampleFrames(
                                mixxx::WritableSampleFrames(
                                        mixxx::IndexRange::forward(start, piece),
                                        mixxx::SampleBuffer::WritableSlice(buffer)));
                        const SINT samples = read.frameIndexRange().length() * channels;
                        const CSAMPLE* pData = read.readableData();
                        // Loudness of the piece (RMS); the peak alone jumps too much.
                        double sum = 0;
                        for (SINT s = 0; s < samples; ++s) {
                            sum += static_cast<double>(pData[s]) * pData[s];
                        }
                        const float level = samples > 0
                                ? static_cast<float>(std::sqrt(sum / samples))
                                : 0.0f;
                        peaks.append(level);
                        maxPeak = std::max(maxPeak, level);
                    }
                    for (float level : std::as_const(peaks)) {
                        levels.append(maxPeak > 0 ? level / maxPeak : 0.0);
                    }
                }
            }
        }
        QMetaObject::invokeMethod(
                pThis,
                [pThis, url, levels]() {
                    if (!pThis || levels.isEmpty()) {
                        return;
                    }
                    pThis->m_sketches.insert(url, levels);
                    pThis->m_sketchOrder.append(url);
                    while (pThis->m_sketchOrder.size() > 20) {
                        pThis->m_sketches.remove(pThis->m_sketchOrder.takeFirst());
                    }
                    emit pThis->sketchReady(url, levels);
                },
                Qt::QueuedConnection);
    });
}

namespace {
const QString kHistoryFileName = QStringLiteral("flxxx3_history.json");
constexpr int kHistoryMax = 500;
} // namespace

void QmlTrackNotesProxy::loadHistory() {
    if (m_historyLoaded || !s_pConfig) {
        return;
    }
    m_historyLoaded = true;
    QFile file(QDir(s_pConfig->getSettingsPath()).filePath(kHistoryFileName));
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    m_history = doc.object().value(QStringLiteral("history")).toArray().toVariantList();
}

void QmlTrackNotesProxy::saveHistory() {
    if (!s_pConfig) {
        return;
    }
    QSaveFile file(QDir(s_pConfig->getSettingsPath()).filePath(kHistoryFileName));
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    QJsonObject root;
    root.insert(QStringLiteral("history"), QJsonArray::fromVariantList(m_history));
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    file.commit();
}

void QmlTrackNotesProxy::addHistory(const QVariantMap& track) {
    const QString url = track.value(QStringLiteral("url")).toString();
    if (url.isEmpty()) {
        return;
    }
    loadHistory();
    QVariantMap entry;
    for (const auto* key : {"url", "title", "artist", "album", "genre", "duration"}) {
        const QString name = QString::fromLatin1(key);
        if (track.contains(name)) {
            entry.insert(name, track.value(name));
        }
    }
    entry.insert(QStringLiteral("playedAt"), QDateTime::currentMSecsSinceEpoch());
    // The same track again right after: only the time changes.
    if (!m_history.isEmpty() &&
            m_history.first().toMap().value(QStringLiteral("url")).toString() == url) {
        m_history.removeFirst();
    }
    m_history.prepend(entry);
    while (m_history.size() > kHistoryMax) {
        m_history.removeLast();
    }
    saveHistory();
    emit historyChanged();
}

QVariantList QmlTrackNotesProxy::history() {
    loadHistory();
    QVariantList result;
    result.reserve(m_history.size());
    for (const QVariant& item : std::as_const(m_history)) {
        QVariantMap entry = item.toMap();
        const QString url = entry.value(QStringLiteral("url")).toString();
        const QString path = QUrl(url).isLocalFile() ? QUrl(url).toLocalFile() : url;
        if (!QFileInfo::exists(path)) {
            entry.insert(QStringLiteral("url"), QString());
            entry.insert(QStringLiteral("match"), QStringLiteral("missing"));
        }
        result.append(entry);
    }
    return result;
}

void QmlTrackNotesProxy::clearHistory() {
    loadHistory();
    m_history.clear();
    saveHistory();
    emit historyChanged();
}

} // namespace qml
} // namespace mixxx
