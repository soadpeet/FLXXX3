#include "qml/qmlnormalizerproxy.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <cmath>

#include "library/library.h"
#include "library/rekordbox/rekordboxfeature.h"
#include "library/trackcollectionmanager.h"
#include "mixer/playerinfo.h"
#include "moc_qmlnormalizerproxy.cpp"
#include "preferences/replaygainsettings.h"
#include "qml/qmlconfigproxy.h"
#include "qml/qmllibraryproxy.h"
#ifdef FLXXX3_REKORDBOX_DB
#include "qml/rekordboxmasterdb.h"
#endif
#include "track/track.h"
#include "util/flxconvert.h"
#include "util/logger.h"

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

namespace mixxx {
namespace qml {

namespace {

const Logger kLogger("QmlNormalizer");

const QString kLevelsFile = QStringLiteral("flxxx3_levels.json");
// Another way of measuring: measured again (see FlxDropMeter).
constexpr int kLevelsVersion = 2;
const QString kManifest = QStringLiteral("originals.json");
// So close to the target that a song is left as it is.
constexpr double kNearEnoughDb = 0.5;
// After writing: the drop may be off by this much (the dither, the rounding of an MP3).
constexpr double kCheckDb = 0.3;

QString pathOf(const QString& url) {
    const QUrl file(url);
    return QDir::cleanPath(file.isLocalFile() ? file.toLocalFile() : url);
}

qint64 timeOf(const QString& path) {
    return QFileInfo(path).lastModified().toMSecsSinceEpoch();
}

QString hashOf(const QByteArray& bytes) {
    return QString::fromLatin1(
            QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

bool readAll(const QString& path, QByteArray* pBytes) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    *pBytes = file.readAll();
    return file.error() == QFileDevice::NoError && pBytes->size() == file.size();
}

// Into the same file (not a new one in its place: it keeps its date of creation and rights).
bool writeInto(const QString& path, const QByteArray& bytes, QString* pError) {
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) {
        *pError = QStringLiteral("in use by another program or write-protected");
        return false;
    }
    if (file.write(bytes) != bytes.size() || !file.resize(bytes.size()) || !file.flush()) {
        *pError = QStringLiteral("could not be written: %1").arg(file.errorString());
        return false;
    }
    file.close();
    QByteArray now;
    if (!readAll(path, &now) || now != bytes) {
        *pError = QStringLiteral("could not be written completely");
        return false;
    }
    return true;
}

void setTime(const QString& path, qint64 millis) {
    QFile file(path);
    if (file.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) {
        file.setFileTime(QDateTime::fromMSecsSinceEpoch(millis),
                QFileDevice::FileModificationTime);
    }
}

// Nothing left to take back (an entry of the manifest).
bool isSettled(const QJsonObject& file) {
    const QString state = file.value(QStringLiteral("state")).toString();
    return state == QLatin1String("back") || state == QLatin1String("kept");
}

} // namespace

// One run of apply() or undo(), shared by the threads. `files` is what stands in the manifest:
// [{ path, backup, before, after, time, change, drop, peak, state }]; state "writing" (written
// down before the file is touched), "changed", "back", "kept" (it cannot be taken back any more).
struct QmlNormalizerProxy::Run {
    struct Job {
        QString path;
        Level level;
        double change = 0.0;
        int entry = -1; // undo: its place in `files`
    };
    QPointer<QmlNormalizerProxy> pOwner;
    std::shared_ptr<std::atomic<bool>> pStop;
    QList<Job> jobs;
    QString folder;
    QString time;
    double target = 0.0;
    QMutex mutex;
    QJsonArray files;

    bool save() { // (mutex is held)
        QSaveFile file(QDir(folder).filePath(kManifest));
        const QJsonObject root{{QStringLiteral("time"), time},
                {QStringLiteral("target"), target},
                {QStringLiteral("files"), files}};
        return file.open(QIODevice::WriteOnly) &&
                file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) > 0 &&
                file.commit();
    }
    bool setState(int entry, const QString& state) {
        const QMutexLocker lock(&mutex);
        QJsonObject file = files.at(entry).toObject();
        file.insert(QStringLiteral("state"), state);
        files.replace(entry, file);
        return save();
    }
    void report(const QString& path, const QString& error, const Level* pLevel) {
        const QPointer<QmlNormalizerProxy> pThis = pOwner;
        const Level level = pLevel ? *pLevel : Level();
        const bool changed = pLevel != nullptr;
        QMetaObject::invokeMethod(
                pOwner.data(),
                [pThis, path, error, level, changed]() {
                    if (!pThis) {
                        return;
                    }
                    if (changed) {
                        pThis->songDone(path, level);
                    }
                    pThis->step(path, error);
                },
                Qt::QueuedConnection);
    }
};

QmlNormalizerProxy::QmlNormalizerProxy(QObject* parent)
        : QObject(parent),
          m_pStop(std::make_shared<std::atomic<bool>>(false)) {
    // Half of the cores, as for the analysis: the rest stays free for the interface.
    // (A song that is changed is in memory as a whole.)
    m_pool.setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 1, 12));
    m_pool.setThreadPriority(QThread::LowPriority);
    loadLevels();
    findLastRun();
}

QmlNormalizerProxy::~QmlNormalizerProxy() {
    // A song that is being written is finished.
    *m_pStop = true;
    m_pool.clear();
    m_pool.waitForDone();
}

