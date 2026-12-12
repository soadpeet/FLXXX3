#include "qml/qmlanalysisproxy.h"

#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <utility>

#include "library/library.h"
#include "library/rekordbox/rekordboxfeature.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "mixer/basetrackplayer.h"
#include "mixer/playermanager.h"
#include "moc_qmlanalysisproxy.cpp"
#include "qml/qmllibraryproxy.h"
#include "qml/qmlplayermanagerproxy.h"
#include "track/globaltrackcache.h"
#include "track/track.h"
#include "util/logger.h"

namespace mixxx {
namespace qml {

namespace {
const Logger kLogger("QmlAnalysis");
// The tracks are written into the library when the last one using them lets go of them.
constexpr int kCheckDelayMillis = 1500;
} // namespace

QmlAnalysisProxy::QmlAnalysisProxy(QObject* parent)
        : QObject(parent),
          m_pScheduler(TrackAnalysisScheduler::NullPointer()) {
    m_storedWaveforms = storedWaveforms();
    m_checkTimer.setSingleShot(true);
    m_checkTimer.setInterval(kCheckDelayMillis);
    connect(&m_checkTimer, &QTimer::timeout, this, &QmlAnalysisProxy::checkResults);
    if (const auto pPlayerManager = QmlPlayerManagerProxy::playerManager()) {
        connect(pPlayerManager.get(),
                &PlayerManager::trackAnalyzerIdle,
                &m_checkTimer,
                qOverload<>(&QTimer::start));
        connect(pPlayerManager.get(),
                &PlayerManager::trackAnalyzerProgress,
                this,
                [this](TrackId trackId, AnalyzerProgress progress) {
                    if (m_allowed && progress == kAnalyzerProgressDone) {
                        m_done.insert(trackId);
                    }
                });
    }
}

QmlAnalysisProxy::~QmlAnalysisProxy() {
    // Waits for the threads (no event loop any more that could delete it later).
    delete m_pScheduler.release();
}

void QmlAnalysisProxy::setAllowed(bool allowed) {
    if (allowed == m_allowed) {
        return;
    }
    m_allowed = allowed;
    if (const auto pPlayerManager = QmlPlayerManagerProxy::playerManager()) {
        pPlayerManager->setFullAnalysis(allowed);
    }
    if (m_pScheduler) {
        if (allowed) {
            m_pScheduler->resume();
        } else {
            m_pScheduler->suspend();
        }
    }
    emit allowedChanged();
}

void QmlAnalysisProxy::setMeasureLevels(bool measure) {
    if (measure == m_measureLevels) {
        return;
    }
    m_measureLevels = measure;
    if (const auto pPlayerManager = QmlPlayerManagerProxy::playerManager()) {
        pPlayerManager->setMeasureLevels(measure);
    }
    emit measureLevelsChanged();
}

void QmlAnalysisProxy::analyze(const QStringList& urls, bool again) {
    Library* pLibrary = QmlLibraryProxy::get();
    if (!m_allowed || !pLibrary || !pLibrary->trackCollectionManager()) {
        return;
    }
    QList<QUrl> files;
    for (const QString& url : urls) {
        const QUrl file(url);
        if (file.isLocalFile() && QFileInfo::exists(file.toLocalFile())) {
            files.append(file);
        }
    }
    const QList<TrackId> ids =
            pLibrary->trackCollectionManager()->resolveTrackIdsFromUrls(files, true);
    QList<AnalyzerScheduledTrack> tracks;
    for (const TrackId& id : ids) {
        if (id.isValid() && !m_scheduled.contains(id)) {
            m_scheduled.insert(id);
            AnalyzerTrack::Options options;
            if (again) {
                const TrackPointer pTrack = pLibrary->trackCollectionManager()->getTrackById(id);
                if (!pTrack) {
                    continue;
                }
                m_again.insert(id);
                options.again = true;
                // The waveform of rekordbox stays (it looks like those of the other tracks).
                options.waveformAgain =
                        !RekordboxFeature::hasLocalAnalysis(pTrack->getLocation());
            }
            tracks.append(AnalyzerScheduledTrack(id, options));
        }
    }
    if (tracks.isEmpty()) {
        return;
    }
    if (!m_pScheduler) {
        m_failed.clear();
        m_current = 1;
        m_total = 0;
        m_progress = 0.0;
        // Half of the cores: the rest stays free for the decks and the interface.
        m_pScheduler = pLibrary->createTrackAnalysisScheduler(
                std::max(1, QThread::idealThreadCount() / 2),
                static_cast<AnalyzerModeFlags>(AnalyzerModeFlags::WithBeats |
                        AnalyzerModeFlags::WithWaveform | AnalyzerModeFlags::LowPriority));
        connect(m_pScheduler.get(),
                &TrackAnalysisScheduler::trackProgress,
                this,
                &QmlAnalysisProxy::onTrackProgress);
        connect(m_pScheduler.get(),
                &TrackAnalysisScheduler::progress,
                this,
                &QmlAnalysisProxy::onProgress);
        connect(m_pScheduler.get(),
                &TrackAnalysisScheduler::finished,
                this,
                &QmlAnalysisProxy::onFinished);
    }
    m_total += tracks.size();
    kLogger.warning() << "Analysing" << tracks.size() << "tracks" << (again ? "again" : "");
    m_pScheduler->scheduleTracks(tracks);
    m_pScheduler->resume();
    emit changed();
}

void QmlAnalysisProxy::stop() {
    if (!m_pScheduler) {
        return;
    }
    kLogger.warning() << "Analysis stopped at" << m_current << "of" << m_total;
    onFinished();
}

void QmlAnalysisProxy::onTrackProgress(TrackId trackId, AnalyzerProgress progress) {
    if (progress == kAnalyzerProgressDone) {
        m_done.insert(trackId);
        if (m_again.contains(trackId) && QmlLibraryProxy::get()) {
            m_changed = true;
            RekordboxFeature::keepReanalysed(
                    QmlLibraryProxy::get()->trackCollectionManager()->getTrackById(trackId));
        }
    }
    if (progress != kAnalyzerProgressUnknown) {
        return;
    }
    // The file could not be read.
    Library* pLibrary = QmlLibraryProxy::get();
    const TrackPointer pTrack = pLibrary && pLibrary->trackCollectionManager()
            ? pLibrary->trackCollectionManager()->getTrackById(trackId)
            : TrackPointer();
    m_failed.append(pTrack ? QFileInfo(pTrack->getLocation()).fileName() : trackId.toString());
}

void QmlAnalysisProxy::onProgress(AnalyzerProgress trackProgress, int number, int total) {
    if (!m_pScheduler || total <= 0) {
        return;
    }
    m_total = total;
    m_current = std::clamp(number, 1, total);
    m_progress = std::clamp(
            (m_current - 1 + std::clamp<double>(trackProgress, 0.0, 1.0)) / total, 0.0, 1.0);
    emit changed();
}

void QmlAnalysisProxy::onFinished() {
    if (!m_pScheduler) {
        return;
    }
    kLogger.warning() << "Analysis ended," << m_failed.size() << "files could not be read"
                      << m_failed;
    m_pScheduler->disconnect(this);
    m_pScheduler.reset();
    m_scheduled.clear();
    m_again.clear();
    m_checkTimer.start();
    emit changed();
}

int QmlAnalysisProxy::backToRekordbox(const QStringList& urls) {
    Library* pLibrary = QmlLibraryProxy::get();
    if (!m_allowed || running() || !pLibrary || !pLibrary->trackCollectionManager()) {
        return 0;
    }
    int count = 0;
    for (const QString& url : urls) {
        const QList<TrackId> ids = pLibrary->trackCollectionManager()->resolveTrackIdsFromUrls(
                {QUrl(url)}, false);
        const TrackPointer pTrack = ids.isEmpty()
                ? TrackPointer()
                : pLibrary->trackCollectionManager()->getTrackById(ids.first());
        if (RekordboxFeature::restoreLocalAnalysis(pTrack)) {
            m_done.insert(ids.first());
            ++count;
        }
    }
    kLogger.warning() << "Beat grid of rekordbox again:" << count << "of" << urls.size();
    if (count > 0) {
        m_changed = true;
        checkResults();
    }
    return count;
}

int QmlAnalysisProxy::storedWaveforms() const {
    Library* pLibrary = QmlLibraryProxy::get();
    if (!pLibrary || !pLibrary->trackCollectionManager() ||
            !pLibrary->trackCollectionManager()->internalCollection()) {
        return 0;
    }
    QSqlQuery query(pLibrary->trackCollectionManager()->internalCollection()->database());
    if (!query.exec(QStringLiteral("SELECT COUNT(*) FROM track_analysis WHERE type = 1")) ||
            !query.next()) {
        return 0;
    }
    return query.value(0).toInt();
}

void QmlAnalysisProxy::checkResults() {
    // Tracks something still uses (a deck, the interface) are written when it lets go of them:
    // their BPM and key into the library now.
    const QSet<TrackId> done = std::exchange(m_done, {});
    const int stored = storedWaveforms();
    if (stored == m_storedWaveforms && !m_changed) {
        return;
    }
    m_changed = false;
    m_storedWaveforms = stored;
    Library* pLibrary = QmlLibraryProxy::get();
    if (pLibrary && pLibrary->trackCollectionManager()) {
        for (const TrackId& id : done) {
            const TrackPointer pTrack = GlobalTrackCacheLocker().lookupTrackById(id);
            if (pTrack) {
                pLibrary->trackCollectionManager()->saveTrack(pTrack);
            }
        }
    }
    emit resultsChanged();
}

bool QmlAnalysisProxy::deckMissing(const QString& group) const {
    const auto pPlayerManager = QmlPlayerManagerProxy::playerManager();
    const BaseTrackPlayer* pPlayer = pPlayerManager ? pPlayerManager->getPlayer(group) : nullptr;
    const TrackPointer pTrack = pPlayer ? pPlayer->getLoadedTrack() : TrackPointer();
    return pTrack && (!pTrack->getBeats() || !pTrack->getWaveform());
}

} // namespace qml
} // namespace mixxx
