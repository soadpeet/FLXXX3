#include "qml/decktracksaver.h"

#include <QGuiApplication>

#include "library/trackcollectionmanager.h"
#include "mixer/playerinfo.h"
#include "moc_decktracksaver.cpp"
#include "track/track.h"
#include "util/logger.h"

namespace mixxx {
namespace qml {

namespace {
const Logger kLogger("DeckTrackSaver");
constexpr int kDelayMs = 1500;
} // namespace

DeckTrackSaver::DeckTrackSaver(
        TrackCollectionManager* pTrackCollectionManager, QObject* pParent)
        : QObject(pParent),
          m_pTrackCollectionManager(pTrackCollectionManager) {
    m_timer.setSingleShot(true);
    m_timer.setInterval(kDelayMs);
    connect(&m_timer, &QTimer::timeout, this, &DeckTrackSaver::save);
    connect(&PlayerInfo::instance(),
            &PlayerInfo::trackChanged,
            this,
            &DeckTrackSaver::slotTrackChanged);
    connect(qGuiApp,
            &QGuiApplication::applicationStateChanged,
            this,
            [this](Qt::ApplicationState state) {
                if (state != Qt::ApplicationActive) {
                    save();
                }
            });
}

void DeckTrackSaver::slotTrackChanged(
        const QString& group, TrackPointer pNewTrack, TrackPointer pOldTrack) {
    Q_UNUSED(group);
    Q_UNUSED(pOldTrack);
    if (!pNewTrack) {
        return;
    }
    // (The changes can come from other threads.)
    connect(pNewTrack.get(),
            &Track::changed,
            this,
            &DeckTrackSaver::slotChanged,
            static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
    // Also what changed while it was loaded (beat grid and cues of the computer).
    slotChanged();
}

void DeckTrackSaver::slotChanged() {
    // Not started anew: it also comes to an end while something changes all the time.
    if (!m_timer.isActive()) {
        m_timer.start();
    }
}

void DeckTrackSaver::save() {
    m_timer.stop();
    const QMap<QString, TrackPointer> tracks = PlayerInfo::instance().getLoadedTracks();
    for (const TrackPointer& pTrack : tracks) {
        if (pTrack && pTrack->isDirty() &&
                m_pTrackCollectionManager->saveTrack(pTrack) ==
                        TrackCollectionManager::SaveTrackResult::Failed) {
            kLogger.warning() << "not saved:" << pTrack->getLocation();
        }
    }
}

} // namespace qml
} // namespace mixxx