QString QmlNormalizerProxy::backupFolder() const {
    const QString own = QmlConfigProxy::get()
            ? QmlConfigProxy::get()->getValue<QString>(
                      ConfigKey(QStringLiteral("[FLXXX3]"), QStringLiteral("backup_dir")), QString())
            : QString();
    return own.isEmpty()
            ? QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                      .filePath(QStringLiteral("FLXXX3-Backups"))
            : own;
}

double QmlNormalizerProxy::freeSpace() const {
    QDir folder(backupFolder());
    while (!folder.exists() && folder.cdUp()) {
    }
    return static_cast<double>(QStorageInfo(folder).bytesAvailable());
}

void QmlNormalizerProxy::loadLevels() {
    if (!QmlConfigProxy::get()) {
        return;
    }
    QByteArray bytes;
    if (!readAll(QDir(QmlConfigProxy::get()->getSettingsPath()).filePath(kLevelsFile), &bytes)) {
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(bytes).object();
    if (root.value(QStringLiteral("version")).toInt() != kLevelsVersion) {
        return;
    }
    const QJsonObject files = root.value(QStringLiteral("files")).toObject();
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        const QJsonArray v = it.value().toArray();
        if (v.size() == 7) {
            m_levels.insert(it.key(),
                    Level{static_cast<qint64>(v.at(0).toDouble()),
                            static_cast<qint64>(v.at(1).toDouble()),
                            static_cast<qint64>(v.at(2).toDouble()),
                            v.at(3).toDouble(),
                            v.at(4).toDouble(),
                            v.at(5).toDouble(),
                            v.at(6).toDouble()});
        }
    }
}

void QmlNormalizerProxy::saveLevels() const {
    if (!QmlConfigProxy::get()) {
        return;
    }
    QJsonObject files;
    for (auto it = m_levels.constBegin(); it != m_levels.constEnd(); ++it) {
        const Level& level = it.value();
        files.insert(it.key(),
                QJsonArray{static_cast<double>(level.size),
                        static_cast<double>(level.time),
                        static_cast<double>(level.frames),
                        level.average,
                        level.drop,
                        level.seconds,
                        level.peak});
    }
    QSaveFile file(QDir(QmlConfigProxy::get()->getSettingsPath()).filePath(kLevelsFile));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{QStringLiteral("version"), kLevelsVersion},
                                         {QStringLiteral("files"), files}})
                           .toJson(QJsonDocument::Compact));
        file.commit();
    }
}

const QmlNormalizerProxy::Level* QmlNormalizerProxy::known(const QString& path) const {
    const auto it = m_levels.constFind(RekordboxFeature::localKey(path));
    const QFileInfo info(path);
    if (it == m_levels.constEnd() || it->size != info.size() || it->time != timeOf(path)) {
        return nullptr;
    }
    return &it.value();
}

QmlNormalizerProxy::Level QmlNormalizerProxy::levelOf(
        const QString& path, const FlxLevelResult& result) {
    return Level{QFileInfo(path).size(),
            timeOf(path),
            result.frames,
            result.loudness.averageLufs,
            result.loudness.dropLufs,
            result.loudness.dropSeconds,
            result.loudness.peak};
}

void QmlNormalizerProxy::begin(const QString& what, int total) {
    m_pStop = std::make_shared<std::atomic<bool>>(false);
    m_running = what;
    m_done = 0;
    m_good = 0;
    m_total = total;
    m_summary.clear();
    m_problems.clear();
    m_changedUrls.clear();
    m_time.start();
    emit changed();
}

void QmlNormalizerProxy::step(const QString& path, const QString& error) {
    ++m_done;
    if (error.isEmpty()) {
        ++m_good;
    } else if (error != QLatin1String("stopped")) {
        m_problems.append(QFileInfo(path).fileName() + QStringLiteral(": ") + error);
        kLogger.warning() << m_running << "not possible:" << path << error;
    }
    if (m_done >= m_total) {
        finish();
    } else {
        emit changed();
    }
}

void QmlNormalizerProxy::finish() {
    const bool stopped = *m_pStop;
    const QString songs = m_good == 1 ? QStringLiteral("1 song") : QStringLiteral("%1 songs").arg(m_good);
    if (m_running == QLatin1String("writing")) {
        m_summary = songs + QStringLiteral(" normalized and checked");
    } else if (m_running == QLatin1String("undoing")) {
        m_summary = songs + QStringLiteral(" as before");
    } else if (m_running == QLatin1String("measuring")) {
        m_summary = songs + QStringLiteral(" measured");
    } else if (m_running == QLatin1String("converting")) {
        m_summary = songs + QStringLiteral(" converted and checked");
    }
    if (stopped) {
        m_summary += QStringLiteral(", stopped");
    }
    if (!m_problems.isEmpty()) {
        m_summary += QStringLiteral(", %1 not possible").arg(m_problems.size());
    }
    kLogger.warning() << m_running << "ended:" << m_summary << "|" << m_time.elapsed() / 1000 << "s";
    const bool files = m_running == QLatin1String("writing") ||
            m_running == QLatin1String("undoing");
    const bool made = m_running == QLatin1String("converting") && m_good > 0;
    m_running.clear();
    m_pRun.reset();
    saveLevels();
    if (files) {
        findLastRun();
    }
    emit changed();
    if (!m_changedUrls.isEmpty()) {
        emit filesChanged(std::exchange(m_changedUrls, {}));
    }
    if (made) {
        emit filesMade(m_convertFolder);
    }
}

