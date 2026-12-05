#include "soundio/soundmanagerconfig.h"


#include <QFile>
#include <QRegularExpression>
#include <QtGlobal>
#include <algorithm>

#include "audio/types.h"
#ifdef FLXXX3
#include "controllers/supportedcontrollers.h"
#endif
#include "soundio/sounddevice.h"
#include "soundio/soundmanager.h"
#include "soundio/soundmanagerutil.h"
#include "util/cmdlineargs.h"
#include "util/math.h"

#if defined(FLXXX3) && defined(__WINDOWS__)
#include <portaudio.h>
#endif

const QString SoundManagerConfig::kAPINone = QStringLiteral("None");
const QString SoundManagerConfig::kAPIJack = QStringLiteral("JACK Audio Connection Kit");
const QString SoundManagerConfig::kAPIAlsa = QStringLiteral("ALSA");
const QString SoundManagerConfig::kAPIOss = QStringLiteral("OSS");
const QString SoundManagerConfig::kAPIAsio = QStringLiteral("ASIO");
const QString SoundManagerConfig::kAPIDirectSound = QStringLiteral("Windows DirectSound");
const QString SoundManagerConfig::kAPIWasapi = QStringLiteral("Windows WASAPI");
// NOTE: This is what our patched version of PortAudio uses for the Core Audio
// backend on iOS. If/when upstream supports iOS officially
// (https://github.com/PortAudio/portaudio/pull/881), we may have to update this
const QString SoundManagerConfig::kAPIIosAudio = QStringLiteral("iOS Audio");
const QString SoundManagerConfig::kAPICoreAudio = QStringLiteral("Core Audio");
const QString SoundManagerConfig::kAPIPipewire = QStringLiteral("PipeWire");

const QString SoundManagerConfig::kEmptyComboBox = QStringLiteral("---");
const unsigned int SoundManagerConfig::kDefaultDeckCount = 2;

const int SoundManagerConfig::kDefaultSyncBuffers = 2;

namespace {
const QString xmlRootElement = "SoundManagerConfig";
const QString xmlAttributeApi = "api";
const QString xmlAttributeSampleRate = "samplerate";
const QString xmlAttributeBufferSize = "latency";
const QString xmlAttributeSyncBuffers = "sync_buffers";
const QString xmlAttributeForceNetworkClock = "force_network_clock";
const QString xmlAttributeDeckCount = "deck_count";

const QString xmlElementSoundDevice = "SoundDevice";
const QString xmlAttributeDeviceName = "name";
const QString xmlAttributeAlsaHwDevice = "alsaHwDevice";
const QString xmlAttributeDeviceIndex = "deviceIndex";

const QString xmlElementOutput = "output";
const QString xmlElementInput = "input";

const QRegularExpression kLegacyFormatRegex("((\\d*), )(.*) \\((plug)?(hw:(\\d)+(,(\\d)+))?\\)");
} // namespace

SoundManagerConfig::SoundManagerConfig(SoundManager* pSoundManager)
        : m_api(kAPINone),
          m_sampleRate(kFallbackSampleRate),
          m_deckCount(kDefaultDeckCount),
          m_audioBufferSizeIndex(kDefaultAudioBufferSizeIndex),
          m_syncBuffers(2),
          m_forceNetworkClock(false),
          m_iNumMicInputs(0),
          m_bExternalRecordBroadcastConnected(false),
          m_pSoundManager(pSoundManager) {
    m_configFile = QFileInfo(QDir(CmdlineArgs::Instance().getSettingsPath()).filePath(SOUNDMANAGERCONFIG_FILENAME));
}

/**
 * Read the SoundManagerConfig xml serialization at the predetermined
 * path
 * @returns false if the file can't be read or is invalid XML, true otherwise
 */
