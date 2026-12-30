// AI disclaimer: this file was written autonomously by an AI agent (Claude).
// Desktop implementation of the platform services (Windows, Linux; see platformservices.h).

#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QUrl>
#include <QWindow>
#include <QHash>
#include <QMutex>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>

#include "platform/platformservices.h"
#ifdef Q_OS_WIN
#include "platform/windowsshare.h"
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#include <winioctl.h>
// WinMM (MIDI device list), after windows.h
#include <mmsystem.h>
#include <dwmapi.h>
#ifdef _MSC_VER
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")
#endif
#endif

namespace mixxx::platform {

namespace {
// id -> path of the volumes found by the last removableVolumeIds() (called from a worker).
QMutex s_mutex;
QHash<QString, QString> s_paths;

// A Rekordbox export (PIONEER folder) on a drive that is not the system drive counts as a
// stick too: USB hard disks report as fixed drives.
bool hasRekordboxExport(const QString& root) {
    return QDir(root + QStringLiteral("PIONEER")).exists() ||
            QDir(root + QStringLiteral("Contents")).exists();
}
} // namespace

QStringList removableVolumeIds() {
    QHash<QString, QString> found;
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
    for (const QStorageInfo& volume : volumes) {
        if (!volume.isValid() || !volume.isReady()) {
            continue;
        }
        QString root = volume.rootPath();
        if (!root.endsWith(QLatin1Char('/'))) {
            root += QLatin1Char('/');
        }
#ifdef Q_OS_WIN
        // "E:/" -> id "E:" (the name the Rekordbox device list uses on Windows).
        const UINT type = GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()));
        const bool systemDrive = root.startsWith(QDir::rootPath(), Qt::CaseInsensitive);
        if (type == DRIVE_REMOVABLE || (!systemDrive && hasRekordboxExport(root))) {
            QString id = root;
            id.chop(1);
            found.insert(id, root);
        }
#else
        // Linux: sticks are mounted below /media or /run/media.
        if (root.startsWith(QStringLiteral("/media/")) ||
                root.startsWith(QStringLiteral("/run/media/"))) {
            QString path = root;
            path.chop(1);
            found.insert(QDir(path).dirName(), root);
        }
#endif
    }
    QStringList ids = found.keys();
    ids.sort();
    const QMutexLocker locker(&s_mutex);
    s_paths = found;
    return ids;
}

void setPortrait(bool portrait) {
    // Desktop: the window keeps its shape.
    Q_UNUSED(portrait);
}

void moveToBackground() {
}

bool setWindowBlur(QWindow* pWindow, bool on) {
#ifdef Q_OS_WIN
    if (!pWindow) {
        return false;
    }
    const auto hwnd = reinterpret_cast<HWND>(pWindow->winId());
    // The frame of the system reaches over the whole window: its backdrop is drawn where the
    // window is transparent.
    MARGINS margins = on ? MARGINS{-1, -1, -1, -1} : MARGINS{0, 0, 0, 0};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    // Dark title bar and dark acrylic.
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    // DWMWA_SYSTEMBACKDROP_TYPE (Windows 11 22H2): 3 = acrylic, 1 = none.
    const DWORD type = on ? 3 : 1;
    const HRESULT result = DwmSetWindowAttribute(hwnd, 38, &type, sizeof(type));
    // The window still has its old picture from the start in the surface the system keeps
    // for it (below the transparent picture of Qt): black there, which the extended frame
    // shows as the backdrop. Without this an old picture stayed in the blur until the window
    // was made smaller than it.
    if (on) {
        if (HDC dc = GetDC(hwnd)) {
            RECT client;
            GetClientRect(hwnd, &client);
            FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            ReleaseDC(hwnd, dc);
        }
    }
    // The frame is laid out again: the backdrop shows at once, not only after the next
    // change of the window size.
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
            SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                    SWP_NOOWNERZORDER);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW | RDW_ALLCHILDREN);
    qWarning() << "FLXXX3 window blur" << on << (SUCCEEDED(result) ? "ok" : "not supported");
    return SUCCEEDED(result);
#else
    Q_UNUSED(pWindow);
    Q_UNUSED(on);
    return false;
#endif
}

void updateMediaPlayer(const QString& title,
        const QString& artist,
        qint64 durationMs,
        qint64 positionMs,
        bool playing) {
    Q_UNUSED(title);
    Q_UNUSED(artist);
    Q_UNUSED(durationMs);
    Q_UNUSED(positionMs);
    Q_UNUSED(playing);
}

void stopMediaPlayer() {
}

void setMediaCommandHandler(std::function<void(const QString&, qint64)> handler) {
    Q_UNUSED(handler);
}

void setSystemOutputHandler(std::function<void()> handler) {
    Q_UNUSED(handler);
}

void mediaBrowseReply(int id, const QString& json) {
    Q_UNUSED(id);
    Q_UNUSED(json);
}

void mediaListsChanged(const QString& parentId) {
    Q_UNUSED(parentId);
}

void setMediaModes(bool shuffle, bool repeat) {
    Q_UNUSED(shuffle);
    Q_UNUSED(repeat);
}

void setFineVolume(bool on) {
    Q_UNUSED(on);
}

void setStartMonitor(int index) {
    Q_UNUSED(index);
}

QString otherScreen() {
    return QString();
}

void moveToOtherScreen() {
}