void QmlNormalizerProxy::stop() {
    *m_pStop = true;
}

void QmlNormalizerProxy::measure(const QStringList& urls) {
    if (!m_running.isEmpty()) {
        return;
    }
    QStringList paths;
    m_unreadable.clear();
    for (const QString& url : urls) {
        const QString path = pathOf(url);
        if (flxLevelKind(path) != FlxLevelKind::None && QFileInfo::exists(path) && !known(path) &&
                !paths.contains(path)) {
            paths.append(path);
        }
    }
    if (paths.isEmpty()) {
        m_summary.clear();
        m_problems.clear();
        emit changed();
        return;
    }
    begin(QStringLiteral("measuring"), static_cast<int>(paths.size()));
    const QPointer<QmlNormalizerProxy> pThis(this);
    const auto pStop = m_pStop;
    for (const QString& path : std::as_const(paths)) {
        m_pool.start([pThis, pStop, path]() {
            FlxLevelResult result;
            if (*pStop) {
                result.error = QStringLiteral("stopped");
            } else {
                result = flxMeasureLevel(path, pStop.get());
            }
            const Level level = levelOf(path, result);
            QMetaObject::invokeMethod(
                    pThis.data(),
                    [pThis, path, result, level]() {
                        if (!pThis) {
                            return;
                        }
                        if (result.ok) {
                            pThis->m_levels.insert(RekordboxFeature::localKey(path), level);
                        } else if (result.error != QLatin1String("stopped")) {
                            pThis->m_unreadable.insert(path, result.error);
                        }
                        pThis->step(path, result.ok ? QString() : result.error);
                    },
                    Qt::QueuedConnection);
        });
    }
}

QmlNormalizerProxy::Plan QmlNormalizerProxy::planFor(
        const Level& level, FlxLevelKind kind, double target, double nearEnough) {
    Plan plan;
    double change = target - level.drop;
    if (std::abs(change) <= nearEnough) {
        return plan;
    }
    // Louder only as far as nothing clips: no limiter, the song stays a little quieter then.
    const double room = level.peak > 0.0 ? std::max(0.0, -20.0 * std::log10(level.peak)) : 0.0;
    if (change > room) {
        change = room;
        plan.lessThanWanted = true;
    }
    if (kind == FlxLevelKind::Mp3) {
        double steps = std::round(change / kFlxMp3StepDb);
        if (steps * kFlxMp3StepDb > room) {
            steps = std::floor(room / kFlxMp3StepDb);
        }
        change = steps * kFlxMp3StepDb;
    }
    plan.change = change;
    plan.possible = std::abs(change) >= 0.1;
    return plan;
}

QVariantList QmlNormalizerProxy::rows(const QStringList& urls, double target) const {
    QVariantList rows;
    rows.reserve(urls.size());
    for (const QString& url : urls) {
        const QString path = pathOf(url);
        const QFileInfo info(path);
        const FlxLevelKind kind = flxLevelKind(path);
        QVariantMap row{{QStringLiteral("url"), url},
                {QStringLiteral("file"), info.fileName()},
                {QStringLiteral("kind"), info.suffix().toUpper()},
                {QStringLiteral("size"), static_cast<double>(info.size())}};
        QString state;
        QString note;
        if (!info.exists()) {
            state = QStringLiteral("no");
            note = QStringLiteral("file is missing");
        } else if (kind == FlxLevelKind::None) {
            state = QStringLiteral("no");
            note = info.suffix().toUpper() + QStringLiteral(" cannot be changed");
        } else if (m_unreadable.contains(path)) {
            state = QStringLiteral("no");
            note = m_unreadable.value(path);
        } else if (const Level* pLevel = known(path)) {
            const Plan plan = planFor(*pLevel, kind, target, kNearEnoughDb);
            state = plan.possible ? QStringLiteral("change") : QStringLiteral("ok");
            if (plan.lessThanWanted) {
                note = QStringLiteral("no louder, it would clip");
            }
            row.insert(QStringLiteral("drop"), pLevel->drop);
            row.insert(QStringLiteral("at"), pLevel->seconds);
            row.insert(QStringLiteral("change"), plan.change);
            row.insert(QStringLiteral("after"), pLevel->drop + plan.change);
        } else {
            state = QStringLiteral("open");
        }
        row.insert(QStringLiteral("state"), state);
        row.insert(QStringLiteral("note"), note);
        rows.append(row);
    }
    return rows;
}