bool SoundManagerConfig::readFromDisk() {
    QFile file(m_configFile.absoluteFilePath());
    QDomElement rootElement;
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    if (!m_doc.setContent(&file)) {
        file.close();
        return false;
    }
    file.close();
    rootElement = m_doc.documentElement();

    setAPI(rootElement.attribute(xmlAttributeApi));

    if (m_pSoundManager->isPipewireSelected() and m_api != SoundManagerConfig::kAPIPipewire) {
        // PipeWire check box just changed, current config is useless
        m_doc.clear();
        return false;
    }

    setSampleRate(mixxx::audio::SampleRate(
            rootElement.attribute(xmlAttributeSampleRate, "0").toUInt()));
    // audioBufferSizeIndex is refereed as "latency" in the config file
    setAudioBufferSizeIndex(rootElement.attribute(xmlAttributeBufferSize, "0").toUInt());
    setSyncBuffers(rootElement.attribute(xmlAttributeSyncBuffers, "2").toUInt());
    setForceNetworkClock(rootElement.attribute(xmlAttributeForceNetworkClock,
            "0").toUInt() != 0);
    setDeckCount(rootElement.attribute(xmlAttributeDeckCount,
                                    QString::number(kDefaultDeckCount))
                         .toUInt());

    return true;
}

bool SoundManagerConfig::validateDevices() {
    clearOutputs();
    clearInputs();

    if (m_doc.isNull()) {
        return false;
    }

    VERIFY_OR_DEBUG_ASSERT(m_pSoundManager != nullptr) {
        return false;
    }

    QDomElement rootElement = m_doc.documentElement();
    QDomNodeList devElements(rootElement.elementsByTagName(xmlElementSoundDevice));

    const QList<SoundDevicePointer> soundDevices =
            m_pSoundManager->getDeviceList(m_api, true, true);

    for (int i = 0; i < devElements.count(); ++i) {
        QDomElement devElement(devElements.at(i).toElement());
        if (devElement.isNull()) {
            continue;
        }
        SoundDeviceId deviceIdFromFile;
        deviceIdFromFile.name = devElement.attribute(xmlAttributeDeviceName);
        if (deviceIdFromFile.name.isEmpty()) {
            continue;
        }

        // TODO: remove this ugly hack after Mixxx 2.2.3 is released
        QRegularExpressionMatch match = kLegacyFormatRegex.match(deviceIdFromFile.name);
        if (match.hasMatch()) {
            deviceIdFromFile.name = match.captured(3);
            deviceIdFromFile.alsaHwDevice = match.captured(5);
            deviceIdFromFile.deviceIndex = match.captured(2).toInt();
        } else {
            deviceIdFromFile.alsaHwDevice = devElement.attribute(xmlAttributeAlsaHwDevice);
            deviceIdFromFile.deviceIndex = devElement.attribute(xmlAttributeDeviceIndex).toInt();
        }

        int devicesMatchingByName = 0;
        for (const auto& soundDevice : soundDevices) {
            SoundDeviceId hardwareDeviceId = soundDevice->getDeviceId();
            if (hardwareDeviceId.name == deviceIdFromFile.name) {
                devicesMatchingByName++;
            }
        }

        QDomNodeList outElements(devElement.elementsByTagName(xmlElementOutput));
        QDomNodeList inElements(devElement.elementsByTagName(xmlElementInput));

        if (devicesMatchingByName == 0) {
            continue;
        } else if (devicesMatchingByName == 1) {
            // There is only one device with this name, so it is unambiguous
            // which it is. Neither the alsaHwDevice nor deviceIndex are
            // very reliable as persistent identifiers across restarts of Mixxx.
            // Set deviceIdFromFile's alsaHwDevice and deviceIndex to match
            // the hardwareDeviceId so operator== works for SoundDeviceId.
            for (const auto& soundDevice : soundDevices) {
                SoundDeviceId hardwareDeviceId = soundDevice->getDeviceId();
                if (hardwareDeviceId.name == deviceIdFromFile.name) {
                    deviceIdFromFile.alsaHwDevice = hardwareDeviceId.alsaHwDevice;
                    deviceIdFromFile.deviceIndex = hardwareDeviceId.deviceIndex;
                }
            }
        } else {
            // It is not clear which hardwareDeviceId corresponds to the device
            // listed in the configuration file using only the name.
            if (!deviceIdFromFile.alsaHwDevice.isEmpty()) {
                // If using ALSA, attempt to match based on the ALSA device name.
                // This is reliable between restarts of Mixxx until the user
                // unplugs an audio interface or restarts Linux.
                // NOTE(Be): I am not sure if there is a way to assign a
                // persistent ALSA device name across restarts of Linux for
                // multiple devices with the same name. This might be possible
                // somehow with a udev rule matching device serial numbers, but
                // I have not tested this.
                for (const auto& soundDevice : soundDevices) {
                    SoundDeviceId hardwareDeviceId = soundDevice->getDeviceId();
                    if (hardwareDeviceId.name == deviceIdFromFile.name
                            && hardwareDeviceId.alsaHwDevice == deviceIdFromFile.alsaHwDevice) {
                        deviceIdFromFile.deviceIndex = hardwareDeviceId.deviceIndex;
                        break;
                    }
                }
            } else {
                // Check if the one of the matching devices has the configured in and output channels
                for (const auto& soundDevice : soundDevices) {
                    SoundDeviceId hardwareDeviceId = soundDevice->getDeviceId();
                    if (hardwareDeviceId.name == deviceIdFromFile.name &&
                            soundDevice->getNumOutputChannels() >=
                                    outElements.count() &&
                            soundDevice->getNumInputChannels() >=
                                    inElements.count()) {
                        deviceIdFromFile.deviceIndex = hardwareDeviceId.deviceIndex;
                        break;
                    }
                }
            }
        }

        for (int j = 0; j < outElements.count(); ++j) {
            QDomElement outElement(outElements.at(j).toElement());
            if (outElement.isNull()) {
                continue;
            }
            AudioOutput out(AudioOutput::fromXML(outElement));
            if (out.getType() == AudioPathType::Invalid) {
                continue;
            }
            bool dupe(false);
            for (const AudioOutput& otherOut : std::as_const(m_outputs)) {
                if (out == otherOut
                        && out.getChannelGroup() == otherOut.getChannelGroup()) {
                    dupe = true;
                    break;
                }
            }
            if (dupe) {
                continue;
            }

            addOutput(deviceIdFromFile, out);
        }
        for (int j = 0; j < inElements.count(); ++j) {
            QDomElement inElement(inElements.at(j).toElement());
            if (inElement.isNull()) {
                continue;
            }
            AudioInput in(AudioInput::fromXML(inElement));
            if (in.getType() == AudioPathType::Invalid) {
                continue;
            }
            bool dupe(false);
            for (const AudioInput& otherIn : std::as_const(m_inputs)) {
                if (in == otherIn
                        && in.getChannelGroup() == otherIn.getChannelGroup()) {
                    dupe = true;
                    break;
                }
            }
            if (dupe) {
                continue;
            }
            addInput(deviceIdFromFile, in);
        }
    }
    return true;
}

