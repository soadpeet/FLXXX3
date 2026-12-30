#pragma once

// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include <functional>

#include <QString>
#include <QStringList>

class QWindow;

/// FLXXX3: the services of the operating system that the product needs, behind one interface.
/// The product code (QML, library, status) is the same on every platform; only the
/// implementations differ: platformservices_android.cpp (JNI) and platformservices_desktop.cpp
/// (Windows, Linux).
namespace mixxx::platform {

/// Ids of the removable volumes (USB sticks), sorted. The id is the name of the volume as
/// the Rekordbox device list shows it (Android: the volume uuid, Windows: the drive "E:").
/// Safe to call from a worker thread.
QStringList removableVolumeIds();
/// Path where the files of a removable volume are reachable.
QString removableVolumePath(const QString& id);
/// Name of a removable volume as the system shows it (e.g. "BIGGO 2"), empty if unknown.
QString removableVolumeLabel(const QString& id);
/// Id of the removable volume a file lies on (also when the volume is gone), empty for files
/// on the device's own storage.
QString removableVolumeIdOfPath(const QString& filePath);
/// Path of a file inside its removable volume ("/Contents/x.mp3"), empty if the file is not on
/// a removable volume. The Rekordbox database stores the files this way.
QString removableVolumeRelativePath(const QString& filePath);

/// Ejects a removable volume. Result: 0 = ejected (safe to unplug), 1 = failed (files in
/// use or the system refused), 2 = the app cannot eject by itself: the storage settings of
/// the system were opened, where the stick is ejected (Android).
int ejectRemovableVolume(const QString& id);

/// Android: the monitor the app starts on next time (1 = device screen, 2 and up = other
/// screens). Elsewhere: nothing.
void setStartMonitor(int index);
/// Android: the screen the running app can move to: "monitor" (it is on the phone), "device" (it
/// is on an external monitor) or empty (there is only one). Elsewhere: empty.
QString otherScreen();
void moveToOtherScreen();
// PLAYER mode: upright on phones and tablets (Android), landscape again in DJ mode.
void setPortrait(bool portrait);

/// Android: the app goes to the background (BACK in the music player), it keeps running.
/// Elsewhere: nothing.
void moveToBackground();

/// Windows 11: the system blurs what is behind the window (acrylic) and shows it through the
/// transparent parts of the window (PLAYER mode). The window needs an alpha channel (main.qml).
/// Result: false where the system cannot do it (older Windows, other platforms).
bool setWindowBlur(QWindow* pWindow, bool on);

/// Android: the music player as a media app of the system (note in the status bar, small
/// player in the notifications, keeps the app alive in the background). updateMediaPlayer
/// starts it or shows the new state; stopMediaPlayer ends it. The buttons of the system player
/// come to the handler (on the GUI thread): "play", "pause", "toggle", "next", "previous",
/// "seek" (value = position in ms). Elsewhere: nothing.
void updateMediaPlayer(const QString& title,
        const QString& artist,
        qint64 durationMs,
        qint64 positionMs,
        bool playing);
void stopMediaPlayer();
void setMediaCommandHandler(std::function<void(const QString&, qint64)> handler);
/// Android: the handler is called (on the GUI thread) when Android Auto connects or leaves, the
/// sound then has to go somewhere else. Elsewhere: nothing.
void setSystemOutputHandler(std::function<void()> handler);
/// Android Auto: the entries of a list the car asked for ("browse" command of the handler
/// above, value = id), as JSON; a list changed ("" = all); SHUFFLE / REPEAT for its buttons.
/// Elsewhere: nothing.
void mediaBrowseReply(int id, const QString& json);
void mediaListsChanged(const QString& parentId);
void setMediaModes(bool shuffle, bool repeat);

/// Android, music player without a mixer: the volume keys go in smaller steps (FineVolume.java);
/// what the app plays quieter comes as the media command "volume".
void setFineVolume(bool on);

/// Root of the device's own storage, where own music folders live (the folder picker starts
/// here), and its name on the SOURCE screen.
QString internalStoragePath();
QString internalStorageName();

/// Copies of stick files in the track cache (Android only; empty elsewhere).
QStringList trackCacheBusyPaths(int recentMs);
int trackCachePendingCopies();

/// Brightness of the app's window: 0 - 1, or negative for the system brightness.
void setScreenBrightness(double value);
/// Keeps the screen on and hides the system bars while the app is in front.
void keepScreenOn();
/// Writes a line to the system log (Android logcat tag mixxx-qml), for debugging QML.
void log(const QString& text);
/// Writes a diagnostic line with a tag (e.g. "mixxx-rekordbox"): Android logcat with that
/// tag, the normal log (info) elsewhere.
void logDiagnostic(const char* tag, const QString& text);
/// Names of the MIDI inputs the system has right now, also for devices plugged in after
/// the start (PortMidi only knows the list of its start). Windows only; *pSupported is
/// false elsewhere.
QStringList midiInputNames(bool* pSupported);
/// Closes the app.
void quitApp();
/// Gives the log files (in the folder of the log) to the user: Android offers them with the
/// share menu (mail, messenger, cloud), the desktop opens the folder in the file manager.
void shareLogFiles(const QString& logFilePath);
/// Offers one file with the share menu of the system (mail, WhatsApp, ...). Where there is none:
/// the file manager with the file selected.
void shareFile(const QString& path, const QString& title);

} // namespace mixxx::platform
