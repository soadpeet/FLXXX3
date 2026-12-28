#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QSharedPointer>
#include <QString>
#include <memory>

#include "audio/types.h"
#include "control/pollingcontrolproxy.h"
#include "engine/sidechain/enginenetworkstream.h"
#include "preferences/usersettings.h"
#include "soundio/portaudioenumerator.h"
#include "soundio/sounddevice.h"
#include "soundio/sounddeviceenumerator.h"
#include "soundio/sounddevicenetwork.h"
#include "soundio/sounddevicestatus.h"
#include "soundio/soundmanagerconfig.h"
#include "util/cmdlineargs.h"
#include "util/types.h"

class EngineMixer;
class ControlObject;
class PipewireEnumerator;

#define SOUNDMANAGER_DISCONNECTED 0
#define SOUNDMANAGER_CONNECTING 1
#define SOUNDMANAGER_CONNECTED 2


class SoundManager : public QObject {
    Q_OBJECT
  public:
    SoundManager(UserSettingsPointer pConfig, EngineMixer* pEngineMixer);
    ~SoundManager() override;

    // Returns a list of all devices we've enumerated that match the provided
    // filterApi, and have at least one output or input channel if the
    // bOutputDevices or bInputDevices are set, respectively.
    QList<SoundDevicePointer> getDeviceList(
            const QString& filterAPI, bool bOutputDevices, bool bInputDevices) const;

    // Creates a list of sound devices
    void clearAndQueryDevices();
    void queryDevices();

    // Opens all the devices chosen by the user in the preferences dialog, and
    // establishes the proper connections between them and the mixing engine.
    SoundDeviceStatus setupDevices();

    // Playermanager will notify us when the number of decks changes.
    void setConfiguredDeckCount(int count);
    int getConfiguredDeckCount() const;

    SoundDevicePointer getErrorDevice() const;
    QString getErrorDeviceName() const;
    QString getLastErrorMessage(SoundDeviceStatus status) const;

    // Returns a list of samplerates we will attempt to support for a given API.
    QList<mixxx::audio::SampleRate> getSampleRates(const QString& api) const;

    // Convenience overload for SoundManager::getSampleRates(QString)
    QList<mixxx::audio::SampleRate> getSampleRates() const;

    // Get a list of host APIs supported by PortAudio.
    QList<QString> getHostAPIList() const;
    SoundManagerConfig getConfig() const;
#ifdef __ANDROID__
    // Android edition (UTILITY > AUDIO OUTPUT): only the main output (stereo)
    // is opened. Android then offers the low latency path, but the headphone
    // cue of the controller is silent.
    // Android edition (ADVANCED SETTINGS > AUDIO): value saved in group [AndroidDJ]
    // (0 = not set).
    unsigned int androidUintSetting(const QString& key) const {
        return m_pConfig
                ->getValue(ConfigKey(QStringLiteral("[AndroidDJ]"), key),
                        QStringLiteral("0"))
                .toUInt();
    }
    bool androidStereoOnly() const {
        return m_pConfig->getValue(ConfigKey(QStringLiteral("[AndroidDJ]"), QStringLiteral("audioStereo")),
                       QStringLiteral("0")) == QStringLiteral("1");
    }
#endif
    SoundDeviceStatus setConfig(const SoundManagerConfig& config);
    // Due to a bug in in PulseAudio, we must give at least 5 seconds of cool
    // down before performing further audio related operation. This sleep
    // happens during the function call by default (synchronous blocking), but
    // the caller may decide to use the async version, and must not performs any
    // audio operation till it received the `devicesClosed` signal
    void closeActiveConfig(bool async = false);
    void checkConfig();
#ifdef FLXXX3
    /// The controller came after the start (desktop): lists the sound devices again and
    /// routes main and headphones to it (applyPreferredRouting()).
    void applyPreferredRoutingAgain();
    /// Android: the system sends the sound somewhere else now (Android Auto). The fast output
    /// is wired to the speaker it was opened on and stays there: opened again it goes where
    /// the system wants it. Does nothing when the sound goes to a controller.
    void reopenSystemOutput();
    /// Android: closes the output while nothing plays in the background (an open one keeps the
    /// engine running, and Android ends apps that use more than 2 % CPU there). Only when the
    /// sound goes to the system output alone. True: closed now.
    bool sleepSystemOutput();
    /// Opens it again (does nothing when it is not asleep).
    void wakeSystemOutput();
    /// Desktop: the configured devices could not be opened. Tries every WASAPI and
    /// DirectSound output, one after the other (not saved: the configured devices are tried
    /// again at the next start). Ok when one of them runs.
    SoundDeviceStatus setupFallbackDevices();
#endif

    void onDeviceOutputCallback(const SINT iFramesPerBuffer);

    // Used by SoundDevices to "push" any audio from their inputs that they have
    // into the mixing engine.
    void pushInputBuffer(const AudioInput& input, const SINT iFramesPerBuffer);
    void pushInputBuffers(const QList<AudioInputBuffer>& inputs,
                          const SINT iFramesPerBuffer);