bool SoundManagerConfig::writeToDisk() const {
    QDomDocument doc(xmlRootElement);
    QDomElement docElement(doc.createElement(xmlRootElement));
    docElement.setAttribute(xmlAttributeApi, m_api);
    docElement.setAttribute(xmlAttributeSampleRate, m_sampleRate.value());
    docElement.setAttribute(xmlAttributeBufferSize, m_audioBufferSizeIndex);
    docElement.setAttribute(xmlAttributeSyncBuffers, m_syncBuffers);
    docElement.setAttribute(xmlAttributeForceNetworkClock, m_forceNetworkClock);
    docElement.setAttribute(xmlAttributeDeckCount, m_deckCount);
    doc.appendChild(docElement);

    const QSet<SoundDeviceId> deviceIds = getDevices();
    for (const auto& deviceId : deviceIds) {
        QDomElement devElement(doc.createElement(xmlElementSoundDevice));
        devElement.setAttribute(xmlAttributeDeviceName, deviceId.name);
        devElement.setAttribute(xmlAttributeDeviceIndex, deviceId.deviceIndex);
        if (m_api == SoundManagerConfig::kAPIAlsa) {
            devElement.setAttribute(xmlAttributeAlsaHwDevice, deviceId.alsaHwDevice);
        }

        for (auto it = m_inputs.constFind(deviceId);
                it != m_inputs.constEnd() && it.key() == deviceId;
                ++it) {
            QDomElement inElement(doc.createElement(xmlElementInput));
            it.value().toXML(&inElement);
            devElement.appendChild(inElement);
        }

        for (auto it = m_outputs.constFind(deviceId);
                it != m_outputs.constEnd() && it.key() == deviceId;
                ++it) {
            QDomElement outElement(doc.createElement(xmlElementOutput));
            it.value().toXML(&outElement);
            devElement.appendChild(outElement);
        }
        docElement.appendChild(devElement);
    }

    QFile file(m_configFile.absoluteFilePath());
    if (!file.open(QIODevice::Truncate | QIODevice::WriteOnly)) {
        return false;
    }
    file.write(doc.toString().toUtf8());
    file.close();
    return true;
}

