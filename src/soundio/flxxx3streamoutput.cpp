#include "soundio/flxxx3streamoutput.h"

#include <QMutex>
#include <QMutexLocker>
#include <algorithm>
#include <atomic>
#include <thread>

#include "util/fifo.h"
#include "util/logger.h"

// Windows headers after the others (min/max macros).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// GUIDs and property keys are defined in this file.
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace mixxx {

namespace {

const Logger kLogger("StreamOutput");
const ConfigKey kDeviceKey(QStringLiteral("[FLXXX3]"), QStringLiteral("stream_output_device"));

// About 1.5 s of stereo at 44.1 kHz (power of two for the ring buffer).
constexpr int kFifoSamples = 1 << 17;
// What the output keeps ahead from the FIFO.
constexpr int kTargetMs = 50;

FIFO<CSAMPLE>* fifo() {
    // Never freed: the engine may still write after the output stopped.
    static FIFO<CSAMPLE>* s_pFifo = new FIFO<CSAMPLE>(kFifoSamples);
    return s_pFifo;
}

std::atomic<bool> s_active{false};
std::atomic<bool> s_stop{false};
std::atomic<int> s_sampleRate{0};
std::thread s_thread;
QMutex s_lock; // s_thread start / stop and s_status
QString s_status;

void setStatus(const QString& status) {
    QMutexLocker locker(&s_lock);
    if (s_status != status) {
        s_status = status;
        kLogger.warning() << "stream output:" << (status.isEmpty() ? QStringLiteral("off") : status);
    }
}

QString friendlyName(IMMDevice* pDevice) {
    ComPtr<IPropertyStore> pProps;
    if (FAILED(pDevice->OpenPropertyStore(STGM_READ, &pProps))) {
        return QString();
    }
    PROPVARIANT value;
    PropVariantInit(&value);
    QString name;
    if (SUCCEEDED(pProps->GetValue(PKEY_Device_FriendlyName, &value)) &&
            value.vt == VT_LPWSTR) {
        name = QString::fromWCharArray(value.pwszVal);
    }
    PropVariantClear(&value);
    return name;
}

// Calls `f(IMMDevice*, name)` for every active playback device until it returns true.
template<typename F>
void forEachDevice(F f) {
    ComPtr<IMMDeviceEnumerator> pEnum;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),
                nullptr,
                CLSCTX_ALL,
                IID_PPV_ARGS(&pEnum)))) {
        return;
    }
    ComPtr<IMMDeviceCollection> pDevices;
    if (FAILED(pEnum->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &pDevices))) {
        return;
    }
    UINT count = 0;
    pDevices->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> pDevice;
        if (SUCCEEDED(pDevices->Item(i, &pDevice)) && f(pDevice.Get(), friendlyName(pDevice.Get()))) {
            return;
        }
    }
}

// Fills `frames` stereo frames from the FIFO. `priming`: wait until enough is there.
void fill(float* pOut, int frames, int sampleRate, bool* pPriming) {
    FIFO<CSAMPLE>* pFifo = fifo();
    const int need = frames * 2;
    const int target = (sampleRate * kTargetMs / 1000) * 2;
    const int available = pFifo->readAvailable();
    if (*pPriming) {
        if (available < target) {
            std::fill(pOut, pOut + need, 0.0f);
            return;
        }
        *pPriming = false;
    }
    const int got = pFifo->read(pOut, std::min(available, need));
    if (got < need) {
        // Ran empty (the output clock is faster): silence, then prime again.
        std::fill(pOut + got, pOut + need, 0.0f);
        *pPriming = true;
        return;
    }
    // Too much waiting (the engine clock is faster): drop down to the target.
    const int left = pFifo->readAvailable();
    if (left > target * 3) {
        pFifo->flushReadData((left - target) & ~1);
    }
}

