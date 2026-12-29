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
#include <utility>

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
    s_pInstance = this;
}

QmlTrackNotesProxy::~QmlTrackNotesProxy() {
    if (s_pInstance == this) {
        s_pInstance = nullptr;
    }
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
            notesChanged();
        }
        return;
    }
    // A new edit is not what was decided in a conflict any more.
    note.remove(QStringLiteral("confirmed"));
    note.insert(QStringLiteral("key"), key);
    note.insert(QStringLiteral("file"), QFileInfo(key).fileName());
    note.insert(QStringLiteral("artist"), track.value(QStringLiteral("artist")).toString());
    note.insert(QStringLiteral("title"), track.value(QStringLiteral("title")).toString());
    note.insert(QStringLiteral("duration"), track.value(QStringLiteral("duration")).toDouble());
    note.insert(QStringLiteral("modified"),
            QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    note.insert(QStringLiteral("synced"), false);
    m_notes.insert(key, note);
    notesChanged();
}

void QmlTrackNotesProxy::notesChanged() {
    if (m_batch > 0) {
        m_batchChanged = true;
        return;
    }
    save();
    ++m_revision;
    emit changed();
}

void QmlTrackNotesProxy::beginBatch() {
    ++m_batch;
}

void QmlTrackNotesProxy::endBatch() {
    if (m_batch > 0 && --m_batch == 0 && std::exchange(m_batchChanged, false)) {
        notesChanged();
    }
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

void QmlTrackNotesProxy::setRating(const QVariantMap& track, int rating) {
    if (keyOf(track.value(QStringLiteral("url")).toString()).isEmpty()) {
        return;
    }
    QVariantMap note = startNote(track);
    note.insert(QStringLiteral("rating"), qBound(0, rating, 5));
    storeNote(track, note);
}

void QmlTrackNotesProxy::setComment(const QVariantMap& track, const QString& comment) {
    if (keyOf(track.value(QStringLiteral("url")).toString()).isEmpty()) {
        return;
    }
    QVariantMap note = startNote(track);
    note.insert(QStringLiteral("comment"), comment);
    storeNote(track, note);
}

void QmlTrackNotesProxy::setField(
        const QVariantMap& track, const QString& name, const QString& value) {
    static const QStringList kFields = {QStringLiteral("title"),
            QStringLiteral("artist"),
            QStringLiteral("album"),
            QStringLiteral("genre"),
            QStringLiteral("year")};
    if (keyOf(track.value(QStringLiteral("url")).toString()).isEmpty() ||
            !kFields.contains(name)) {
        return;
    }
    QVariantMap note = startNote(track);
    QVariantMap fields = note.value(QStringLiteral("fields")).toMap();
    QVariantMap baseFields = note.value(QStringLiteral("baseFields")).toMap();
    if (!baseFields.contains(name)) {
        const QString base = track.value(name).toString();
        // (A track without a year has the number 0.)
        baseFields.insert(name,
                name == QLatin1String("year") && base == QLatin1String("0") ? QString() : base);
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

void QmlTrackNotesProxy::setCues(
        const QVariantMap& track, const QString& value, const QString& base) {
    const QString name = QStringLiteral("cues");
    const QString key = keyOf(track.value(QStringLiteral("url")).toString());
    if (key.isEmpty() || (value == base && !m_notes.contains(key))) {
        return;
    }
    QVariantMap note = startNote(track);
    QVariantMap fields = note.value(QStringLiteral("fields")).toMap();
    QVariantMap baseFields = note.value(QStringLiteral("baseFields")).toMap();
    if (fields.contains(name) ? fields.value(name).toString() == value &&
                        baseFields.value(name).toString() == base
                              : value == base) {
        return; // nothing new
    }
    if (value == base) {
        fields.remove(name);
        baseFields.remove(name);
        QVariantMap open = note.value(QStringLiteral("conflicts")).toMap();
        open.remove(name);
        if (open.isEmpty()) {
            note.remove(QStringLiteral("conflicts"));
        } else {
            note.insert(QStringLiteral("conflicts"), open);
        }
    } else {
        fields.insert(name, value);
        baseFields.insert(name, base);
    }
    note.insert(QStringLiteral("fields"), fields);
    note.insert(QStringLiteral("baseFields"), baseFields);
    storeNote(track, note);
}

bool QmlTrackNotesProxy::cuesPending(const QString& url) const {
    const QString name = QStringLiteral("cues");
    const QVariantMap note = m_notes.value(keyOf(url));
    return note.value(QStringLiteral("conflicts")).toMap().contains(name) ||
            changedFields(note).contains(name);
}

namespace {
const QStringList kTextFields = {QStringLiteral("title"),
        QStringLiteral("artist"),
        QStringLiteral("album"),
        QStringLiteral("genre"),
        QStringLiteral("year"),
        QStringLiteral("cues")};

QVariant valueOf(const QVariantMap& note, const QString& field, bool base) {
    if (field == QLatin1String("rating")) {
        return note.value(base ? QStringLiteral("baseRating") : QStringLiteral("rating")).toInt();
    }
    if (field == QLatin1String("comment")) {
        return note.value(base ? QStringLiteral("baseComment") : QStringLiteral("comment"))
                .toString();
    }
    const QVariantMap fields =
            note.value(base ? QStringLiteral("baseFields") : QStringLiteral("fields")).toMap();
    return fields.contains(field) ? fields.value(field) : QVariant();
}

void setValueOf(QVariantMap* pNote, const QString& field, const QVariant& value, bool base) {
    if (field == QLatin1String("rating")) {
        pNote->insert(base ? QStringLiteral("baseRating") : QStringLiteral("rating"),
                qBound(0, value.toInt(), 5));
        return;
    }
    if (field == QLatin1String("comment")) {
        pNote->insert(base ? QStringLiteral("baseComment") : QStringLiteral("comment"),
                value.toString());
        return;
    }
    const QString key = base ? QStringLiteral("baseFields") : QStringLiteral("fields");
    QVariantMap fields = pNote->value(key).toMap();
    fields.insert(field, value.toString());
    pNote->insert(key, fields);
}

bool sameValue(const QString& field, const QVariant& a, const QVariant& b) {
    if (field == QLatin1String("rating")) {
        return a.toInt() == b.toInt();
    }
    return a.toString() == b.toString();
}
} // namespace

int QmlTrackNotesProxy::conflictCount() const {
    int count = 0;
    for (auto it = m_notes.constBegin(); it != m_notes.constEnd(); ++it) {
        count += static_cast<int>(it.value().value(QStringLiteral("conflicts")).toMap().size());
    }
    return count;
}

QVariantMap QmlTrackNotesProxy::changedFields(const QVariantMap& note) {
    QVariantMap changed;
    QStringList fields{QStringLiteral("rating"), QStringLiteral("comment")};
    fields += kTextFields;
    for (const QString& field : std::as_const(fields)) {
        const QVariant value = valueOf(note, field, false);
        if (!value.isValid()) {
            continue;
        }
        const QVariant base = valueOf(note, field, true);
        if (!sameValue(field, value, base)) {
            changed.insert(field,
                    QVariantMap{{QStringLiteral("value"), value},
                            {QStringLiteral("base"), base}});
        }
    }
    return changed;
}

void QmlTrackNotesProxy::noteSent(const QString& key,
        const QString& modified,
        const QStringList& accepted,
        const QVariantMap& conflicts) {
    auto it = m_notes.find(key);
    if (it == m_notes.end() ||
            it.value().value(QStringLiteral("modified")).toString() != modified) {
        return; // changed again since: goes with the next sync
    }
    QVariantMap& note = it.value();
    QVariantMap confirmed = note.value(QStringLiteral("confirmed")).toMap();
    for (const QString& field : accepted) {
        // The PC has this value now: it is the new starting point.
        setValueOf(&note, field, valueOf(note, field, false), true);
        confirmed.remove(field);
    }
    if (confirmed.isEmpty()) {
        note.remove(QStringLiteral("confirmed"));
    } else {
        note.insert(QStringLiteral("confirmed"), confirmed);
    }
    QVariantMap open = note.value(QStringLiteral("conflicts")).toMap();
    for (auto c = conflicts.constBegin(); c != conflicts.constEnd(); ++c) {
        open.insert(c.key(), c.value());
    }
    for (const QString& field : accepted) {
        open.remove(field);
    }
    if (open.isEmpty()) {
        note.remove(QStringLiteral("conflicts"));
    } else {
        note.insert(QStringLiteral("conflicts"), open);
    }
    note.insert(QStringLiteral("synced"), changedFields(note).isEmpty());
    notesChanged();
}

void QmlTrackNotesProxy::takePcValues(const QString& key, const QVariantMap& values) {
    auto it = m_notes.find(key);
    if (it == m_notes.end()) {
        return;
    }
    QVariantMap& note = it.value();
    const QVariantMap open = note.value(QStringLiteral("conflicts")).toMap();
    bool changedNote = false;
    for (auto v = values.constBegin(); v != values.constEnd(); ++v) {
        const QString& field = v.key();
        const QVariant value = valueOf(note, field, false);
        if (open.contains(field) ||
                (value.isValid() && !sameValue(field, value, valueOf(note, field, true)))) {
            continue; // changed here and not on the PC yet
        }
        if (!value.isValid() && field != QLatin1String("rating") &&
                field != QLatin1String("comment")) {
            continue; // a text this note never changed: the list shows the PC value anyway
        }
        if (!sameValue(field, value, v.value())) {
            setValueOf(&note, field, v.value(), false);
            setValueOf(&note, field, v.value(), true);
            changedNote = true;
        }
    }
    if (changedNote) {
        save();
        ++m_revision;
        emit changed();
    }
}

QVariantList QmlTrackNotesProxy::conflicts() const {
    QVariantList list;
    for (auto it = m_notes.constBegin(); it != m_notes.constEnd(); ++it) {
        const QVariantMap open = it.value().value(QStringLiteral("conflicts")).toMap();
        for (auto c = open.constBegin(); c != open.constEnd(); ++c) {
            list.append(QVariantMap{{QStringLiteral("key"), it.key()},
                    {QStringLiteral("title"), it.value().value(QStringLiteral("title"))},
                    {QStringLiteral("artist"), it.value().value(QStringLiteral("artist"))},
                    {QStringLiteral("field"), c.key()},
                    {QStringLiteral("phone"), valueOf(it.value(), c.key(), false)},
                    {QStringLiteral("pc"), c.value()}});
        }
    }
    return list;
}

void QmlTrackNotesProxy::resolveConflict(const QString& key, const QString& field, bool keepPhone) {
    auto it = m_notes.find(key);
    if (it == m_notes.end()) {
        return;
    }
    QVariantMap& note = it.value();
    QVariantMap open = note.value(QStringLiteral("conflicts")).toMap();
    if (!open.contains(field)) {
        return;
    }
    const QVariant pc = open.take(field);
    const QVariant phone = valueOf(note, field, false);
    if (keepPhone) {
        // The PC value is the new starting point: the phone's value replaces it (also when it
        // empties the value: confirmed).
        setValueOf(&note, field, pc, true);
        QVariantMap confirmed = note.value(QStringLiteral("confirmed")).toMap();
        confirmed.insert(field, true);
        note.insert(QStringLiteral("confirmed"), confirmed);
    } else {
        setValueOf(&note, field, pc, false);
        setValueOf(&note, field, pc, true);
    }
    if (open.isEmpty()) {
        note.remove(QStringLiteral("conflicts"));
    } else {
        note.insert(QStringLiteral("conflicts"), open);
    }
    note.insert(QStringLiteral("synced"), changedFields(note).isEmpty());
    save();
    ++m_revision;
    emit changed();
    if (field == QLatin1String("cues") && s_cueConflictHandler) {
        s_cueConflictHandler(key, keepPhone, phone.toString(), pc.toString());
    }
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

void QmlTrackNotesProxy::moveFiles(const QList<QPair<QString, QString>>& moves) {
    if (!m_loaded) {
        load();
    }
    loadHistory();
    QHash<QString, QString> newPaths;
    bool notesChanged = false;
    for (const auto& move : moves) {
        const QString from = keyOf(move.first);
        newPaths.insert(from, move.second);
        if (m_notes.contains(from)) {
            QVariantMap note = m_notes.take(from);
            const QString to = keyOf(move.second);
            note.insert(QStringLiteral("key"), to);
            note.insert(QStringLiteral("file"), QFileInfo(to).fileName());
            m_notes.insert(to, note);
            notesChanged = true;
        }
    }
    if (notesChanged) {
        save();
        ++m_revision;
        emit changed();
    }
    bool historyMoved = false;
    for (QVariant& item : m_history) {
        QVariantMap entry = item.toMap();
        const auto it = newPaths.constFind(keyOf(entry.value(QStringLiteral("url")).toString()));
        if (it != newPaths.constEnd()) {
            entry.insert(QStringLiteral("url"), QUrl::fromLocalFile(it.value()).toString());
            item = entry;
            historyMoved = true;
        }
    }
    if (historyMoved) {
        saveHistory();
        emit historyChanged();
    }
}

void QmlTrackNotesProxy::clearHistory() {
    loadHistory();
    m_history.clear();
    saveHistory();
    emit historyChanged();
}

} // namespace qml
} // namespace mixxx
