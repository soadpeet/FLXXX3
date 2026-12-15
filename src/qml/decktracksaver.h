#pragma once

#include <QObject>
#include <QTimer>

#include "track/track_decl.h"

class TrackCollectionManager;

namespace mixxx {
namespace qml {

/// FLXXX3: writes the tracks on the decks into the library a moment after something changed
/// (cues, beat grid, ...) and when the app goes to the background. Mixxx itself only does that
/// when a track leaves the memory or at a clean exit; Android ends apps without one, and
/// everything set on the loaded track was lost.
class DeckTrackSaver : public QObject {
    Q_OBJECT
  public:
    DeckTrackSaver(TrackCollectionManager* pTrackCollectionManager, QObject* pParent);

  private slots:
    void slotTrackChanged(const QString& group, TrackPointer pNewTrack, TrackPointer pOldTrack);
    void slotChanged();
    void save();

  private:
    TrackCollectionManager* m_pTrackCollectionManager;
    QTimer m_timer;
};

} // namespace qml
} // namespace mixxx