QString QmlNormalizerProxy::apply(const QStringList& urls, double target) {
    if (!m_running.isEmpty()) {
        return QStringLiteral("Something is still running.");
    }
#ifdef FLXXX3_REKORDBOX_DB
    if (RekordboxMasterDb::rekordboxRunning()) {
        return QStringLiteral("Close rekordbox first.");
    }
#endif
    auto pRun = std::make_shared<Run>();
    qint64 bytes = 0;
    QStringList loaded;
    QSet<QString> seen;
    for (const QString& url : urls) {
        const QString path = pathOf(url);
        const Level* pLevel = known(path);
        if (!pLevel || seen.contains(path)) {
            continue;
        }
        seen.insert(path);
        const Plan plan = planFor(*pLevel, flxLevelKind(path), target, kNearEnoughDb);
        if (!plan.possible) {
            continue;
        }
        if (PlayerInfo::instance().isFileLoaded(path)) {
            loaded.append(path);
            continue;
        }
        pRun->jobs.append(Run::Job{path, *pLevel, plan.change});
        bytes += pLevel->size;
    }
    if (pRun->jobs.isEmpty()) {
        return loaded.isEmpty() ? QStringLiteral("There is nothing to change.")
                                : QStringLiteral("The song is loaded in a deck.");
    }
    if (freeSpace() < static_cast<double>(bytes) + 1e9) {
        return QStringLiteral("Not enough free space for the originals (%1 GB needed).")
                .arg(static_cast<double>(bytes) / 1e9 + 1.0, 0, 'f', 1);
    }
    const QDateTime now = QDateTime::currentDateTime();
    pRun->time = now.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    pRun->folder = QDir(backupFolder())
                           .filePath(QStringLiteral("normalize-") +
                                   now.toString(QStringLiteral("yyyyMMdd-HHmmss")));
    pRun->target = target;
    if (QFileInfo::exists(pRun->folder) || !QDir().mkpath(pRun->folder)) {
        return QStringLiteral("The folder for the originals cannot be made: ") + pRun->folder;
    }
    begin(QStringLiteral("writing"), static_cast<int>(pRun->jobs.size() + loaded.size()));
    kLogger.warning() << "normalizing" << pRun->jobs.size() << "songs to" << target
                      << "LUFS in the drop, originals in" << pRun->folder;
    pRun->pOwner = this;
    pRun->pStop = m_pStop;
    m_pRun = pRun;
    for (const QString& path : std::as_const(loaded)) {
        step(path, QStringLiteral("loaded in a deck"));
    }
    for (int i = 0; i < pRun->jobs.size(); ++i) {
        m_pool.start([pRun, i]() { writeOne(pRun, i); });
    }
    return {};
}

// static
void QmlNormalizerProxy::writeOne(const std::shared_ptr<Run>& pRun, int index) {
    const Run::Job& job = pRun->jobs.at(index);
    const auto fail = [&](const QString& error) { pRun->report(job.path, error, nullptr); };
    if (*pRun->pStop) {
        return fail(QStringLiteral("stopped"));
    }
    if (PlayerInfo::instance().isFileLoaded(job.path)) {
        return fail(QStringLiteral("loaded in a deck"));
    }
    if (QFileInfo(job.path).size() != job.level.size || timeOf(job.path) != job.level.time) {
        return fail(QStringLiteral("the file has just changed, measure it again"));
    }
    QByteArray before;
    if (!readAll(job.path, &before)) {
        return fail(QStringLiteral("cannot be read"));
    }
    QString error;
    const QByteArray after =
            flxChangeLevel(before, flxLevelKind(job.path), job.change, &error);
    if (after.isEmpty()) {
        return fail(error);
    }
    // The original first, checked, and written down where it belongs.
    const QString backup = QStringLiteral("%1 %2")
                                   .arg(index + 1, 4, 10, QLatin1Char('0'))
                                   .arg(QFileInfo(job.path).fileName());
    const QString backupPath = QDir(pRun->folder).filePath(backup);
    {
        QFile file(backupPath);
        QByteArray saved;
        if (!file.open(QIODevice::WriteOnly) || file.write(before) != before.size() ||
                !file.flush()) {
            return fail(QStringLiteral("the original cannot be saved"));
        }
        file.close();
        if (!readAll(backupPath, &saved) || saved != before) {
            return fail(QStringLiteral("the original cannot be saved"));
        }
        setTime(backupPath, job.level.time);
    }
    int entry = -1;
    {
        const QMutexLocker lock(&pRun->mutex);
        entry = static_cast<int>(pRun->files.size());
        pRun->files.append(QJsonObject{{QStringLiteral("path"), job.path},
                {QStringLiteral("backup"), backup},
                {QStringLiteral("before"), hashOf(before)},
                {QStringLiteral("after"), hashOf(after)},
                {QStringLiteral("time"), static_cast<double>(job.level.time)},
                {QStringLiteral("change"), job.change},
                {QStringLiteral("drop"), job.level.drop},
                {QStringLiteral("average"), job.level.average},
                {QStringLiteral("seconds"), job.level.seconds},
                {QStringLiteral("peak"), job.level.peak},
                {QStringLiteral("frames"), static_cast<double>(job.level.frames)},
                {QStringLiteral("state"), QStringLiteral("writing")}});
        if (!pRun->save()) {
            return fail(QStringLiteral("the list of the originals cannot be saved"));
        }
    }
    const auto putBack = [&](const QString& reason) {
        QString problem;
        const bool back = writeInto(job.path, before, &problem);
        if (back) {
            setTime(job.path, job.level.time);
            pRun->setState(entry, QStringLiteral("back"));
        }
        fail(reason +
                (back ? QStringLiteral(", the original is back")
                      : QStringLiteral(", the original is in ") + pRun->folder));
    };
    if (!writeInto(job.path, after, &error)) {
        QByteArray now;
        if (readAll(job.path, &now) && now == before) {
            pRun->setState(entry, QStringLiteral("back"));
            return fail(error);
        }
        return putBack(error);
    }
    // Is it what it should be?
    const FlxLevelResult result = flxMeasureLevel(job.path);
    if (!result.ok || result.frames != job.level.frames ||
            std::abs(result.loudness.dropLufs - (job.level.drop + job.change)) > kCheckDb) {
        kLogger.warning() << "check failed:" << job.path << result.error << "frames"
                          << result.frames << "of" << job.level.frames << "drop"
                          << result.loudness.dropLufs << "wanted" << job.level.drop + job.change;
        return putBack(QStringLiteral("not as loud as expected"));
    }
    if (!pRun->setState(entry, QStringLiteral("changed"))) {
        kLogger.warning() << "the list of the originals was not saved" << pRun->folder;
    }
    const Level level = levelOf(job.path, result);
    pRun->report(job.path, QString(), &level);
}