    void writeProcess(SINT framesPerBuffer) const;
    void readProcess(SINT framesPerBuffer) const;

    void registerOutput(const AudioOutput& output, AudioSource* src);
    void registerInput(const AudioInput& input, AudioDestination* dest);
    QList<AudioOutput> registeredOutputs() const;
    QList<AudioInput> registeredInputs() const;

    QSharedPointer<EngineNetworkStream> getNetworkStream() const {
        return m_pNetworkStream;
    }

    void underflowHappened(int code) {
        m_underflowHappened = 1;
        // Disable the engine warnings by default, because printing a warning is a
        // locking function that will make the problem worse
        if (CmdlineArgs::Instance().getDeveloper()) {
            qWarning() << "underflowHappened code:" << code;
        }
    }

    void processUnderflowHappened(SINT framesPerBuffer);

    UserSettingsPointer userSettings() const {
        return m_pConfig;
    }

    void resetUnderflowCount() {
        m_audioLatencyOverloadCount.set(0);
    }

    void updateDeviceChannels(SoundDevicePointer pDevice);
    bool isPipewireSelected() {
#ifdef __PIPEWIRE__
        return CmdlineArgs::Instance().getDeveloper() && m_pipewireEnabled;
#else
        return false;
#endif
    }

    bool pipewireSkipConfig() {
        return isPipewireSelected() &&
                m_pConfig->getValue(
                        ConfigKey("[App]",
                                QStringLiteral("pipewire_patchbay_sync")),
                        false);
    }

    CSAMPLE* getInputBuffer(const AudioInput& input) {
        if (!m_inputBuffers.contains(input)) {
            qWarning() << "getInputBuffer does not have" << input.getString();
        }
        return m_inputBuffers.value(input);
    }

    const CSAMPLE* getOutputBuffer(const AudioOutput& output) {
        const float* buffer = m_registeredSources.value(output)->buffer(output).data();
        if (!buffer) {
            qWarning() << "getOutputBuffer does not have" << output.getString();
        }
        return buffer;
    }

    void configureInput(const AudioInput& input);
    void unconfigureInput(const AudioInput& input);
    void configureOutput(const AudioOutput& output);
    void unconfigureOutput(const AudioOutput& output);

    void loadConfig();
    void invalidateConfig();
  signals:
    void deviceAdded(SoundDevicePointer pDevice);
    void deviceRemoved(SoundDevicePointer pDevice);
    void deviceChannelsUpdated(SoundDevicePointer pDevice);
    void deviceConnected(const SoundDeviceId& pDevice, const AudioPath* pPath);
    void deviceDisconnected(const AudioPath* pPath);

    void devicesUpdated(); // emitted when pointers to SoundDevices go stale
    void devicesSetup(); // emitted when the sound devices have been set up
    void devicesClosed(); // emitted when the sound devices have been closed and resources freed
    void outputRegistered(const AudioOutput& output, AudioSource* src);
    void inputRegistered(const AudioInput& input, AudioDestination* dest);
    void configInvalidated();

  private slots:
    void completeDevicesClosing();

  public slots:
    void addDevice(SoundDevicePointer pDevice);
    void removeDevice(SoundDevicePointer pDevice);
    void devicesEnumerated();

  private:
    // Closes all the devices and empties the list of devices we have.
    void clearDeviceList(bool sleepAfterClosing);

    // Closes all the open sound devices. Because multiple soundcards might be
    // open, this method simply runs through the list of all known soundcards
    // (from PortAudio) and attempts to close them all. Closing a soundcard that
    // isn't open is safe.
    void closeDevices(bool sleepAfterClosing, bool async = false);

    bool jackApiUsed() const {
        return m_config.getAPI() == SoundManagerConfig::kAPIJack;
    }

    EngineMixer* m_pEngineMixer;
    UserSettingsPointer m_pConfig;
    QList<SoundDevicePointer> m_devices;
    QHash<AudioInput, CSAMPLE*> m_inputBuffers;

    SoundManagerConfig m_config;
    SoundDevicePointer m_pErrorDevice;
    QHash<AudioOutput, AudioSource*> m_registeredSources;
    QMultiHash<AudioInput, AudioDestination*> m_registeredDestinations;
    ControlObject* m_pControlObjectSoundStatusCO;
    // Android: closed by sleepSystemOutput().
    [[maybe_unused]] bool m_outputAsleep{false};
    ControlObject* m_pControlObjectVinylControlGainCO;

    QAtomicInt m_underflowHappened;
    int m_underflowUpdateCount;
    PollingControlProxy m_audioLatencyOverloadCount;
    PollingControlProxy m_audioLatencyOverload;

    std::unique_ptr<SoundDeviceEnumerator> m_pEnumerator;

    QSharedPointer<EngineNetworkStream> m_pNetworkStream;
    QSharedPointer<SoundDeviceNetwork> m_pNetworkDevice;
    bool m_pipewireEnabled;
};
