#include "qml/decktracksaver.h"

#include <QGuiApplication>
#include <QPointer>

#include "library/trackcollectionmanager.h"
#include "mixer/playerinfo.h"
#include "moc_decktracksaver.cpp"
#include "track/keys.h"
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
    // Diagnosis (user report 2026-12-19: after a while the decks showed no key, the library
    // did): a track without a key on a deck, and a key that gets lost while loaded.
    const Keys keys = pNewTrack->getKeys();
    if (pNewTrack->getKeyText().isEmpty() ||
            keys.getGlobalKey() == mixxx::track::io::key::INVALID) {
        kLogger.warning() << "deck" << group << "loaded without key:" << pNewTrack->getLocation()
                          << "text" << pNewTrack->getKeyText() << "version" << keys.getVersion()
                          << keys.getSubVersion() << "id" << pNewTrack->getId();
    }
    QPointer<Track> pTrack = pNewTrack.get();
    connect(pNewTrack.get(),
            &Track::keyChanged,
            this,
            [pTrack, group]() {
                if (pTrack && pTrack->getKeyText().isEmpty()) {
                    kLogger.warning() << "deck" << group
                                      << "track lost its key:" << pTrack->getLocation();
                }
            },
            Qt::QueuedConnection);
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