QString QmlNormalizerProxy::undo() {
    if (!m_running.isEmpty()) {
        return QStringLiteral("Something is still running.");
    }
#ifdef FLXXX3_REKORDBOX_DB
    if (RekordboxMasterDb::rekordboxRunning()) {
        return QStringLiteral("Close rekordbox first.");
    }
#endif
    const QString folder = m_lastRun.value(QStringLiteral("folder")).toString();
    QByteArray bytes;
    if (folder.isEmpty() || !readAll(QDir(folder).filePath(kManifest), &bytes)) {
        return QStringLiteral("There is nothing to take back.");
    }
    const QJsonObject root = QJsonDocument::fromJson(bytes).object();
    auto pRun = std::make_shared<Run>();
    pRun->folder = folder;
    pRun->time = root.value(QStringLiteral("time")).toString();
    pRun->target = root.value(QStringLiteral("target")).toDouble();
    pRun->files = root.value(QStringLiteral("files")).toArray();
    for (int i = 0; i < pRun->files.size(); ++i) {
        const QJsonObject file = pRun->files.at(i).toObject();
        if (isSettled(file)) {
            continue;
        }
        Run::Job job;
        job.path = file.value(QStringLiteral("path")).toString();
        job.entry = i;
        job.level.time = static_cast<qint64>(file.value(QStringLiteral("time")).toDouble());
        job.level.frames = static_cast<qint64>(file.value(QStringLiteral("frames")).toDouble());
        job.level.average = file.value(QStringLiteral("average")).toDouble();
        job.level.drop = file.value(QStringLiteral("drop")).toDouble();
        job.level.seconds = file.value(QStringLiteral("seconds")).toDouble();
        job.level.peak = file.value(QStringLiteral("peak")).toDouble();
        pRun->jobs.append(job);
    }
    if (pRun->jobs.isEmpty()) {
        return QStringLiteral("There is nothing to take back.");
    }
    begin(QStringLiteral("undoing"), static_cast<int>(pRun->jobs.size()));
    kLogger.warning() << "taking back" << pRun->jobs.size() << "songs from" << folder;
    pRun->pOwner = this;
    pRun->pStop = m_pStop;
    m_pRun = pRun;
    for (int i = 0; i < pRun->jobs.size(); ++i) {
        m_pool.start([pRun, i]() { undoOne(pRun, i); });
    }
    return {};
}

// static
void QmlNormalizerProxy::undoOne(const std::shared_ptr<Run>& pRun, int index) {
    const Run::Job& job = pRun->jobs.at(index);
    const auto fail = [&](const QString& error) { pRun->report(job.path, error, nullptr); };
    if (*pRun->pStop) {
        return fail(QStringLiteral("stopped"));
    }
    if (PlayerInfo::instance().isFileLoaded(job.path)) {
        return fail(QStringLiteral("loaded in a deck"));
    }
    QJsonObject entry;
    {
        const QMutexLocker lock(&pRun->mutex);
        entry = pRun->files.at(job.entry).toObject();
    }
    QByteArray original;
    if (!readAll(QDir(pRun->folder).filePath(entry.value(QStringLiteral("backup")).toString()),
                &original) ||
            hashOf(original) != entry.value(QStringLiteral("before")).toString()) {
        pRun->setState(job.entry, QStringLiteral("kept"));
        return fail(QStringLiteral("its original is not there or damaged"));
    }
    QByteArray now;
    if (!readAll(job.path, &now)) {
        return fail(QStringLiteral("cannot be read (moved or renamed?)"));
    }
    const QString hash = hashOf(now);
    if (hash != entry.value(QStringLiteral("before")).toString()) {
        // "writing": the app ended in the middle of it, the file is neither the one nor the other.
        if (hash != entry.value(QStringLiteral("after")).toString() &&
                entry.value(QStringLiteral("state")).toString() != QLatin1String("writing")) {
            pRun->setState(job.entry, QStringLiteral("kept"));
            return fail(QStringLiteral("changed since then (new tags?), it stays as it is"));
        }
        QString error;
        if (!writeInto(job.path, original, &error)) {
            return fail(error);
        }
    }
    setTime(job.path, job.level.time);
    pRun->setState(job.entry, QStringLiteral("back"));
    Level level = job.level;
    level.size = original.size();
    level.time = timeOf(job.path);
    pRun->report(job.path, QString(), &level);
}