QString SoundManagerConfig::getAPI() const {
    return m_api;
}

void SoundManagerConfig::setAPI(const QString &api) {
    // SoundManagerConfig doesn't necessarily have access to a SoundManager
    // instance, so I can't check for input validity here -- bkgood
    m_api = api;
}

/**
 * Checks that the API in the object is valid according to the list of APIs
 * given by SoundManager.
 * @returns false if the API is not found in SoundManager's list, otherwise
 *          true
 */
bool SoundManagerConfig::checkAPI() {
    VERIFY_OR_DEBUG_ASSERT(m_pSoundManager != nullptr) {
        return false;
    }
    if (!m_pSoundManager->getHostAPIList().contains(m_api) && m_api != kAPINone) {
        return false;
    }
    return true;
}

mixxx::audio::SampleRate SoundManagerConfig::getSampleRate() const {
    return m_sampleRate;
}

void SoundManagerConfig::setSampleRate(mixxx::audio::SampleRate sampleRate) {
#ifdef __ANDROID__
    // ADVANCED SETTINGS > AUDIO: 44.1 or 48 kHz, read when the app starts.
    if (m_pSoundManager) {
        const unsigned int rate = m_pSoundManager->androidUintSetting(
                QStringLiteral("adv_audio_rate"));
        if (rate == 44100 || rate == 48000) {
            sampleRate = mixxx::audio::SampleRate(rate);
        }
    }
#endif
    // making sure we don't divide by zero elsewhere
    m_sampleRate = sampleRate.isValid() ? sampleRate : kFallbackSampleRate;
}

unsigned int SoundManagerConfig::getSyncBuffers() const {
    return m_syncBuffers;
}

void SoundManagerConfig::setSyncBuffers(unsigned int syncBuffers) {
    // making sure we don't divide by zero elsewhere
    m_syncBuffers = qMin(syncBuffers, (unsigned int)2);
}

bool SoundManagerConfig::getForceNetworkClock() const {
    return m_forceNetworkClock;
}

void SoundManagerConfig::setForceNetworkClock(bool force) {
    m_forceNetworkClock = force;
}

/**
 * Checks that the sample rate in the object is valid according to the list of
 * sample rates given by SoundManager.
 * @returns false if the sample rate is not found in SoundManager's list,
 *          otherwise true
 */
bool SoundManagerConfig::checkSampleRate(const SoundManager &soundManager) {
    if (!soundManager.getSampleRates(m_api).contains(m_sampleRate)) {
        return false;
    }
    return true;
}

unsigned int SoundManagerConfig::getDeckCount() const {
    return m_deckCount;
}

void SoundManagerConfig::setDeckCount(unsigned int deckCount) {
    m_deckCount = deckCount;
}

