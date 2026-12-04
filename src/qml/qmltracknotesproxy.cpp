#include "qml/qmltracknotesproxy.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUrl>

#include "moc_qmltracknotesproxy.cpp"
#include "util/logger.h"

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

void QmlTrackNotesProxy::setNote(const QVariantMap& track, int rating, const QString& comment) {
    const QString url = track.value(QStringLiteral("url")).toString();
    const QString key = keyOf(url);
    if (key.isEmpty()) {
        return;
    }
    rating = qBound(0, rating, 5);
    QVariantMap note = m_notes.value(key);
    if (note.isEmpty()) {
        // The values the track had before the first change here.
        note.insert(QStringLiteral("baseRating"),
                qBound(0, track.value(QStringLiteral("rating")).toInt(), 5));
        note.insert(QStringLiteral("baseComment"), track.value(QStringLiteral("comment")).toString());
    }
    if (rating == note.value(QStringLiteral("baseRating")).toInt() &&
            comment == note.value(QStringLiteral("baseComment")).toString()) {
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
    note.insert(QStringLiteral("rating"), rating);
    note.insert(QStringLiteral("comment"), comment);
    note.insert(QStringLiteral("modified"),
            QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    note.insert(QStringLiteral("synced"), false);
    m_notes.insert(key, note);
    save();
    ++m_revision;
    emit changed();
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

} // namespace qml
} // namespace mixxx