// The file is another one now: AUTO GAIN gets its new loudness.
void QmlNormalizerProxy::songDone(const QString& path, const Level& level) {
    m_levels.insert(RekordboxFeature::localKey(path), level);
    const QUrl url = QUrl::fromLocalFile(path);
    m_changedUrls.append(url.toString());
    Library* pLibrary = QmlLibraryProxy::get();
    if (!pLibrary || !pLibrary->trackCollectionManager()) {
        return;
    }
    const QList<TrackId> ids =
            pLibrary->trackCollectionManager()->resolveTrackIdsFromUrls({url}, false);
    const TrackPointer pTrack = ids.isEmpty() || !ids.first().isValid()
            ? TrackPointer()
            : pLibrary->trackCollectionManager()->getTrackById(ids.first());
    if (pTrack) {
        // (Written into the library when the last one using the track lets go of it.)
        pTrack->setReplayGain(ReplayGainSettings::fromDrop(level.drop, level.peak));
    }
}

// ---- Convert ----

namespace {

struct ConvertOptions {
    explicit ConvertOptions(const QVariantMap& options)
            : folder(QDir::cleanPath(options.value(QStringLiteral("folder")).toString())),
              normalize(options.value(QStringLiteral("normalize")).toBool()),
              target(options.value(QStringLiteral("target")).toDouble()) {
        if (options.value(QStringLiteral("folder")).toString().isEmpty()) {
            folder.clear();
        }
        const QString format = options.value(QStringLiteral("format")).toString();
        keep = format == QLatin1String("same");
        keepMp3 = options.value(QStringLiteral("keepMp3"), true).toBool();
        for (const FlxLevelKind one : {FlxLevelKind::Aiff,
                     FlxLevelKind::Wav,
                     FlxLevelKind::Flac,
                     FlxLevelKind::Mp3}) {
            if (flxSuffixOf(one) == format) {
                kind = one;
            }
        }
        const QVariantMap given = options.value(QStringLiteral("bases")).toMap();
        for (auto it = given.cbegin(); it != given.cend(); ++it) {
            baseOf.insert(pathOf(it.key()), it.value().toString());
        }
        bases = options.value(QStringLiteral("roots")).toStringList();
        for (QString& base : bases) {
            base = base.isEmpty() ? QString() : withSlash(base);
        }
    }
    // (A drive, "C:/", has its slash already.)
    static QString withSlash(const QString& folder) {
        const QString clean = QDir::cleanPath(folder);
        return clean.endsWith(QLatin1Char('/')) ? clean : clean + QLatin1Char('/');
    }
    // None: the format of this song cannot be written.
    FlxLevelKind kindFor(const QString& path) const {
        const FlxLevelKind now = flxLevelKind(path);
        return keep || (keepMp3 && now == FlxLevelKind::Mp3) ? now : kind;
    }
    // Where the new file of a song goes, below `folder`.
    QString placeOf(const QString& path) const {
        const QFileInfo info(path);
        const QString place = keep
                ? info.fileName()
                : info.completeBaseName() + QLatin1Char('.') + flxSuffixOf(kindFor(path));
        // The folder it was dropped with first, then the music folders.
        QStringList all = bases;
        if (const QString own = baseOf.value(path); !own.isEmpty()) {
            all = {withSlash(own)};
        }
        for (const QString& base : std::as_const(all)) {
            if (base.size() > 1 && path.startsWith(base, Qt::CaseInsensitive)) {
                const QString below = info.path().mid(base.size());
                return below.isEmpty() ? place : below + QLatin1Char('/') + place;
            }
        }
        return place;
    }
    QString folder;
    bool normalize = false;
    double target = 0.0;
    FlxLevelKind kind = FlxLevelKind::None;
    bool keep = false;   // every song keeps its format
    bool keepMp3 = true; // MP3s do, whatever the others get
    QStringList bases;
    QHash<QString, QString> baseOf;
};

// What FLXXX3 can read and what may be in a music folder.
bool isMusic(const QString& path) {
    static const QSet<QString> kSuffixes{QStringLiteral("aif"),
            QStringLiteral("aiff"),
            QStringLiteral("wav"),
            QStringLiteral("flac"),
            QStringLiteral("mp3"),
            QStringLiteral("m4a"),
            QStringLiteral("ogg"),
            QStringLiteral("opus")};
    return kSuffixes.contains(QFileInfo(path).suffix().toLower());
}

} // namespace

struct QmlNormalizerProxy::ConvertJob {
    QPointer<QmlNormalizerProxy> pOwner;
    std::shared_ptr<std::atomic<bool>> pStop;
    QString from;
    QString to;
    FlxLevelKind kind = FlxLevelKind::None;
    bool normalize = false;
    double target = 0.0;
    bool measured = false;
    Level level;
};

QStringList QmlNormalizerProxy::musicIn(const QString& folder) const {
    QStringList paths;
    QDirIterator it(folder, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (isMusic(path) && !it.fileName().startsWith(QLatin1Char('~')) &&
                !it.fileName().startsWith(QLatin1String("._"))) {
            paths.append(path);
        }
    }
    paths.sort(Qt::CaseInsensitive);
    for (QString& path : paths) {
        path = QUrl::fromLocalFile(path).toString();
    }
    return paths;
}

