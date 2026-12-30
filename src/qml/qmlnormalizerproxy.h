#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJSEngine>
#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>
#include <memory>

#include "util/flxlevel.h"

namespace mixxx {
namespace qml {

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
/// FLXXX3 on the computer, PREPARATION > Normalize/Convert: brings the loudest drop of songs to one
/// loudness, in the files themselves (FlxLevel).
///
/// measure() reads the files (what was measured before and has not changed is kept), rows() says
/// what would change, apply() does it. For every song: the original goes into
/// Documents/FLXXX3-Backups/normalize-<time> and is checked there, then the file is written, and
/// then it is measured again; when that is not as expected the original comes back. undo() brings
/// back the originals of the last run. The files keep their name and place, so rekordbox keeps
/// the songs with cues and beat grid. Songs in a deck are left out.
///
/// The same for "Convert" (convertRows(), convert()): new files in another format in another
/// folder, with the same loudness if wanted; the old files are only read (FlxConvert).
class QmlNormalizerProxy : public QObject {
    Q_OBJECT
    /// "" (nothing runs), "measuring", "writing", "undoing", "converting".
    Q_PROPERTY(QString running READ running NOTIFY changed)
    Q_PROPERTY(int done READ done NOTIFY changed)
    Q_PROPERTY(int total READ total NOTIFY changed)
    /// What the last run did ("" before the first one), and the songs it could not do.
    Q_PROPERTY(QString summary READ summary NOTIFY changed)
    Q_PROPERTY(QStringList problems READ problems NOTIFY changed)
    /// The last run that can be taken back: { time, count, folder }, empty if there is none.
    Q_PROPERTY(QVariantMap lastRun READ lastRun NOTIFY lastRunChanged)
    QML_NAMED_ELEMENT(Normalizer)
    QML_SINGLETON
  public:
    explicit QmlNormalizerProxy(QObject* parent = nullptr);
    ~QmlNormalizerProxy() override;

    static QmlNormalizerProxy* create(
            QQmlEngine* pQmlEngine, [[maybe_unused]] QJSEngine* pJsEngine) {
        return new QmlNormalizerProxy(pQmlEngine);
    }

    QString running() const {
        return m_running;
    }
    int done() const {
        return m_done;
    }
    int total() const {
        return m_total;
    }
    QString summary() const {
        return m_summary;
    }
    QStringList problems() const {
        return m_problems;
    }
    QVariantMap lastRun() const {
        return m_lastRun;
    }

    Q_INVOKABLE void measure(const QStringList& urls);
    /// For every url: { url, file, kind, size, state, drop, change, after, note }.
    /// state: "change", "ok" (within half a dB, or no step of an MP3 is nearer), "no" (cannot
    /// be changed, note says why), "open" (not measured).
    Q_INVOKABLE QVariantList rows(const QStringList& urls, double target) const;
    /// Returns why not ("" when it runs).
    Q_INVOKABLE QString apply(const QStringList& urls, double target);
    Q_INVOKABLE QString undo();
    /// Convert. `options`: { format: "aif", "wav", "flac", "mp3", "same" (as the song is);
    /// keepMp3: MP3s stay MP3s whatever the format is (default); normalize; target (LUFS); folder: where the new files go; bases: url -> the folder it was
    /// taken from (musicFrom()); roots: the music folders, for songs without a base }. The
    /// folders below the base or the music folder are kept.
    /// For every url: { url, file, kind, out, size, state, note, to, drop, change, after }.
    /// state: "convert", "there" (the new file exists already), "no" (note says why). Without
    /// "drop" the song is not measured yet, that happens while converting.
    Q_INVOKABLE QVariantList convertRows(
            const QStringList& urls, const QVariantMap& options) const;
    /// Returns why not ("" when it runs).
    Q_INVOKABLE QString convert(const QStringList& urls, const QVariantMap& options);
    /// The music files in a folder and below, as urls.
    Q_INVOKABLE QStringList musicIn(const QString& folder) const;
    /// Files and folders (urls or paths, mixed, as they are dropped) -> { url, base } of every
    /// song. The base of a folder is the folder around it, so its own name is kept too.
    Q_INVOKABLE QVariantList musicFrom(const QVariantList& places) const;
    /// Measuring: gives up. Writing: the songs being written are finished.
    Q_INVOKABLE void stop();
    /// Free space where the originals go, in bytes.
    Q_INVOKABLE double freeSpace() const;

  signals:
    void changed();
    void lastRunChanged();
    /// The files of these songs are different now (their waveforms are out of date).
    void filesChanged(const QStringList& urls);
    /// convert() has made new files below this folder.
    void filesMade(const QString& folder);

  private:
    struct Level {
        qint64 size = 0;
        qint64 time = 0;
        qint64 frames = 0;
        double average = 0.0;
        double drop = 0.0;
        double seconds = 0.0;
        double peak = 0.0;
    };
    struct Plan {
        bool possible = false;
        double change = 0.0;
        bool lessThanWanted = false; // it would clip
    };
    struct Run;
    static Plan planFor(const Level& level,
            FlxLevelKind kind,
            double target,
            double nearEnough);
    struct ConvertJob;
    static void convertOne(const std::shared_ptr<ConvertJob>& pJob);
    static Level levelOf(const QString& path, const FlxLevelResult& result);
    static void writeOne(const std::shared_ptr<Run>& pRun, int index);
    static void undoOne(const std::shared_ptr<Run>& pRun, int index);
    const Level* known(const QString& path) const;
    void begin(const QString& what, int total);
    void step(const QString& path, const QString& error);
    void finish();
    void songDone(const QString& path, const Level& level);
    void loadLevels();
    void saveLevels() const;
    void findLastRun();
    QString backupFolder() const;

    QThreadPool m_pool;
    std::shared_ptr<std::atomic<bool>> m_pStop;
    std::shared_ptr<Run> m_pRun;
    QHash<QString, Level> m_levels;     // by RekordboxFeature::localKey()
    QHash<QString, QString> m_unreadable;
    QStringList m_changedUrls;
    QString m_convertFolder;
    QString m_running;
    int m_done = 0;
    int m_total = 0;
    int m_good = 0;
    QString m_summary;
    QStringList m_problems;
    QVariantMap m_lastRun;
    QElapsedTimer m_time;
};

} // namespace qml
} // namespace mixxx