int ejectRemovableVolume(const QString& id) {
#ifdef Q_OS_WIN
    // id "E:" -> the volume \\.\E: : lock (fails while files are open), dismount, allow
    // removal, eject.
    const QString device = QStringLiteral("\\\\.\\") + id;
    HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(device.utf16()),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        qWarning() << "FLXXX3: eject" << id << "cannot open the volume";
        return 1;
    }
    DWORD returned = 0;
    bool locked = false;
    for (int attempt = 0; attempt < 5 && !locked; ++attempt) {
        locked = DeviceIoControl(handle, FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &returned, nullptr);
        if (!locked) {
            Sleep(300);
        }
    }
    if (!locked) {
        qWarning() << "FLXXX3: eject" << id << "the volume is in use";
        CloseHandle(handle);
        return 1;
    }
    DeviceIoControl(handle, FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &returned, nullptr);
    PREVENT_MEDIA_REMOVAL allow = {FALSE};
    DeviceIoControl(handle, IOCTL_STORAGE_MEDIA_REMOVAL, &allow, sizeof(allow), nullptr, 0, &returned, nullptr);
    const bool ok = DeviceIoControl(handle, IOCTL_STORAGE_EJECT_MEDIA, nullptr, 0, nullptr, 0, &returned, nullptr);
    CloseHandle(handle);
    return ok ? 0 : 1;
#else
    Q_UNUSED(id);
    return 1;
#endif
}

QString removableVolumePath(const QString& id) {
    const QMutexLocker locker(&s_mutex);
    return s_paths.value(id, id + QLatin1Char('/'));
}

QString removableVolumeLabel(const QString& id) {
    return QStorageInfo(removableVolumePath(id)).name();
}

QString removableVolumeIdOfPath(const QString& filePath) {
#ifdef Q_OS_WIN
    // "E:/Contents/..." -> "E:" unless E: is the system drive or a fixed drive that is there
    // and holds no Rekordbox export (then it is the computer's own disk).
    if (filePath.size() < 3 || filePath.at(1) != QLatin1Char(':')) {
        return {};
    }
    const QString root = filePath.left(2) + QLatin1Char('/');
    if (root.compare(QDir::rootPath(), Qt::CaseInsensitive) == 0) {
        return {};
    }
    const UINT type = GetDriveTypeW(reinterpret_cast<LPCWSTR>(root.utf16()));
    if (type == DRIVE_FIXED && !hasRekordboxExport(root)) {
        return {};
    }
    return filePath.left(2);
#else
    for (const QString& base : {QStringLiteral("/run/media/"), QStringLiteral("/media/")}) {
        if (filePath.startsWith(base)) {
            // /media/<user>/<volume>/... or /media/<volume>/...
            const QStringList parts = filePath.mid(base.size()).split(QLatin1Char('/'));
            if (parts.size() > 2) {
                return parts.at(1);
            }
            if (parts.size() > 1) {
                return parts.at(0);
            }
        }
    }
    return {};
#endif
}

QString removableVolumeRelativePath(const QString& filePath) {
    const QString id = removableVolumeIdOfPath(filePath);
    if (id.isEmpty()) {
        return {};
    }
#ifdef Q_OS_WIN
    return filePath.mid(2); // "E:/Contents/..." -> "/Contents/..."
#else
    const int at = filePath.indexOf(QLatin1Char('/') + id + QLatin1Char('/'));
    return at < 0 ? QString() : filePath.mid(at + id.size() + 1);
#endif
}

QString internalStoragePath() {
    return QDir::homePath();
}

QString internalStorageName() {
    return QStringLiteral("PC");
}

QStringList trackCacheBusyPaths(int) {
    return {};
}

int trackCachePendingCopies() {
    return 0;
}

void setScreenBrightness(double) {
    // The brightness of a desktop screen belongs to the system.
}

void keepScreenOn() {
#ifdef Q_OS_WIN
    // The display stays on while the app runs (like FLAG_KEEP_SCREEN_ON on Android).
    SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
#endif
}

void log(const QString& text) {
    logDiagnostic("mixxx-qml", text);
}

void logDiagnostic(const char* tag, const QString& text) {
    qInfo().noquote() << QString::fromLatin1(tag) + QStringLiteral(":") << text;
}

void quitApp() {
    QCoreApplication::quit();
}

void shareLogFiles(const QString& logFilePath) {
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(logFilePath).absolutePath()));
}

void shareFile(const QString& path, const QString& title) {
#ifdef Q_OS_WIN
    const QString native = QDir::toNativeSeparators(path);
    const auto showInExplorer = [native]() {
        qWarning() << "FLXXX3 send log: no share window, the file is shown in the Explorer";
        QProcess explorer;
        explorer.setProgram(QStringLiteral("explorer.exe"));
        explorer.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(native));
        explorer.startDetached();
    };
    const QWindow* pWindow = QGuiApplication::focusWindow();
    if (!pWindow ||
            !showShareWindow(reinterpret_cast<void*>(pWindow->winId()),
                    reinterpret_cast<const wchar_t*>(native.utf16()),
                    reinterpret_cast<const wchar_t*>(title.utf16()))) {
        showInExplorer();
        return;
    }
    QTimer::singleShot(2000, qApp, [showInExplorer]() {
        if (shareWindowAsked()) {
            qWarning() << "FLXXX3 send log: share window opened";
        } else {
            showInExplorer();
        }
    });
#else
    Q_UNUSED(title);
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

QStringList midiInputNames(bool* pSupported) {
    QStringList names;
#ifdef Q_OS_WIN
    if (pSupported) {
        *pSupported = true;
    }
    // WinMM asks the system each time (PortMidi caches the list of its start).
    const UINT count = midiInGetNumDevs();
    for (UINT i = 0; i < count; ++i) {
        MIDIINCAPSW caps{};
        if (midiInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            names << QString::fromWCharArray(caps.szPname);
        }
    }
#else
    if (pSupported) {
        *pSupported = false;
    }
#endif
    return names;
}

} // namespace mixxx::platform