void SoundManagerConfig::setCorrectDeckCount(int configuredDeckCount) {
    int minimum_deck_count = 0;

    const QSet<SoundDeviceId> deviceIds = getDevices();
    for (const auto& deviceId : deviceIds) {
        for (auto it = m_inputs.constFind(deviceId);
                it != m_inputs.constEnd() && it.key() == deviceId;
                ++it) {
            const int index = it.value().getIndex();
            const AudioPathType type = it.value().getType();
            if ((type == AudioPathType::Deck ||
                        type == AudioPathType::VinylControl ||
                        type == AudioPathType::Auxiliary) &&
                    index + 1 > minimum_deck_count) {
                qDebug() << "Found an input connection above current deck count";
                minimum_deck_count = index + 1;
            }
        }
        for (auto it = m_outputs.constFind(deviceId);
                it != m_outputs.constEnd() && it.key() == deviceId;
                ++it) {
            const int index = it.value().getIndex();
            const AudioPathType type = it.value().getType();
            if (type == AudioPathType::Deck && index + 1 > minimum_deck_count) {
                qDebug() << "Found an output connection above current deck count";
                minimum_deck_count = index + 1;
            }
        }
    }

    if (minimum_deck_count > configuredDeckCount) {
        m_deckCount = minimum_deck_count;
    } else {
        m_deckCount = configuredDeckCount;
    }
}

unsigned int SoundManagerConfig::getAudioBufferSizeIndex() const {
    return m_audioBufferSizeIndex;
}

// This reflects the configured value only. In case of JACK the
// setting of the JACK server is used.
unsigned int SoundManagerConfig::getFramesPerBuffer() const {
    if (m_api == SoundManagerConfig::kAPIPipewire) {
        unsigned int audioBufferSizeIndex = m_audioBufferSizeIndex;
        VERIFY_OR_DEBUG_ASSERT(audioBufferSizeIndex > 0) {
            const int index1024frames = 5;
            audioBufferSizeIndex = index1024frames;
        }

        // audioBufferSize combobox contains from 64 to 4096 frames
        return 1 << (audioBufferSizeIndex + 5);
    } else if (m_api == SoundManagerConfig::kAPIJack) {
        // in case of jack we configure the frames/period
        if (m_audioBufferSizeIndex ==
                static_cast<unsigned int>(
                        JackAudioBufferSizeIndex::Size4096fpp)) {
            return 4096;
        } else if (m_audioBufferSizeIndex ==
                static_cast<unsigned int>(
                        JackAudioBufferSizeIndex::Size2048fpp)) {
            return 2048;
        }
        // default is auto <= 1024
        // The Jack buffer size can change at any time, so we
        // need buffers for the maximum of 1024 (limited by Portaudio).
        return 1024;
    }

    // With the other APIs we calc the frames per buffer form the sample rate

    // endless loop otherwise
    unsigned int audioBufferSizeIndex = m_audioBufferSizeIndex;
    VERIFY_OR_DEBUG_ASSERT(audioBufferSizeIndex > 0) {
        audioBufferSizeIndex = kDefaultAudioBufferSizeIndex;
    }

#ifdef __ANDROID__
    // Android edition: with the own USB audio driver the buffer is small (256
    // frames at 48 kHz, ~5 ms); file ".../files/audio_usb_idx" overrides the index.
    {
        audioBufferSizeIndex = static_cast<unsigned int>(AudioBufferSizeIndex::Size5xms);
        QFile idx(QStringLiteral("/sdcard/Android/data/de.biggo.flxxx3/files/audio_usb_idx"));
        if (idx.open(QIODevice::ReadOnly)) {
            const unsigned int v = idx.readAll().trimmed().toUInt();
            if (v >= 1 && v <= 7) {
                audioBufferSizeIndex = v;
            }
        }
        // ADVANCED SETTINGS > AUDIO (2 = 128 frames ... 5 = 1024 frames at 48 kHz)
        if (m_pSoundManager) {
            const unsigned int v = m_pSoundManager->androidUintSetting(
                    QStringLiteral("adv_audio_buffer"));
            if (v >= 2 && v <= 5) {
                audioBufferSizeIndex = v;
            }
        }
    }
#endif
    const unsigned int sampleRateKhz = static_cast<unsigned int>(m_sampleRate / 1000);
    return std::bit_ceil(sampleRateKhz) << (audioBufferSizeIndex - 1);
}