QVariantList QmlNormalizerProxy::musicFrom(const QVariantList& places) const {
    QVariantList songs;
    for (const QVariant& place : places) {
        const QUrl url = place.toUrl();
        const QString path = url.isLocalFile() ? QDir::cleanPath(url.toLocalFile())
                                               : pathOf(place.toString());
        const QFileInfo info(path);
        // (A whole drive has no name: its folders are kept from the drive on.)
        const QString base = info.isDir() && info.fileName().isEmpty() ? path : info.path();
        const auto add = [&](const QString& song) {
            songs.append(QVariantMap{
                    {QStringLiteral("url"), song}, {QStringLiteral("base"), base}});
        };
        if (info.isDir()) {
            const QStringList inside = musicIn(path);
            for (const QString& song : inside) {
                add(song);
            }
        } else if (info.isFile() && isMusic(path)) {
            add(QUrl::fromLocalFile(path).toString());
        }
    }
    return songs;
}

QVariantList QmlNormalizerProxy::convertRows(
        const QStringList& urls, const QVariantMap& options) const {
    const ConvertOptions wanted(options);
    QVariantList rows;
    rows.reserve(urls.size());
    QSet<QString> places;
    for (const QString& url : urls) {
        const QString path = pathOf(url);
        const QFileInfo info(path);
        const QString place = wanted.placeOf(path);
        const FlxLevelKind kind = wanted.kindFor(path);
        QString state = QStringLiteral("convert");
        QString note;
        if (!info.exists()) {
            state = QStringLiteral("no");
            note = QStringLiteral("file is missing");
        } else if (!isMusic(path)) {
            state = QStringLiteral("no");
            note = info.suffix().toUpper() + QStringLiteral(" cannot be read");
        } else if (m_unreadable.contains(path)) {
            state = QStringLiteral("no");
            note = m_unreadable.value(path);
        } else if (wanted.keep && kind == FlxLevelKind::None) {
            state = QStringLiteral("no");
            note = info.suffix().toUpper() + QStringLiteral(": choose a format");
        } else if (!wanted.folder.isEmpty() && kind == flxLevelKind(path) &&
                path.startsWith(wanted.folder + QLatin1Char('/'), Qt::CaseInsensitive)) {
            // (Made before, or the folder for the new files was dropped too.)
            state = QStringLiteral("there");
            note = QStringLiteral("already in that folder");
        } else if (!wanted.folder.isEmpty() &&
                QFileInfo::exists(wanted.folder + QLatin1Char('/') + place)) {
            state = QStringLiteral("there");
            note = QStringLiteral("there already");
        } else if (places.contains(place.toLower())) {
            state = QStringLiteral("no");
            note = QStringLiteral("same name as another song");
        } else if (!wanted.keep && kind == FlxLevelKind::Mp3 && wanted.kind != kind) {
            note = QStringLiteral("stays MP3");
        }
        places.insert(place.toLower());
        QVariantMap row{{QStringLiteral("url"), url},
                {QStringLiteral("file"), info.fileName()},
                {QStringLiteral("kind"), info.suffix().toUpper()},
                {QStringLiteral("out"),
                        kind == flxLevelKind(path) ? info.suffix().toUpper()
                                                   : flxSuffixOf(kind).toUpper()},
                {QStringLiteral("size"), static_cast<double>(info.size())},
                {QStringLiteral("to"), place},
                {QStringLiteral("state"), state}};
        if (const Level* pLevel = known(path)) {
            const Plan plan = planFor(*pLevel,
                    // (Steps only when the MP3 itself is taken over.)
                    flxLevelKind(path) == FlxLevelKind::Mp3 && kind == FlxLevelKind::Mp3
                            ? FlxLevelKind::Mp3
                            : FlxLevelKind::Aiff,
                    wanted.target,
                    0.05);
            const double change = wanted.normalize ? plan.change : 0.0;
            row.insert(QStringLiteral("drop"), pLevel->drop);
            row.insert(QStringLiteral("change"), change);
            row.insert(QStringLiteral("after"), pLevel->drop + change);
            if (wanted.normalize && plan.lessThanWanted && note.isEmpty()) {
                note = QStringLiteral("no louder, it would clip");
            }
        }
        row.insert(QStringLiteral("note"), note);
        rows.append(row);
    }
    return rows;
}

