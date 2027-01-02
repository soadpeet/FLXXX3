#include "mixer/playermanager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutexLocker>
#include <QRegularExpression>

#include "audio/types.h"
#include "control/controlobject.h"
#include "control/controlpushbutton.h"
#include "effects/effectsmanager.h"
#include "engine/channels/enginedeck.h"
#include "engine/enginemixer.h"
#include "library/library.h"
#include "library/trackcollectionmanager.h"
#include "mixer/auxiliary.h"
#include "mixer/deck.h"
#include "mixer/microphone.h"
#include "mixer/previewdeck.h"
#include "mixer/sampler.h"
#include "mixer/samplerbank.h"
#include "moc_playermanager.cpp"
#include "preferences/dialog/dlgprefdeck.h"
#include "soundio/soundmanager.h"
#include "track/track.h"
#include "util/assert.h"
#include "util/defs.h"
#include "util/logger.h"

namespace {

const mixxx::Logger kLogger("PlayerManager");
const QString kAppGroup = QStringLiteral("[App]");
const QString kLegacyGroup = QStringLiteral("[Master]");

// Utilize half of the available cores for adhoc analysis of tracks
const int kNumberOfAnalyzerThreads = math_max(1, QThread::idealThreadCount() / 2);

const QRegularExpression kDeckRegex(QStringLiteral("^\\[Channel(\\d+)\\]$"));
const QRegularExpression kSamplerRegex(QStringLiteral("^\\[Sampler(\\d+)\\]$"));
const QRegularExpression kPreviewDeckRegex(QStringLiteral("^\\[PreviewDeck(\\d+)\\]$"));

bool extractIntFromRegex(const QRegularExpression& regex, const QString& group, int* number) {
    const QRegularExpressionMatch match = regex.match(group);
    DEBUG_ASSERT(match.isValid());
    if (!match.hasMatch()) {
        return false;
    }
    // The regex is expected to contain a single capture group with the number
    constexpr int capturedNumberIndex = 1;
    DEBUG_ASSERT(match.lastCapturedIndex() <= capturedNumberIndex);
    if (match.lastCapturedIndex() < capturedNumberIndex) {
        qWarning() << "No number found in group" << group;
        return false;
    }
    if (number) {
        const QString capturedNumber = match.captured(capturedNumberIndex);
        DEBUG_ASSERT(!capturedNumber.isNull());
        bool okay = false;
        const int numberFromMatch = capturedNumber.toInt(&okay);
        VERIFY_OR_DEBUG_ASSERT(okay) {
            return false;
        }
        *number = numberFromMatch;
    }
    return true;
}

/// Returns the first object from a list of `BaseTrackPlayer` instances where
/// the corresponding `play` CO is set to 0.
template<class T>
T* findFirstStoppedPlayerInList(const QList<T*>& players) {
    for (T* pPlayer : players) {
        VERIFY_OR_DEBUG_ASSERT(pPlayer != nullptr) {
            continue;
        }

        ControlObject* pPlayControl = ControlObject::getControl(
                ConfigKey(pPlayer->getGroup(), "play"));
        VERIFY_OR_DEBUG_ASSERT(pPlayControl != nullptr) {
            continue;
        }

        if (!pPlayControl->toBool()) {
            return pPlayer;
        }
    }

    // There is no stopped player in the list.
    return nullptr;
}

inline QString getDefaultSamplerPath(UserSettingsPointer pConfig) {
    return pConfig->getSettingsPath() + QStringLiteral("/samplers.xml");
}

} // anonymous namespace