// Set the audio buffer size
// @warning This IS NOT a value in milliseconds, or a number of frames per
// buffer. It is an index, where 1 is the first power-of-two buffer size (in
// frames) which corresponds to a latency greater than or equal to 1 ms, 2 is
// the second, etc. This is so that latency values are roughly equivalent
// between different sample rates.
void SoundManagerConfig::setAudioBufferSizeIndex(unsigned int sizeIndex) {
#ifdef __ANDROID__
    // Android edition: small, fixed buffer (about 10 ms) so that the sound
    // follows the buttons closely; the saved value is ignored.
    sizeIndex = static_cast<unsigned int>(AudioBufferSizeIndex::Size10xms);
#endif
    // latency should be either the min of kMaxAudioBufferSizeIndex and the passed value
    // if it's 0, pretend it was 1 -- bkgood
    m_audioBufferSizeIndex = sizeIndex != 0 ? math_min(sizeIndex, kMaxAudioBufferSizeIndex) : 1;
}

void SoundManagerConfig::addOutput(const SoundDeviceId &device, const AudioOutput &out) {
    m_outputs.insert(device, out);
}

void SoundManagerConfig::addInput(const SoundDeviceId &device, const AudioInput &in) {
    m_inputs.insert(device, in);
    if (in.getType() == AudioPathType::Microphone) {
        m_iNumMicInputs++;
    } else if (in.getType() == AudioPathType::RecordBroadcast) {
        m_bExternalRecordBroadcastConnected = true;
    }
}

QMultiHash<SoundDeviceId, AudioOutput> SoundManagerConfig::getOutputs() const {
    return m_outputs;
}

QMultiHash<SoundDeviceId, AudioInput> SoundManagerConfig::getInputs() const {
    return m_inputs;
}

QMultiHash<SoundDeviceId, AudioOutput>& SoundManagerConfig::getOutputsRef() {
    return m_outputs;
}

QMultiHash<SoundDeviceId, AudioInput>& SoundManagerConfig::getInputsRef() {
    return m_inputs;
}

void SoundManagerConfig::clearOutputs() {
    m_outputs.clear();
}

void SoundManagerConfig::clearInputs() {
    m_inputs.clear();
    m_iNumMicInputs = 0;
    m_bExternalRecordBroadcastConnected = false;
}

bool SoundManagerConfig::hasMicInputs() {
    return m_iNumMicInputs;
}

bool SoundManagerConfig::hasExternalRecordBroadcast() {
    return m_bExternalRecordBroadcastConnected;
}

/**
 * Loads default values for API, main output, sample rate and/or latency.
 * @param soundManager pointer to SoundManager instance to load data from
 * @param flags Bitfield to determine which defaults to load, use something
 *              like SoundManagerConfig::API | SoundManagerConfig::DEVICES to
 *              load default API and main device.
 */