// Plays until stop, a new sample rate or an error (then false and `pError`).
bool play(const QString& deviceName, int sampleRate, QString* pError) {
    ComPtr<IMMDevice> pDevice;
    forEachDevice([&](IMMDevice* pDev, const QString& name) {
        if (name == deviceName) {
            pDevice = pDev;
            return true;
        }
        return false;
    });
    if (!pDevice) {
        *pError = QStringLiteral("Device not found: ") + deviceName;
        return false;
    }
    ComPtr<IAudioClient> pClient;
    if (FAILED(pDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &pClient))) {
        *pError = QStringLiteral("Device cannot be opened");
        return false;
    }
    WAVEFORMATEXTENSIBLE format{};
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = 2;
    format.Format.nSamplesPerSec = static_cast<DWORD>(sampleRate);
    format.Format.wBitsPerSample = 32;
    format.Format.nBlockAlign = 8;
    format.Format.nAvgBytesPerSec = static_cast<DWORD>(sampleRate) * 8;
    format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    format.Samples.wValidBitsPerSample = 32;
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    // Windows converts sample rate and format to what the device uses.
    const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    HRESULT hr = pClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
            flags,
            400000, // 40 ms in 100 ns units
            0,
            &format.Format,
            nullptr);
    if (FAILED(hr)) {
        *pError = QStringLiteral("Device does not accept the format (0x%1)")
                          .arg(static_cast<quint32>(hr), 8, 16, QChar('0'));
        return false;
    }
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    UINT32 bufferFrames = 0;
    ComPtr<IAudioRenderClient> pRender;
    if (!event || FAILED(pClient->SetEventHandle(event)) ||
            FAILED(pClient->GetBufferSize(&bufferFrames)) ||
            FAILED(pClient->GetService(IID_PPV_ARGS(&pRender)))) {
        if (event) {
            CloseHandle(event);
        }
        *pError = QStringLiteral("Device cannot be started");
        return false;
    }
    fifo()->flushReadData(fifo()->readAvailable() & ~1);
    bool priming = true;
    BYTE* pData = nullptr;
    if (SUCCEEDED(pRender->GetBuffer(bufferFrames, &pData))) {
        pRender->ReleaseBuffer(bufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
    }
    if (FAILED(pClient->Start())) {
        CloseHandle(event);
        *pError = QStringLiteral("Device cannot be started");
        return false;
    }
    setStatus(QStringLiteral("running"));
    bool ok = true;
    while (!s_stop.load() && s_sampleRate.load() == sampleRate) {
        WaitForSingleObject(event, 200);
        UINT32 padding = 0;
        hr = pClient->GetCurrentPadding(&padding);
        if (FAILED(hr)) {
            ok = false;
            break;
        }
        const UINT32 frames = bufferFrames - padding;
        if (frames == 0) {
            continue;
        }
        hr = pRender->GetBuffer(frames, &pData);
        if (FAILED(hr)) {
            ok = false;
            break;
        }
        fill(reinterpret_cast<float*>(pData), static_cast<int>(frames), sampleRate, &priming);
        pRender->ReleaseBuffer(frames, 0);
    }
    pClient->Stop();
    CloseHandle(event);
    if (!ok) {
        *pError = hr == AUDCLNT_E_DEVICE_INVALIDATED
                ? QStringLiteral("Device was removed")
                : QStringLiteral("Device error (0x%1)")
                          .arg(static_cast<quint32>(hr), 8, 16, QChar('0'));
    }
    return ok;
}

void run(QString deviceName) {
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    while (!s_stop.load()) {
        const int sampleRate = s_sampleRate.load();
        if (sampleRate <= 0) {
            Sleep(100);
            continue;
        }
        QString error;
        if (!play(deviceName, sampleRate, &error)) {
            setStatus(error);
            // Try again in a moment (device plugged in again, ...).
            for (int i = 0; i < 20 && !s_stop.load(); ++i) {
                Sleep(100);
            }
        }
    }
    if (SUCCEEDED(hrInit)) {
        CoUninitialize();
    }
}

} // namespace

void StreamOutput::write(const CSAMPLE* pBuffer, int samples, int sampleRate) {
    if (!s_active.load(std::memory_order_relaxed)) {
        return;
    }
    if (s_sampleRate.load(std::memory_order_relaxed) != sampleRate) {
        s_sampleRate.store(sampleRate);
    }
    FIFO<CSAMPLE>* pFifo = fifo();
    // Whole buffers only, so left and right stay in place.
    if (pFifo->writeAvailable() >= samples) {
        pFifo->write(pBuffer, samples);
    }
}

QStringList StreamOutput::devices() {
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    QStringList names;
    forEachDevice([&](IMMDevice*, const QString& name) {
        if (!name.isEmpty()) {
            names.append(name);
        }
        return false;
    });
    if (SUCCEEDED(hrInit)) {
        CoUninitialize();
    }
    names.sort(Qt::CaseInsensitive);
    return names;
}

QString StreamOutput::configuredDevice(UserSettingsPointer pConfig) {
    return pConfig ? pConfig->getValueString(kDeviceKey) : QString();
}

void StreamOutput::setDevice(UserSettingsPointer pConfig, const QString& device) {
    if (pConfig) {
        pConfig->setValue(kDeviceKey, device);
        pConfig->save();
    }
    stop();
    if (device.isEmpty()) {
        return;
    }
    QMutexLocker locker(&s_lock);
    s_stop.store(false);
    s_active.store(true);
    s_status = QStringLiteral("starting");
    s_thread = std::thread(run, device);
}

void StreamOutput::startFromConfig(UserSettingsPointer pConfig) {
    const QString device = configuredDevice(pConfig);
    if (!device.isEmpty()) {
        setDevice(nullptr, device);
    }
}

void StreamOutput::stop() {
    std::thread thread;
    {
        QMutexLocker locker(&s_lock);
        s_active.store(false);
        s_stop.store(true);
        thread = std::move(s_thread);
    }
    if (thread.joinable()) {
        thread.join();
    }
    setStatus(QString());
}

QString StreamOutput::status() {
    QMutexLocker locker(&s_lock);
    return s_status;
}

} // namespace mixxx
