#pragma once

#include <QJSEngine>
#include <QObject>
#include <QQmlEngine>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include "analyzer/analyzerprogress.h"
#include "analyzer/trackanalysisscheduler.h"
#include "track/trackid.h"

namespace mixxx {
namespace qml {

// AI disclaimer: this file was written autonomously by an AI agent (Claude).
//
/// FLXXX3: the analysis of tracks (beat grid, BPM, key, waveform), started by hand for one or
/// many tracks.
///
/// `allowed` is set by the interface: on the computer only the PREPARATION mode analyses. In
/// the other modes a running batch waits and a track that is loaded gets no analysis (what is
/// stored is loaded). `measureLevels`: then the loudness for AUTO GAIN is still measured (music
/// player); off in the DJ mode of the computer, where nothing is calculated.
class QmlAnalysisProxy : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool allowed READ allowed WRITE setAllowed NOTIFY allowedChanged)
    Q_PROPERTY(bool measureLevels READ measureLevels WRITE setMeasureLevels NOTIFY
                    measureLevelsChanged)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    // The track the batch is at (from 1), of how many, and how far all of it is (0..1).
    Q_PROPERTY(int current READ current NOTIFY changed)
    Q_PROPERTY(int total READ total NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    // The last batch: files that could not be read.
    Q_PROPERTY(QStringList failed READ failed NOTIFY changed)
    QML_NAMED_ELEMENT(Analysis)
    QML_SINGLETON
  public:
    explicit QmlAnalysisProxy(QObject* parent = nullptr);
    ~QmlAnalysisProxy() override;

    static QmlAnalysisProxy* create(
            QQmlEngine* pQmlEngine, [[maybe_unused]] QJSEngine* pJsEngine) {
        return new QmlAnalysisProxy(pQmlEngine);
    }

    bool allowed() const {
        return m_allowed;
    }
    void setAllowed(bool allowed);
    bool measureLevels() const {
        return m_measureLevels;
    }
    void setMeasureLevels(bool measure);
    bool running() const {
        return static_cast<bool>(m_pScheduler);
    }
    int current() const {
        return m_current;
    }
    int total() const {
        return m_total;
    }
    double progress() const {
        return m_progress;
    }
    QStringList failed() const {
        return m_failed;
    }

    /// Analyses these files (file URLs); while a batch runs they are added to it.
    /// `again`: also those analysed before. Beat grid, BPM and key are replaced in FLXXX3
    /// (rekordbox stays as it is), cues, stars and comments stay.
    Q_INVOKABLE void analyze(const QStringList& urls, bool again = false);
    /// Beat grid, BPM and key of rekordbox again. Returns how many tracks got them.
    Q_INVOKABLE int backToRekordbox(const QStringList& urls);
    /// The files have another loudness now (Normalize): their stored waveforms are drawn again.
    /// Beat grid, key and the waveforms of rekordbox stay.
    Q_INVOKABLE void redrawWaveforms(const QStringList& urls);
    /// Music player: the loudness of the track that comes next, if it is not known yet. Measured
    /// only once it plays, a new track changed its loudness in the first seconds.
    Q_INVOKABLE void measureAhead(const QString& url);
    Q_INVOKABLE void stop();
    /// The track on this deck has no beat grid or no waveform.
    Q_INVOKABLE bool deckMissing(const QString& group) const;

  signals:
    void allowedChanged();
    void measureLevelsChanged();
    void changed();
    /// Tracks were analysed (in a batch or on a deck): the lists are out of date.
    void resultsChanged();

  private:
    void schedule(const QList<AnalyzerScheduledTrack>& tracks);
    void onTrackProgress(TrackId trackId, AnalyzerProgress progress);
    void onProgress(AnalyzerProgress trackProgress, int number, int total);
    void onFinished();
    void checkResults();
    int storedWaveforms() const;

    bool m_allowed = true;
    bool m_measureLevels = true;
    QString m_aheadUrl; // measured last by measureAhead()
    TrackAnalysisScheduler::Pointer m_pScheduler;
    QSet<TrackId> m_scheduled;
    QSet<TrackId> m_again; // of these: analysed before
    bool m_changed = false; // results that do not show in the number of waveforms
    QSet<TrackId> m_done; // analysed, perhaps not written into the library yet
    int m_current = 0;
    int m_total = 0;
    double m_progress = 0.0;
    QStringList m_failed;
    int m_storedWaveforms = 0;
    QTimer m_checkTimer;
};

} // namespace qml
} // namespace mixxx