void SoundManagerConfig::loadDefaults(SoundManager* soundManager, unsigned int flags) {
    if (flags & SoundManagerConfig::API) {
        QList<QString> apiList = soundManager->getHostAPIList();
        if (!apiList.isEmpty()) {
#ifdef __LINUX__
            // Check if PipeWire checkbox selected
            if (m_pSoundManager->isPipewireSelected()) {
                m_api = SoundManagerConfig::kAPIPipewire;
                // Check for JACK and use that if it's available, otherwise use ALSA
            } else if (apiList.contains(SoundManagerConfig::kAPIJack)) {
                m_api = SoundManagerConfig::kAPIJack;
            } else {
                m_api = SoundManagerConfig::kAPIAlsa;
            }
#endif
#ifdef __WINDOWS__
            //Existence of ASIO doesn't necessarily mean you've got ASIO devices
            //Do something more advanced one day if you like - Adam
            // hoping this counts as more advanced, tests if ASIO is an option
            // and then that we have at least one ASIO output device -- bkgood
            auto deviceList = soundManager->getDeviceList(
                    SoundManagerConfig::kAPIAsio, true, false);
            if (apiList.contains(SoundManagerConfig::kAPIAsio) && !deviceList.isEmpty()) {
                m_api = SoundManagerConfig::kAPIAsio;
            } else {
                m_api = SoundManagerConfig::kAPIDirectSound;
            }
#ifdef FLXXX3
            // Not just any ASIO driver (onboard "Realtek ASIO" and the like often do not
            // open): WASAPI. The ASIO driver of a supported controller is still chosen by
            // applyPreferredRouting().
            m_api = !soundManager->getDeviceList(kAPIWasapi, true, false).isEmpty()
                    ? kAPIWasapi
                    : kAPIDirectSound;
#endif
#endif
#ifdef __ANDROID__
            // Android only offers the Oboe host API. Prefer an entry that
            // names it, otherwise take the first one.
            m_api = apiList.first();
            for (const QString& api : std::as_const(apiList)) {
                if (api.contains(QStringLiteral("oboe"), Qt::CaseInsensitive)) {
                    m_api = api;
                    break;
                }
            }
#endif
#ifdef Q_OS_IOS
            m_api = SoundManagerConfig::kAPIIosAudio;
#elif defined(Q_OS_MACOS)
            m_api = SoundManagerConfig::kAPICoreAudio;
#endif
        }
    }

    mixxx::audio::SampleRate defaultSampleRate = kFallbackSampleRate;
    if (flags & SoundManagerConfig::DEVICES) {
        clearOutputs();
        clearInputs();
        QList<SoundDevicePointer> outputDevices =
                soundManager->getDeviceList(m_api, true, false);
#if defined(FLXXX3) && defined(__ANDROID__)
        // Without controller: headphones (wired, Bluetooth, USB) before the
        // built-in speaker and earpiece.
        std::stable_sort(outputDevices.begin(),
                outputDevices.end(),
                [](const SoundDevicePointer& a, const SoundDevicePointer& b) {
                    const auto builtIn = [](const SoundDevicePointer& pDevice) {
                        const QString& name = pDevice->getDeviceId().name;
                        return name.endsWith(QStringLiteral(": Speaker")) ||
                                name.endsWith(QStringLiteral(": Earpiece"));
                    };
                    return !builtIn(a) && builtIn(b);
                });
#endif
#if defined(FLXXX3) && defined(__WINDOWS__)
        // Without controller: the output Windows uses by default (speakers, headphones)
        // first, not just the first device of the list.
        std::stable_sort(outputDevices.begin(),
                outputDevices.end(),
                [](const SoundDevicePointer& a, const SoundDevicePointer& b) {
                    const auto isDefault = [](const SoundDevicePointer& pDevice) {
                        const int index = pDevice->getDeviceId().deviceIndex;
                        const PaDeviceInfo* pInfo = index >= 0 ? Pa_GetDeviceInfo(index) : nullptr;
                        const PaHostApiInfo* pApi = pInfo ? Pa_GetHostApiInfo(pInfo->hostApi) : nullptr;
                        return pApi && pApi->defaultOutputDevice == index;
                    };
                    return isDefault(a) && !isDefault(b);
                });
#endif
#ifdef FLXXX3
        const bool flx4Routed = applyPreferredRouting(soundManager);
#else
        const bool flx4Routed = false;
#endif
        if (!flx4Routed && !outputDevices.isEmpty()) {
            for (const auto& pDevice : outputDevices) {
                if (pDevice->getNumOutputChannels() < 2) {
                    continue;
                }
                AudioOutput mainOut(AudioPathType::Main,
                        0,
                        mixxx::audio::ChannelCount::stereo(),
                        0);
                addOutput(pDevice->getDeviceId(), mainOut);
                defaultSampleRate = pDevice->getDefaultSampleRate();
                break;
            }
        }
    }
    if (flags & SoundManagerConfig::OTHER) {
        QList<mixxx::audio::SampleRate> sampleRates = soundManager->getSampleRates(m_api);
        if (sampleRates.contains(defaultSampleRate)) {
            m_sampleRate = defaultSampleRate;
        } else if (sampleRates.contains(kFallbackSampleRate)) {
            m_sampleRate = kFallbackSampleRate;
        } else if (!sampleRates.isEmpty()) {
            m_sampleRate = sampleRates.first();
        } else {
            qWarning() << "got empty sample rate list from SoundManager, this is a bug";
            m_sampleRate = kFallbackSampleRate;
        }
        m_audioBufferSizeIndex = kDefaultAudioBufferSizeIndex;
    }

    m_syncBuffers = kDefaultSyncBuffers;
    m_forceNetworkClock = false;
}