#ifdef Q_OS_WIN
namespace {
// Writes the titles of the loaded tracks for StreamVisuals: line 1 is the left
// side (decks 1/3), line 2 the right side (decks 2/4), each "title<tab>artist".
// With four decks the track loaded last on a side wins; if it is ejected, the
// other deck of that side is shown again. Only active when the folder of
// StreamVisuals exists. Called from the main thread only.
void writeLoadedTitle(int deckIndex, const TrackPointer& pTrack) {
    constexpr int kDecks = 4;
    static QString s_lines[kDecks];
    static int s_latest[2] = {0, 1};
    if (deckIndex < 0 || deckIndex >= kDecks) {
        return;
    }
    const QDir dir(qEnvironmentVariable("PROGRAMDATA") + QStringLiteral("/StreamVisuals"));
    if (qEnvironmentVariableIsEmpty("PROGRAMDATA") || !dir.exists()) {
        return;
    }
    const int side = deckIndex % 2;
    if (pTrack) {
        QString title = pTrack->getTitle().simplified();
        if (title.isEmpty()) {
            title = QFileInfo(pTrack->getLocation()).completeBaseName();
        }
        s_lines[deckIndex] = title + QChar('\t') + pTrack->getArtist().simplified();
        s_latest[side] = deckIndex;
    } else {
        s_lines[deckIndex].clear();
        if (s_latest[side] == deckIndex) {
            s_latest[side] = (deckIndex + 2) % kDecks;
        }
    }
    QFile file(dir.filePath(QStringLiteral("decks.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write((s_lines[s_latest[0]] + QChar('\n') + s_lines[s_latest[1]] + QChar('\n'))
                        .toUtf8());
    }
}
} // namespace
#endif

PlayerManager::PlayerManager(UserSettingsPointer pConfig,
        SoundManager* pSoundManager,
        EffectsManager* pEffectsManager,
        EngineMixer* pEngine)
        : m_mutex(QRecursiveMutex()),
          m_pConfig(pConfig),
          m_pLibrary(nullptr),
          m_pSoundManager(pSoundManager),
          m_pEffectsManager(pEffectsManager),
          m_pEngine(pEngine),
          // NOTE(XXX) LegacySkinParser relies on these controls being Controls
          // and not ControlProxies.
          m_pCONumDecks(std::make_unique<ControlObject>(
                  ConfigKey(kAppGroup, QStringLiteral("num_decks")), true, true)),
          m_pCONumSamplers(std::make_unique<ControlObject>(
                  ConfigKey(kAppGroup, QStringLiteral("num_samplers")), true, true)),
          m_pCONumPreviewDecks(std::make_unique<ControlObject>(
                  ConfigKey(kAppGroup, QStringLiteral("num_preview_decks")), true, true)),
          m_pCONumMicrophones(std::make_unique<ControlObject>(
                  ConfigKey(kAppGroup, QStringLiteral("num_microphones")), true, true)),
          m_pCONumAuxiliaries(std::make_unique<ControlObject>(
                  ConfigKey(kAppGroup, QStringLiteral("num_auxiliaries")), true, true)),
          m_pTrackAnalysisScheduler(TrackAnalysisScheduler::NullPointer()) {
    m_pCONumDecks->addAlias(ConfigKey(kLegacyGroup, QStringLiteral("num_decks")));
    m_pCONumDecks->connectValueChangeRequest(this,
            &PlayerManager::slotChangeNumDecks, Qt::DirectConnection);
    m_pCONumSamplers->addAlias(ConfigKey(kLegacyGroup, QStringLiteral("num_samplers")));
    m_pCONumSamplers->connectValueChangeRequest(this,
            &PlayerManager::slotChangeNumSamplers, Qt::DirectConnection);
    m_pCONumPreviewDecks->addAlias(ConfigKey(kLegacyGroup, QStringLiteral("num_preview_decks")));
    m_pCONumPreviewDecks->connectValueChangeRequest(this,
            &PlayerManager::slotChangeNumPreviewDecks, Qt::DirectConnection);
    m_pCONumMicrophones->addAlias(ConfigKey(kLegacyGroup, QStringLiteral("num_microphones")));
    m_pCONumMicrophones->connectValueChangeRequest(this,
            &PlayerManager::slotChangeNumMicrophones, Qt::DirectConnection);
    m_pCONumAuxiliaries->addAlias(ConfigKey(kLegacyGroup, QStringLiteral("num_auxiliaries")));
    m_pCONumAuxiliaries->connectValueChangeRequest(this,
            &PlayerManager::slotChangeNumAuxiliaries, Qt::DirectConnection);

#ifdef FLXXX3
    m_pMasterDeck = std::make_unique<ControlObject>(
            ConfigKey(QStringLiteral("[AndroidDJ]"), QStringLiteral("master_deck")),
            false,
            false,
            false,
            0.0);
    // JOGWHEEL settings (menu on the screen, used by the FLX4 script):
    // backspin_on (1; set in the UTILITY menu), backspin_length (0 short, 1 normal,
    // 2 long) and for both decks together vinyl_stop_sec (time that a touched deck
    // needs to stop) and vinyl_start_sec (time to speed up again when it is
    // released); 0 seconds = off.
    // The BACK SPIN depends on how hard the jog was turned: backspin_sens (factor on the
    // measured speed, in times of the normal speed of the wheel), backspin_min_rate and
    // backspin_max_rate (limits of the start speed, in times of the normal speed). The script
    // writes the last measured speed to backspin_last_speed and the start speed that it used
    // to backspin_last_rate (shown in ADVANCED SETTINGS to adjust the values).
    struct JogControl {
        const char* key;
        double defaultValue;
    };
    for (const JogControl& jog : {JogControl{"backspin_on", 1.0},
                 JogControl{"beat_fx_tail", 1.0},
                 JogControl{"beat_fx_signed", 0.0},
                 JogControl{"beat_fx_selected", 0.0},
                 JogControl{"beat_fx_pos1", 11.0},
                 JogControl{"beat_fx_pos2", 2.0},
                 JogControl{"beat_fx_pos3", 1.0},
                 JogControl{"beat_fx_pos4", 4.0},
                 JogControl{"beat_fx_pos5", 6.0},
                 JogControl{"beat_fx_pos6", 9.0},
                 JogControl{"beat_fx_pos7", 12.0},
                 JogControl{"beat_fx_pos8", 7.0},
                 JogControl{"beat_fx_pos9", 8.0},
                 JogControl{"beat_fx_pos10", 13.0},
                 JogControl{"beat_fx_pos11", 17.0},
                 JogControl{"beat_fx_pos12", 16.0},
                 JogControl{"beat_fx_pos13", 14.0},
                 JogControl{"beat_fx_pos14", 15.0},
                 JogControl{"controller_activity", 0.0},
                 // 1: SYNC of the deck is only on because it is the MASTER of another deck
                 // (the engine wants it on there); the user did not switch it on.
                 JogControl{"sync_helper1", 0.0},
                 JogControl{"sync_helper2", 0.0},
                 JogControl{"sync_helper3", 0.0},
                 JogControl{"sync_helper4", 0.0},
                 JogControl{"wave_size_low", 1.0},
                 JogControl{"wave_size_mid", 1.0},
                 JogControl{"wave_size_brown", 1.0},
                 JogControl{"wave_size_high", 1.0},
                 JogControl{"jog_scratch_sens", 1.0},
                 JogControl{"jog_bend_sens", 1.0},
                 JogControl{"backspin_length", 1.0},
                 JogControl{"vinyl_stop_sec", 0.0},
                 JogControl{"vinyl_start_sec", 0.0},
                 JogControl{"backspin_sens", 1.0},
                 JogControl{"backspin_min_rate", 2.0},
                 JogControl{"backspin_max_rate", 12.0},
                 JogControl{"backspin_last_speed", 0.0},
                 JogControl{"backspin_last_rate", 0.0}}) {
        m_jogControls.push_back(std::make_unique<ControlObject>(
                ConfigKey(QStringLiteral("[AndroidDJ]"), QString::fromLatin1(jog.key)),
                false,
                false,
                false,
                jog.defaultValue));
    }
    // Screen brightness (BRIGHTNESS window / UTILITY): 0 NIGHT, 1 NORMAL, 2 OUTDOOR.
    m_jogControls.push_back(std::make_unique<ControlObject>(
            ConfigKey(QStringLiteral("[AndroidDJ]"), QStringLiteral("brightness")),
            false,
            false,
            false,
            1.0));
    // Jog position of the DDJ-FLX10 from its HID reports (see flx10jogscreen.cpp): a 16 bit
    // counter per wheel that the mapping script reads for fine movements.
    for (const char* key : {"hid_jog_left", "hid_jog_right"}) {
        m_jogControls.push_back(std::make_unique<ControlObject>(
                ConfigKey(QStringLiteral("[AndroidDJ]"), QString::fromLatin1(key)),
                false,
                false,
                false,
                0.0));
    }
    // Channel fader curve (UTILITY): 0 slow start, 1 linear (default), 2 fast start.
    // Applied by the FLX4 script to the channel faders.
    m_jogControls.push_back(std::make_unique<ControlObject>(
            ConfigKey(QStringLiteral("[AndroidDJ]"), QStringLiteral("fader_curve")),
            false,
            false,
            false,
            1.0));
    // BACK of a controller (DDJ-FLX10): 1 while pressed; the screen closes its open menu.
    // A push button: a plain ControlObject cannot be set from MIDI.
    m_jogControls.push_back(std::make_unique<ControlPushButton>(
            ConfigKey(QStringLiteral("[AndroidDJ]"), QStringLiteral("back"))));
    // EQ mode of the mixer: 0 = ISO (default), 1 = EQ (see Bessel8LVMixEQEffect).
    m_pEqMode = std::make_unique<ControlObject>(
            ConfigKey(QStringLiteral("[AndroidDJ]"), QStringLiteral("eq_mode")),
            false,
            false,
            false,
            0.0);
#endif

    // This is parented to the PlayerManager so does not need to be deleted
    m_pSamplerBank = new SamplerBank(m_pConfig, this);

    m_cloneTimer.start();
}

PlayerManager::~PlayerManager() {
#ifdef Q_OS_WIN
    for (int i = 0; i < 4; ++i) {
        writeLoadedTitle(i, TrackPointer());
    }
#endif
    kLogger.debug() << "Destroying";

    const auto locker = QMutexLocker(&m_mutex);

    m_pSamplerBank->saveSamplerBankToPath(getDefaultSamplerPath(m_pConfig));
    // No need to delete anything because they are all parented to us and will
    // be destroyed when we are destroyed.
    m_players.clear();
    m_decks.clear();
    m_samplers.clear();
    m_microphones.clear();
    m_auxiliaries.clear();
    // We need to delete m_pTrackAnalysisScheduler here immediately synchronously,
    // waiting for pending threads to have finished, to not kill them during exit
    delete m_pTrackAnalysisScheduler.release();
}

void PlayerManager::bindToLibrary(Library* pLibrary) {
    m_pLibrary = pLibrary;
    const auto locker = QMutexLocker(&m_mutex);
    connect(pLibrary, &Library::loadTrackToPlayer, this, &PlayerManager::slotLoadTrackToPlayer);
    connect(pLibrary,
            &Library::loadTrack,
            this,
            &PlayerManager::slotLoadTrackIntoNextAvailableDeck);
    connect(this,
            &PlayerManager::loadLocationToPlayer,
            pLibrary,
            &Library::slotLoadLocationToPlayer);

    DEBUG_ASSERT(!m_pTrackAnalysisScheduler);
    m_pTrackAnalysisScheduler = pLibrary->createTrackAnalysisScheduler(
            kNumberOfAnalyzerThreads,
            AnalyzerModeFlags::WithWaveform);

    connect(m_pTrackAnalysisScheduler.get(), &TrackAnalysisScheduler::trackProgress,
            this, &PlayerManager::onTrackAnalysisProgress);
    connect(m_pTrackAnalysisScheduler.get(), &TrackAnalysisScheduler::finished,
            this, &PlayerManager::onTrackAnalysisFinished);

    // Connect the player to the analyzer queue so that loaded tracks are
    // analyzed.
    foreach(Deck* pDeck, m_decks) {
        connect(pDeck, &BaseTrackPlayer::newTrackLoaded, this, &PlayerManager::slotAnalyzeTrack);
    }

    // Connect the player to the analyzer queue so that loaded tracks are
    // analyzed.
    foreach(Sampler* pSampler, m_samplers) {
        connect(pSampler, &BaseTrackPlayer::newTrackLoaded, this, &PlayerManager::slotAnalyzeTrack);
    }

    // Connect the player to the analyzer queue so that loaded tracks are
    // analyzed.
    foreach (PreviewDeck* pPreviewDeck, m_previewDecks) {
        connect(pPreviewDeck,
                &BaseTrackPlayer::newTrackLoaded,
                this,
                &PlayerManager::slotAnalyzeTrack);
    }
}

QStringList PlayerManager::getVisualPlayerGroups() {
    QStringList groups;
    for (const auto& pDeck : std::as_const(m_decks)) {
        groups.append(pDeck->getGroup());
    }
    for (const auto& pPreview : std::as_const(m_previewDecks)) {
        groups.append(pPreview->getGroup());
    }
    for (const auto& pSampler : std::as_const(m_samplers)) {
        groups.append(pSampler->getGroup());
    }
    return groups;
}

// static
bool PlayerManager::isDeckGroup(const QString& group, int* number) {
    return extractIntFromRegex(kDeckRegex, group, number);
}

// static
bool PlayerManager::isSamplerGroup(const QString& group, int* number) {
    return extractIntFromRegex(kSamplerRegex, group, number);
}

// static
bool PlayerManager::isPreviewDeckGroup(const QString& group, int* number) {
    return extractIntFromRegex(kPreviewDeckRegex, group, number);
}

void PlayerManager::slotChangeNumDecks(double v) {
    const auto locker = QMutexLocker(&m_mutex);
    int num = (int)v;

    VERIFY_OR_DEBUG_ASSERT(num <= kMaxNumberOfDecks) {
        qWarning() << "Number of decks exceeds the maximum we expect."
                   << num << "vs" << kMaxNumberOfDecks
                   << " Refusing to add another deck. Please update util/defs.h";
        return;
    }

    // Update the soundmanager config even if the number of decks has been
    // reduced.
    m_pSoundManager->setConfiguredDeckCount(num);

    if (num < m_decks.size()) {
        // The request was invalid -- reset the value.
        kLogger.debug() << "Ignoring request to reduce the number of decks to" << num;
        return;
    }

    if (m_decks.size() < num) {
        do {
            addDeckInner();
        } while (m_decks.size() < num);
        m_pCONumDecks->setAndConfirm(m_decks.size());
        emit numberOfDecksChanged(m_decks.count());
    }
}

void PlayerManager::slotChangeNumSamplers(double v) {
    const auto locker = QMutexLocker(&m_mutex);
    int num = (int)v;
    if (num < m_samplers.size()) {
        // The request was invalid -- don't set the value.
        kLogger.debug() << "Ignoring request to reduce the number of samplers to" << num;
        return;
    }

    while (m_samplers.size() < num) {
        addSamplerInner();
    }
    m_pCONumSamplers->setAndConfirm(m_samplers.size());
    emit numberOfSamplersChanged(m_samplers.count());
}

void PlayerManager::slotChangeNumPreviewDecks(double v) {
    const auto locker = QMutexLocker(&m_mutex);
    int num = (int)v;
    if (num < m_previewDecks.size()) {
        // The request was invalid -- don't set the value.
        kLogger.debug() << "Ignoring request to reduce the number of preview decks to" << num;
        return;
    }
    while (m_previewDecks.size() < num) {
        addPreviewDeckInner();
    }
    m_pCONumPreviewDecks->setAndConfirm(m_previewDecks.size());
}

void PlayerManager::slotChangeNumMicrophones(double v) {
    const auto locker = QMutexLocker(&m_mutex);
    int num = (int)v;
    if (num < m_microphones.size()) {
        // The request was invalid -- don't set the value.
        kLogger.debug() << "Ignoring request to reduce the number of microphones to" << num;
        return;
    }
    while (m_microphones.size() < num) {
        addMicrophoneInner();
    }
    m_pCONumMicrophones->setAndConfirm(m_microphones.size());
}

void PlayerManager::slotChangeNumAuxiliaries(double v) {
    const auto locker = QMutexLocker(&m_mutex);
    int num = (int)v;
    if (num < m_auxiliaries.size()) {
        // The request was invalid -- don't set the value.
        kLogger.debug() << "Ignoring request to reduce the number of auxiliaries to" << num;
        return;
    }
    while (m_auxiliaries.size() < num) {
        addAuxiliaryInner();
    }
    m_pCONumAuxiliaries->setAndConfirm(m_auxiliaries.size());
}

void PlayerManager::addDeck() {
    const auto locker = QMutexLocker(&m_mutex);
    double count = m_pCONumDecks->get() + 1;
    slotChangeNumDecks(count);
}

void PlayerManager::addConfiguredDecks() {
    slotChangeNumDecks(m_pSoundManager->getConfiguredDeckCount());
}

void PlayerManager::addDeckInner() {
    // Do not lock m_mutex here.
    ChannelHandleAndGroup handleGroup =
            m_pEngine->registerChannelGroup(groupForDeck(m_decks.count()));
    VERIFY_OR_DEBUG_ASSERT(!m_players.contains(handleGroup.handle())) {
        return;
    }

    int deckIndex = m_decks.count();

    Deck* pDeck = new Deck(this,
            m_pConfig,
            m_pEngine,
            m_pEffectsManager,
            deckIndex % 2 == 1 ? EngineChannel::RIGHT : EngineChannel::LEFT,
            handleGroup);
    connect(pDeck->getEngineDeck(),
            &EngineDeck::noPassthroughInputConfigured,
            this,
            &PlayerManager::noDeckPassthroughInputConfigured);
    connect(pDeck,
            &BaseTrackPlayer::noVinylControlInputConfigured,
            this,
            &PlayerManager::noVinylControlInputConfigured);
    connect(pDeck,
            &BaseTrackPlayer::trackUnloaded,
            this,
            &PlayerManager::slotSaveEjectedTrack);

    if (m_pTrackAnalysisScheduler) {
        connect(pDeck,
                &BaseTrackPlayer::newTrackLoaded,
                this,
                &PlayerManager::slotAnalyzeTrack);
    }

#ifdef Q_OS_WIN
    // Tell the streaming program which tracks are on the decks.
    connect(pDeck, &BaseTrackPlayer::newTrackLoaded, this, [deckIndex](TrackPointer pTrack) {
        writeLoadedTitle(deckIndex, pTrack);
    });
    connect(pDeck, &BaseTrackPlayer::playerEmpty, this, [deckIndex]() {
        writeLoadedTitle(deckIndex, TrackPointer());
    });
    writeLoadedTitle(deckIndex, TrackPointer());
#endif

    m_players[handleGroup.handle()] = pDeck;
    m_decks.append(pDeck);

    // Register the deck output with SoundManager.
    m_pSoundManager->registerOutput(
            AudioOutput(AudioPathType::Deck,
                    0,
                    mixxx::audio::ChannelCount::stereo(),
                    deckIndex),
            m_pEngine);

    // Register vinyl input signal with deck for passthrough support.
    EngineDeck* pEngineDeck = pDeck->getEngineDeck();
    m_pSoundManager->registerInput(AudioInput(AudioPathType::VinylControl,
                                           0,
                                           mixxx::audio::ChannelCount::stereo(),
                                           deckIndex),
            pEngineDeck);

    // Setup equalizer and QuickEffect chain for this deck.
    m_pEffectsManager->addDeck(handleGroup);

#ifdef __STEM__
    // Setup stem QuickEffect chain for this deck
    for (int i = 0; i < 4; i++) {
        ChannelHandleAndGroup stemHandleGroup =
                m_pEngine->registerChannelGroup(groupForDeckStem(deckIndex, i));
        pDeck->getEngineDeck()->addStemHandle(stemHandleGroup);
        m_pEffectsManager->addStem(stemHandleGroup);
    }
#endif

    // Setup EQ ControlProxies used for resetting EQs on track load
    pDeck->setupEqControls();
}

void PlayerManager::loadSamplers() {
    m_pSamplerBank->loadSamplerBankFromPath(getDefaultSamplerPath(m_pConfig));
}

void PlayerManager::addSampler() {
    const auto locker = QMutexLocker(&m_mutex);
    double count = m_pCONumSamplers->get() + 1;
    slotChangeNumSamplers(count);
}

void PlayerManager::addSamplerInner() {
    // Do not lock m_mutex here.
    ChannelHandleAndGroup handleGroup =
            m_pEngine->registerChannelGroup(groupForSampler(m_samplers.count()));
    VERIFY_OR_DEBUG_ASSERT(!m_players.contains(handleGroup.handle())) {
        return;
    }

    // All samplers are in the center
    EngineChannel::ChannelOrientation orientation = EngineChannel::CENTER;

    Sampler* pSampler = new Sampler(this,
            m_pConfig,
            m_pEngine,
            m_pEffectsManager,
            orientation,
            handleGroup);
    if (m_pTrackAnalysisScheduler) {
        connect(pSampler,
                &BaseTrackPlayer::newTrackLoaded,
                this,
                &PlayerManager::slotAnalyzeTrack);
    }
    connect(pSampler,
            &BaseTrackPlayer::trackUnloaded,
            this,
            &PlayerManager::slotSaveEjectedTrack);

    m_players[handleGroup.handle()] = pSampler;
    m_samplers.append(pSampler);
}

void PlayerManager::addPreviewDeck() {
    const auto locker = QMutexLocker(&m_mutex);
    slotChangeNumPreviewDecks(m_pCONumPreviewDecks->get() + 1);
}

void PlayerManager::addPreviewDeckInner() {
    // Do not lock m_mutex here.
    ChannelHandleAndGroup handleGroup = m_pEngine->registerChannelGroup(
            groupForPreviewDeck(m_previewDecks.count()));
    VERIFY_OR_DEBUG_ASSERT(!m_players.contains(handleGroup.handle())) {
        return;
    }

    // All preview decks are in the center
    EngineChannel::ChannelOrientation orientation = EngineChannel::CENTER;

    PreviewDeck* pPreviewDeck = new PreviewDeck(this,
            m_pConfig,
            m_pEngine,
            m_pEffectsManager,
            orientation,
            handleGroup);
    if (m_pTrackAnalysisScheduler) {
        connect(pPreviewDeck,
                &BaseTrackPlayer::newTrackLoaded,
                this,
                &PlayerManager::slotAnalyzeTrack);
    }

    m_players[handleGroup.handle()] = pPreviewDeck;
    m_previewDecks.append(pPreviewDeck);
}

void PlayerManager::addMicrophone() {
    const auto locker = QMutexLocker(&m_mutex);
    slotChangeNumMicrophones(m_pCONumMicrophones->get() + 1);
}

void PlayerManager::addMicrophoneInner() {
    // Do not lock m_mutex here.
    int index = m_microphones.count();
    QString group = groupForMicrophone(index);
    Microphone* pMicrophone = new Microphone(this,
            group,
            index,
            m_pSoundManager,
            m_pEngine,
            m_pEffectsManager);
    connect(pMicrophone,
            &Microphone::noMicrophoneInputConfigured,
            this,
            &PlayerManager::noMicrophoneInputConfigured);
    m_microphones.append(pMicrophone);
}

void PlayerManager::addAuxiliary() {
    const auto locker = QMutexLocker(&m_mutex);
    slotChangeNumAuxiliaries(m_pCONumAuxiliaries->get() + 1);
}

void PlayerManager::addAuxiliaryInner() {
    // Do not lock m_mutex here.
    int index = m_auxiliaries.count();
    QString group = groupForAuxiliary(index);

    auto* pAuxiliary = new Auxiliary(
            this, group, index, m_pSoundManager, m_pEngine, m_pEffectsManager);
    connect(pAuxiliary,
            &Auxiliary::noAuxiliaryInputConfigured,
            this,
            &PlayerManager::noAuxiliaryInputConfigured);
    m_auxiliaries.append(pAuxiliary);
}

BaseTrackPlayer* PlayerManager::getPlayer(const QString& group) const {
    return getPlayer(m_pEngine->registerChannelGroup(group).handle());
}

BaseTrackPlayer* PlayerManager::getPlayer(const ChannelHandle& handle) const {
    const auto locker = QMutexLocker(&m_mutex);

    if (m_players.contains(handle)) {
        return m_players[handle];
    }
    return nullptr;
}

Deck* PlayerManager::getDeck(int deckIndex) const {
    const auto locker = QMutexLocker(&m_mutex);
    VERIFY_OR_DEBUG_ASSERT(deckIndex >= 0 && deckIndex < m_decks.size()) {
        qWarning() << "getDeck() called with invalid index:" << deckIndex;
        return nullptr;
    }
    return m_decks[deckIndex];
}

BaseTrackPlayer* PlayerManager::getDeckBase(int deckIndex) const {
    return getDeck(deckIndex);
}

PreviewDeck* PlayerManager::getPreviewDeck(int previewDeckIndex) const {
    const auto locker = QMutexLocker(&m_mutex);
    VERIFY_OR_DEBUG_ASSERT(previewDeckIndex >= 0 && previewDeckIndex < m_previewDecks.size()) {
        kLogger.warning() << "Warning getPreviewDeck() called with invalid index: "
                          << previewDeckIndex;
        return nullptr;
    }
    return m_previewDecks[previewDeckIndex];
}

Sampler* PlayerManager::getSampler(int samplerIndex) const {
    const auto locker = QMutexLocker(&m_mutex);
    VERIFY_OR_DEBUG_ASSERT(samplerIndex >= 0 && samplerIndex < m_samplers.size()) {
        kLogger.warning() << "Warning getSampler() called with invalid index: "
                          << samplerIndex;
        return nullptr;
    }
    return m_samplers[samplerIndex];
}

TrackPointer PlayerManager::getLastEjectedTrack() const {
    VERIFY_OR_DEBUG_ASSERT(m_pLibrary != nullptr) {
        return nullptr;
    }
    return m_pLibrary->trackCollectionManager()->getTrackById(m_lastEjectedTrackId);
}

TrackPointer PlayerManager::getSecondLastEjectedTrack() const {
    VERIFY_OR_DEBUG_ASSERT(m_pLibrary != nullptr) {
        return nullptr;
    }
    return m_pLibrary->trackCollectionManager()->getTrackById(m_secondLastEjectedTrackId);
}

Microphone* PlayerManager::getMicrophone(unsigned int microphone) const {
    const auto locker = QMutexLocker(&m_mutex);
    if (microphone < 1 || microphone >= static_cast<unsigned int>(m_microphones.size())) {
        kLogger.warning() << "Warning getMicrophone() called with invalid index: "
                   << microphone;
        return nullptr;
    }
    return m_microphones[microphone - 1];
}

Auxiliary* PlayerManager::getAuxiliary(unsigned int auxiliary) const {
    const auto locker = QMutexLocker(&m_mutex);
    if (auxiliary < 1 || auxiliary > static_cast<unsigned int>(m_auxiliaries.size())) {
        kLogger.warning() << "Warning getAuxiliary() called with invalid index: "
                   << auxiliary;
        return nullptr;
    }
    return m_auxiliaries[auxiliary - 1];
}

void PlayerManager::slotCloneDeck(const QString& source_group, const QString& target_group) {
    BaseTrackPlayer* pPlayer = getPlayer(target_group);

    if (pPlayer == nullptr) {
        qWarning() << "Invalid group argument " << target_group << " to slotCloneDeck.";
        return;
    }

    pPlayer->slotCloneFromGroup(source_group);
}

#ifdef __STEM__
void PlayerManager::slotLoadTrackToPlayer(TrackPointer pTrack,
        const QString& group,
        mixxx::StemChannelSelection stemMask,
        bool play) {
#else
void PlayerManager::slotLoadTrackToPlayer(
        TrackPointer pTrack, const QString& group, bool play) {
#endif
    // Do not lock mutex in this method unless it is changed to access
    // PlayerManager state.
    BaseTrackPlayer* pPlayer = getPlayer(group);

    if (pPlayer == nullptr) {
        kLogger.warning() << "Invalid group argument " << group << " to slotLoadTrackToPlayer.";
        return;
    }

    bool clone = false;
    if (isDeckGroup(group)) {
        mixxx::Duration elapsed = m_cloneTimer.restart();
        // If not present in the config, use & set the default value
        bool cloneOnDoubleTap = m_pConfig->getValue(
                ConfigKey("[Controls]", "CloneDeckOnLoadDoubleTap"), kDefaultCloneDeckOnLoad);

        // If AutoDJ is enabled, prevent it from cloning decks if the same track
        // is in the AutoDJ queue twice in a row. This can happen when the option to
        // repeat the AutoDJ queue is enabled and the user presses the "Skip now"
        // button repeatedly.
        // AutoDJProcessor is initialized after PlayerManager, so check that the
        // ControlProxy is pointing to the real ControlObject.
#ifdef FLXXX3
        // No Auto DJ in the FLXXX3 (no [AutoDJ] controls).
        const bool autoDjSkipClone = false;
#else
        if (!m_pAutoDjEnabled) {
            m_pAutoDjEnabled = make_parented<ControlProxy>("[AutoDJ]", "enabled", this);
        }
        bool autoDjSkipClone = m_pAutoDjEnabled->toBool() &&
                (pPlayer == m_decks.at(0) || pPlayer == m_decks.at(1));
#endif

#ifdef FLXXX3
        // Only the same track twice clones the other deck. Two different ones in half a second
        // (NEXT pressed quickly) are just loaded, else nothing happened.
        cloneOnDoubleTap = cloneOnDoubleTap && pTrack && pTrack == pPlayer->getLoadedTrack();
#endif
        if (cloneOnDoubleTap && m_lastLoadedPlayer == group &&
                elapsed < mixxx::Duration::fromSeconds(0.5) &&
                !autoDjSkipClone) {
            // load was pressed twice quickly while [Controls],CloneDeckOnLoadDoubleTap is TRUE,
            // so clone another playing deck instead of loading the selected track
            clone = true;
        }

#ifdef __STEM__
        // Reset the QuickFx of stem to their default value
        if (m_pConfig->getValue(
                    ConfigKey("[Mixer Profile]", "stem_auto_reset"), true)) {
            ChannelHandleAndGroup handleGroup =
                    m_pEngine->getChannelGroup(groupForDeck(m_decks.count()));
            // Setup stem QuickEffect chain for this deck
            for (int stemIdx = 0; stemIdx < mixxx::kMaxSupportedStems; stemIdx++) {
                ChannelHandleAndGroup stemHandleGroup =
                        m_pEngine->registerChannelGroup(groupForDeckStem(group, stemIdx));
                m_pEffectsManager->resetStemQuickFxKnob(stemHandleGroup);
            }
        }
#endif
    } else if (isPreviewDeckGroup(group) && play) {
        // This extends/overrides the behaviour of [PreviewDeckN],LoadSelectedTrackAndPlay:
        // if the track is already loaded, toggle play/pause.
        if (pTrack == pPlayer->getLoadedTrack()) {
            auto* pPlay =
                    ControlObject::getControl(ConfigKey(group, QStringLiteral("play")));
            double newPlay = pPlay->toBool() ? 0.0 : 1.0;
            pPlay->set(newPlay);
            return;
        }
    }

    if (clone) {
        pPlayer->slotCloneDeck();
    } else {
#ifdef __STEM__
        pPlayer->slotLoadTrack(pTrack, stemMask, play);
#else
        pPlayer->slotLoadTrack(pTrack, play);
#endif
    }

    m_lastLoadedPlayer = group;
}

void PlayerManager::slotLoadLocationToPlayer(
        const QString& location, const QString& group, bool play) {
    // The library will get the track and then signal back to us to load the
    // track via slotLoadTrackToPlayer.
    emit loadLocationToPlayer(location, group, play);
}

void PlayerManager::slotLoadLocationToPlayerMaybePlay(
        const QString& location, const QString& group) {
    bool play = false;
    LoadWhenDeckPlaying loadWhenDeckPlaying = m_pConfig->getValue(
            kConfigKeyLoadWhenDeckPlaying, kDefaultLoadWhenDeckPlaying);
    switch (loadWhenDeckPlaying) {
    case LoadWhenDeckPlaying::AllowButStopDeck:
    case LoadWhenDeckPlaying::Reject:
        break;
    case LoadWhenDeckPlaying::Allow:
        if (ControlObject::get(ConfigKey(group, "play")) > 0.0) {
            // deck is currently playing, so immediately play new track
            play = true;
        }
        break;
    }
    slotLoadLocationToPlayer(location, group, play);
}

void PlayerManager::slotLoadToDeck(const QString& location, int deck) {
    slotLoadLocationToPlayer(location, groupForDeck(deck - 1), false);
}

void PlayerManager::slotLoadToPreviewDeck(const QString& location, int previewDeck) {
    slotLoadLocationToPlayer(location, groupForPreviewDeck(previewDeck - 1), false);
}

void PlayerManager::slotLoadToSampler(const QString& location, int sampler) {
    slotLoadLocationToPlayer(location, groupForSampler(sampler - 1), false);
}

void PlayerManager::slotLoadTrackIntoNextAvailableDeck(TrackPointer pTrack) {
    auto locker = QMutexLocker(&m_mutex);
    BaseTrackPlayer* pDeck = findFirstStoppedPlayerInList(m_decks);
    if (pDeck == nullptr) {
        qDebug() << "PlayerManager: No stopped deck found, not loading track!";
        return;
    }
#ifdef __STEM__
    // Reset the QuickFx of stem to their default value
    if (m_pConfig->getValue(
                ConfigKey("[Mixer Profile]", "stem_auto_reset"), true)) {
        ChannelHandleAndGroup handleGroup =
                m_pEngine->getChannelGroup(groupForDeck(m_decks.count()));
        // Setup stem QuickEffect chain for this deck
        for (int stemIdx = 0; stemIdx < mixxx::kMaxSupportedStems; stemIdx++) {
            ChannelHandleAndGroup stemHandleGroup =
                    m_pEngine->registerChannelGroup(groupForDeckStem(pDeck->getGroup(), stemIdx));
            m_pEffectsManager->resetStemQuickFxKnob(stemHandleGroup);
        }
    }
#endif

    pDeck->slotLoadTrack(pTrack,
#ifdef __STEM__
            mixxx::StemChannelSelection(),
#endif
            false);
}

void PlayerManager::slotLoadLocationIntoNextAvailableDeck(const QString& location, bool play) {
    auto locker = QMutexLocker(&m_mutex);
    BaseTrackPlayer* pDeck = findFirstStoppedPlayerInList(m_decks);
    if (pDeck == nullptr) {
        qDebug() << "PlayerManager: No stopped deck found, not loading track!";
        return;
    }

    slotLoadLocationToPlayer(location, pDeck->getGroup(), play);
}

void PlayerManager::slotLoadTrackIntoNextAvailableSampler(TrackPointer pTrack) {
    auto locker = QMutexLocker(&m_mutex);
    BaseTrackPlayer* pSampler = findFirstStoppedPlayerInList(m_samplers);
    if (pSampler == nullptr) {
        qDebug() << "PlayerManager: No stopped sampler found, not loading track!";
        return;
    }
    locker.unlock();

#ifdef __STEM__
    pSampler->slotLoadTrack(pTrack, mixxx::StemChannelSelection(), false);
#else
    pSampler->slotLoadTrack(pTrack, false);
#endif
}

void PlayerManager::setFullAnalysis(bool full) {
    if (full == m_fullAnalysis) {
        return;
    }
    m_fullAnalysis = full;
    if (!full) {
        return;
    }
    for (const Deck* pDeck : std::as_const(m_decks)) {
        const TrackPointer pTrack = pDeck->getLoadedTrack();
        if (pTrack && (!pTrack->getBeats() || !pTrack->getWaveform())) {
            slotAnalyzeTrack(pTrack);
        }
    }
}

void PlayerManager::setMeasureLevels(bool measure) {
    if (measure == m_measureLevels) {
        return;
    }
    m_measureLevels = measure;
    if (!measure) {
        return;
    }
    // AUTO GAIN was switched on: also for the tracks that are in the decks already.
    for (const Deck* pDeck : std::as_const(m_decks)) {
        const TrackPointer pTrack = pDeck->getLoadedTrack();
        if (pTrack && !pTrack->getReplayGain().hasRatio()) {
            slotAnalyzeTrack(pTrack);
        }
    }
}

void PlayerManager::slotAnalyzeTrack(TrackPointer track) {
    VERIFY_OR_DEBUG_ASSERT(track) {
        return;
    }
    if (m_pTrackAnalysisScheduler) {
        AnalyzerTrack::Options options;
        options.levelsOnly = !m_fullAnalysis;
        options.storedOnly = !m_fullAnalysis && !m_measureLevels;
        if (m_pTrackAnalysisScheduler->scheduleTrack(
                    AnalyzerScheduledTrack(track->getId(), options))) {
            m_pTrackAnalysisScheduler->resume();
        }
        // The first progress signal will suspend a running batch analysis
        // until all loaded tracks have been analyzed. Emit it once just now
        // before any signals from the analyzer queue arrive.
        emit trackAnalyzerProgress(track->getId(), kAnalyzerProgressUnknown);
    }
}

void PlayerManager::slotSaveEjectedTrack(TrackPointer track) {
    VERIFY_OR_DEBUG_ASSERT(track) {
        return;
    }
    const TrackId id = track->getId();
    if (id == m_lastEjectedTrackId) {
        return;
    }
    m_secondLastEjectedTrackId = m_lastEjectedTrackId;
    m_lastEjectedTrackId = id;
}

void PlayerManager::onTrackAnalysisProgress(TrackId trackId, AnalyzerProgress analyzerProgress) {
    emit trackAnalyzerProgress(trackId, analyzerProgress);
}

void PlayerManager::onTrackAnalysisFinished() {
    emit trackAnalyzerIdle();
}

int PlayerManager::numberOfDecks() const {
    return static_cast<int>(m_pCONumDecks->get());
}

int PlayerManager::numberOfPreviewDecks() const {
    return static_cast<int>(m_pCONumPreviewDecks->get());
}

int PlayerManager::numberOfSamplers() const {
    return static_cast<int>(m_pCONumSamplers->get());
}