QString QmlNormalizerProxy::convert(const QStringList& urls, const QVariantMap& options) {
    if (!m_running.isEmpty()) {
        return QStringLiteral("Something is still running.");
    }
    const ConvertOptions wanted(options);
    if (wanted.keep && !wanted.normalize) {
        return QStringLiteral("Choose a format or turn Normalize on.");
    }
    if (!wanted.keep && wanted.kind == FlxLevelKind::None) {
        return QStringLiteral("Choose a format first.");
    }
    if (wanted.folder.isEmpty() || !QDir(wanted.folder).exists()) {
        return QStringLiteral("Choose the folder for the new files first.");
    }
    QList<std::shared_ptr<ConvertJob>> jobs;
    double bytes = 0.0;
    const QVariantList rows = convertRows(urls, options);
    for (const QVariant& entry : rows) {
        const QVariantMap row = entry.toMap();
        if (row.value(QStringLiteral("state")).toString() != QLatin1String("convert")) {
            continue;
        }
        auto pJob = std::make_shared<ConvertJob>();
        pJob->from = pathOf(row.value(QStringLiteral("url")).toString());
        pJob->to = wanted.folder + QLatin1Char('/') + row.value(QStringLiteral("to")).toString();
        pJob->kind = wanted.kindFor(pJob->from);
        pJob->normalize = wanted.normalize;
        pJob->target = wanted.target;
        if (const Level* pLevel = known(pJob->from)) {
            pJob->measured = true;
            pJob->level = *pLevel;
        }
        // Packed files get up to about seven times as big as AIFF or WAV.
        const double size = row.value(QStringLiteral("size")).toDouble();
        const FlxLevelKind old = flxLevelKind(pJob->from);
        const bool big = pJob->kind == FlxLevelKind::Aiff || pJob->kind == FlxLevelKind::Wav;
        bytes += size *
                (old == FlxLevelKind::None ||
                                        (old == FlxLevelKind::Mp3 && old != pJob->kind)
                                ? (big ? 7.0 : 5.0)
                                : old == FlxLevelKind::Flac && big ? 2.5
                                                                   : 1.05);
        jobs.append(pJob);
    }
    if (jobs.isEmpty()) {
        return QStringLiteral("There is nothing to convert.");
    }
    const double space = static_cast<double>(QStorageInfo(wanted.folder).bytesAvailable());
    if (space < bytes + 2e8) {
        return QStringLiteral("Not enough free space there (up to %1 GB needed, %2 GB free).")
                .arg((bytes + 2e8) / 1e9, 0, 'f', 1)
                .arg(space / 1e9, 0, 'f', 1);
    }
    begin(QStringLiteral("converting"), static_cast<int>(jobs.size()));
    m_convertFolder = wanted.folder;
    kLogger.warning() << "converting" << jobs.size() << "songs to"
                      << (wanted.keep ? QStringLiteral("their own format")
                                      : flxSuffixOf(wanted.kind))
                      << (wanted.normalize ? QString::number(wanted.target, 'f', 1) +
                                                 QStringLiteral(" LUFS in the drop")
                                           : QStringLiteral("loudness as it is"))
                      << "into" << wanted.folder;
    for (const auto& pJob : std::as_const(jobs)) {
        pJob->pOwner = this;
        pJob->pStop = m_pStop;
        m_pool.start([pJob]() { convertOne(pJob); });
    }
    return {};
}

// static
void QmlNormalizerProxy::convertOne(const std::shared_ptr<ConvertJob>& pJob) {
    QString error;
    Level after;
    if (*pJob->pStop) {
        error = QStringLiteral("stopped");
    } else {
        FlxLevelResult before;
        if (pJob->measured) {
            before.ok = true;
            before.frames = pJob->level.frames;
            before.loudness.ok = true;
            before.loudness.averageLufs = pJob->level.average;
            before.loudness.dropLufs = pJob->level.drop;
            before.loudness.dropSeconds = pJob->level.seconds;
            before.loudness.peak = pJob->level.peak;
        } else {
            before = flxMeasureLevel(pJob->from, pJob->pStop.get());
            error = before.error;
            pJob->level = levelOf(pJob->from, before);
        }
        if (before.ok) {
            const bool steps = pJob->kind == FlxLevelKind::Mp3 &&
                    flxLevelKind(pJob->from) == FlxLevelKind::Mp3;
            const double change = pJob->normalize
                    ? planFor(pJob->level,
                              steps ? FlxLevelKind::Mp3 : FlxLevelKind::Aiff,
                              pJob->target,
                              0.05)
                              .change
                    : 0.0;
            const FlxConvertResult result = flxConvert(
                    pJob->from, pJob->to, pJob->kind, before, change, pJob->pStop.get());
            error = result.error;
            if (result.ok) {
                after = levelOf(pJob->to, result.after);
            }
        }
    }
    QMetaObject::invokeMethod(
            pJob->pOwner.data(),
            [pJob, error, after]() {
                const QPointer<QmlNormalizerProxy> pThis = pJob->pOwner;
                if (!pThis) {
                    return;
                }
                // Both are known now, for the next time.
                if (pJob->level.frames > 0) {
                    pThis->m_levels.insert(RekordboxFeature::localKey(pJob->from), pJob->level);
                }
                if (error.isEmpty()) {
                    pThis->m_levels.insert(RekordboxFeature::localKey(pJob->to), after);
                }
                pThis->step(pJob->from, error);
            },
            Qt::QueuedConnection);
}

void QmlNormalizerProxy::findLastRun() {
    QVariantMap last;
    const QDir folder(backupFolder());
    QStringList runs = folder.entryList(
            {QStringLiteral("normalize-*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    while (!runs.isEmpty() && last.isEmpty()) {
        const QString path = folder.filePath(runs.takeLast());
        QByteArray bytes;
        if (!readAll(QDir(path).filePath(kManifest), &bytes)) {
            continue;
        }
        const QJsonObject root = QJsonDocument::fromJson(bytes).object();
        int count = 0;
        for (const QJsonValue& file : root.value(QStringLiteral("files")).toArray()) {
            count += isSettled(file.toObject()) ? 0 : 1;
        }
        if (count > 0) {
            last = {{QStringLiteral("time"), root.value(QStringLiteral("time")).toString()},
                    {QStringLiteral("count"), count},
                    {QStringLiteral("folder"), path}};
        }
    }
    if (last != m_lastRun) {
        m_lastRun = last;
        emit lastRunChanged();
    }
}

} // namespace qml
} // namespace mixxx
