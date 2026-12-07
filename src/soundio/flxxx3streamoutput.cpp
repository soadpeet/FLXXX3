#include "soundio/flxxx3streamoutput.h"

#include <QMutex>
#include <QMutexLocker>
#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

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
std::atomic<bool> s_controllerOutput{false};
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

// Takes the engine audio from the FIFO for the output device. The two devices run on
// different clocks (the controller and the device / virtual cable). Instead of dropping or
// repeating pieces, the feeder plays a tiny bit faster or slower (at most 0.3 %, inaudible) so
// that about kTargetMs stay waiting in the FIFO: 4-point Hermite interpolation with a ratio
// that follows the fill level slowly. Only if that cannot keep up (a hang, a new device) it
// falls back to silence (ran empty) or skips (too much waiting).
class Feeder {
  public:
    explicit Feeder(int sampleRate)
            : m_target(sampleRate * kTargetMs / 1000) {
        m_buf.reserve(1 << 15);
        reset();
    }

    void fill(float* pOut, int frames) {
        FIFO<CSAMPLE>* pFifo = fifo();
        const double level = pFifo->readAvailable() / 2 + (bufFrames() - m_pos);
        if (m_priming) {
            if (level < m_target) {
                std::fill(pOut, pOut + frames * 2, 0.0f);
                return;
            }
            m_priming = false;
        }
        if (level > 4.0 * m_target) {
            // Far too much waiting (e.g. after the device hung): back to the target at once.
            const int drop = static_cast<int>(level) - m_target;
            pFifo->flushReadData(std::min(drop * 2, pFifo->readAvailable()) & ~1);
            ++m_skips;
        }
        // Slow control of the speed: about 1 s time constant (blocks of ~10 ms).
        const double error = (level - m_target) / m_target;
        m_smooth += 0.01 * (error - m_smooth);
        m_ratio = 1.0 + std::clamp(m_smooth * 0.002, -0.003, 0.003);

        // Input frames needed for this block (plus the window of the interpolation).
        const int needed = static_cast<int>(m_pos + frames * m_ratio) + 3;
        const int missing = needed - bufFrames();
        if (missing > 0) {
            if (pFifo->readAvailable() < missing * 2) {
                // Ran empty: silence, then fill up again.
                std::fill(pOut, pOut + frames * 2, 0.0f);
                ++m_refills;
                reset();
                return;
            }
            const std::size_t old = m_buf.size();
            m_buf.resize(old + missing * 2);
            pFifo->read(m_buf.data() + old, missing * 2);
        }
        for (int i = 0; i < frames; ++i) {
            const int index = static_cast<int>(m_pos);
            const float t = static_cast<float>(m_pos - index);
            const float* p = m_buf.data() + (index - 1) * 2;
            for (int ch = 0; ch < 2; ++ch) {
                const float xm1 = p[ch];
                const float x0 = p[2 + ch];
                const float x1 = p[4 + ch];
                const float x2 = p[6 + ch];
                const float c1 = 0.5f * (x1 - xm1);
                const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
                const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
                pOut[i * 2 + ch] = ((c3 * t + c2) * t + c1) * t + x0;
            }
            m_pos += m_ratio;
        }
        // Keep one frame before the read position for the next window.
        const int consumed = static_cast<int>(m_pos) - 1;
        if (consumed > 0) {
            m_buf.erase(m_buf.begin(), m_buf.begin() + consumed * 2);
            m_pos -= consumed;
        }
    }

    double ratio() const {
        return m_ratio;
    }
    int refills() const {
        return m_refills;
    }
    int skips() const {
        return m_skips;
    }

  private:
    int bufFrames() const {
        return static_cast<int>(m_buf.size() / 2);
    }
    void reset() {
        // One silent frame before the first one (window of the interpolation).
        m_buf.assign(2, 0.0f);
        m_pos = 1.0;
        m_priming = true;
        m_smooth = 0.0;
        m_ratio = 1.0;
    }

    const int m_target; // frames
    std::vector<float> m_buf;
    double m_pos = 1.0;
    bool m_priming = true;
    double m_smooth = 0.0;
    double m_ratio = 1.0;
    int m_refills = 0;
    int m_skips = 0;
};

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
    Feeder feeder(sampleRate);
    ULONGLONG lastReport = GetTickCount64();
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
    while (!s_stop.load() && s_sampleRate.load() == sampleRate &&
            s_controllerOutput.load()) {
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
        feeder.fill(reinterpret_cast<float*>(pData), static_cast<int>(frames));
        pRender->ReleaseBuffer(frames, 0);
        // Once a minute in the log: how far the clocks differ, and any gaps.
        const ULONGLONG now = GetTickCount64();
        if (now - lastReport >= 60000) {
            lastReport = now;
            kLogger.warning() << "stream output: speed"
                              << QString::number((feeder.ratio() - 1.0) * 1e6, 'f', 0)
                              << "ppm, ran empty" << feeder.refills() << "x, skipped"
                              << feeder.skips() << "x";
        }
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
        if (!s_controllerOutput.load()) {
            setStatus(QStringLiteral("Waits for the controller"));
            Sleep(100);
            continue;
        }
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

void StreamOutput::saveDevice(UserSettingsPointer pConfig, const QString& device) {
    if (pConfig) {
        pConfig->setValue(kDeviceKey, device);
        pConfig->save();
    }
}

void StreamOutput::setDevice(UserSettingsPointer pConfig, const QString& device) {
    saveDevice(pConfig, device);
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

void StreamOutput::setControllerOutput(bool controller) {
    if (s_controllerOutput.exchange(controller) != controller) {
        kLogger.warning() << "stream output: main output on a controller:" << controller;
    }
}

QString StreamOutput::status() {
    QMutexLocker locker(&s_lock);
    return s_status;
}

} // namespace mixxx