#ifdef FLXXX3
namespace {
// A supported controller (DDJ-FLX4, DDJ-FLX10) with Main and Headphones outputs.
const flxxx3::SupportedController* supportedWithFourOutputs(const SoundDevicePointer& pDevice) {
    // Device names on Android are "<product name>: <type>", see
    // PortAudioEnumerator::initialize(). On Windows they are like
    // "Line (2- DDJ-FLX4)" (WASAPI) or "ASIO DDJ-FLX4" (ASIO driver of the maker).
    if (pDevice->getNumOutputChannels() < 4) {
        return nullptr;
    }
    return flxxx3::findSupportedController(pDevice->getDeviceId().name);
}

bool isSupportedWithFourOutputs(const SoundDevicePointer& pDevice) {
    return supportedWithFourOutputs(pDevice) != nullptr;
}
} // namespace

bool SoundManagerConfig::applyPreferredRouting(SoundManager* soundManager) {
#ifdef __WINDOWS__
    // ASIO has the lowest latency but only exists if the maker's driver is
    // installed. WASAPI (shared mode) always works. WASAPI exclusive mode is not
    // possible: the FLX4 only accepts channel mask 0, PortAudio always sends a
    // speaker mask. WDM-KS does not open either.
    const QList<QString> apiList = soundManager->getHostAPIList();
    for (const QString& api : {kAPIAsio, kAPIWasapi}) {
        if (!apiList.contains(api)) {
            continue;
        }
        const QList<SoundDevicePointer> devices = soundManager->getDeviceList(api, true, false);
        if (std::any_of(devices.cbegin(), devices.cend(), isSupportedWithFourOutputs)) {
            m_api = api;
            break;
        }
    }
    // WASAPI shared mode adds about 12 ms to the buffer and is not faster with
    // buffers below 10 ms. The Mixxx default (20 ms) only adds latency there.
    if (m_api == kAPIWasapi &&
            m_audioBufferSizeIndex == kDefaultAudioBufferSizeIndex) {
        m_audioBufferSizeIndex = static_cast<unsigned int>(AudioBufferSizeIndex::Size10xms);
    }
#endif
    const QList<SoundDevicePointer> outputDevices =
            soundManager->getDeviceList(m_api, true, false);
    for (const auto& pDevice : outputDevices) {
        const flxxx3::SupportedController* pController = supportedWithFourOutputs(pDevice);
        if (!pController) {
            continue;
        }
        const SoundDeviceId deviceId = pDevice->getDeviceId();
        clearOutputs();
        addOutput(deviceId,
                AudioOutput(AudioPathType::Main, 0, mixxx::audio::ChannelCount::stereo(), 0));
        // The sound card runs at its one sample rate (DDJ-FLX4 48 kHz, DDJ-FLX10
        // 44.1 kHz): the own USB audio driver on Android, the maker's ASIO driver on
        // Windows (another rate: "Invalid sample rate").
        m_sampleRate = mixxx::audio::SampleRate(pController->sampleRate);
#ifdef __ANDROID__
        const bool stereoOnly = soundManager->androidStereoOnly();
#else
        const bool stereoOnly = false;
#endif
        if (!stereoOnly) {
            addOutput(deviceId,
                    AudioOutput(AudioPathType::Headphones,
                            2,
                            mixxx::audio::ChannelCount::stereo(),
                            0));
        }
        qInfo() << "FLXXX3: routed Main to channels 1-2 and Headphones to"
                << "channels 3-4 of" << deviceId.name << "via" << m_api;
        return true;
    }
    return false;
}
#endif

QSet<SoundDeviceId> SoundManagerConfig::getDevices() const {
    QSet<SoundDeviceId> devices;
    devices.reserve(m_outputs.size() + m_inputs.size());
    for (auto it = m_outputs.constBegin(); it != m_outputs.constEnd(); ++it) {
        devices.insert(it.key());
    }
    for (auto it = m_inputs.constBegin(); it != m_inputs.constEnd(); ++it) {
        devices.insert(it.key());
    }
    return devices;
}
