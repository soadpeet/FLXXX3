import "." as Skin
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls
import QtQuick.Window 2.12
import "Theme"
import "AndroidDJ" as AndroidDJ

ApplicationWindow {
    id: root

    // FLXXX3: name in the taskbar (empty = the application name, "Mixxx").
    title: Mixxx.Product.ui ? "FLXXX3" : ""

    readonly property bool isMobile: Qt.platform.os === "android" || Qt.platform.os === "ios"
    readonly property int designWidth: 1792
    readonly property int designHeight: 1008
    // Desktop: the music player (PLAYER mode) runs in a normal window, the DJ view full screen.
    // Set by the FLXXX3 main window (AndroidDJ/MainWindow.qml) when PLAYER mode changes. The
    // settings are not read here: this file is loaded before the settings exist.
    property bool desktopPlayer: false
    // PLAYER mode on the computer: how opaque the background of the player is (Utility >
    // Window). Below 1 the window is see-through there and Windows 11 blurs what is behind it
    // (acrylic); texts and buttons stay opaque. The DJ view is always opaque.
    property real playerOpacity: 1.0
    function setPlayerOpacity(value) {
        root.playerOpacity = Math.max(0, Math.min(1, value));
    }
    readonly property bool windowBlur: !isMobile && desktopPlayer && playerOpacity < 0.999
    onWindowBlurChanged: {
        Mixxx.DeviceStatus.setWindowBlur(root, root.windowBlur);
        // Once more when the window was drawn see-through for the first time.
        if (root.windowBlur)
            blurAgain.restart();
    }
    // The system lays its blurred backdrop for the size of the window: again after a change
    // of the size (the start size, the user dragging the frame, maximizing).
    Timer {
        id: blurAgain

        interval: 150
        onTriggered: {
            if (root.windowBlur)
                Mixxx.DeviceStatus.setWindowBlur(root, true);
        }
    }
    // Windows: the window gets an alpha channel from its start (a colour that is not quite
    // opaque, before the window exists), so the player can be see-through later.
    readonly property color baseColor: Qt.platform.os === "windows"
            ? Qt.rgba(Theme.backgroundColor.r, Theme.backgroundColor.g, Theme.backgroundColor.b, 0.995)
            : Theme.backgroundColor
    function setPlayerMode(on) {
        if (isMobile || on === root.desktopPlayer)
            return;
        root.desktopPlayer = on;
        root.updateVisibility();
    }

    color: windowBlur ? "transparent" : baseColor
    // Android / iOS: no size here, the system lays the window over the whole screen and gives it
    // the new size when the screen turns (PLAYER mode is upright). A size set here kept the old
    // landscape size after the turn (only a part of the window was on the screen).
    menuBar: content.item ? content.item.menuBar : null
    // The FLXXX3 interface on the desktop needs room for two decks side by side.
    minimumHeight: isMobile ? 0 : (desktopPlayer ? 480 : (Mixxx.Product.ui ? 560 : 300))
    minimumWidth: isMobile ? 0 : (desktopPlayer ? 400 : (Mixxx.Product.ui ? 960 : 680))
    visible: true
    onWidthChanged: {
        if (isMobile)
            console.info("FLXXX3 window size", width, "x", height, "screen", Screen.width, "x", Screen.height);
        if (root.windowBlur)
            blurAgain.restart();
    }
    onHeightChanged: {
        if (isMobile)
            console.info("FLXXX3 window size", width, "x", height, "screen", Screen.width, "x", Screen.height);
        if (root.windowBlur)
            blurAgain.restart();
    }

    // Computer, ADVANCED SETTINGS > WINDOW: the monitor chosen while the app runs (1 and up);
    // 0 = none yet, the one of START counts.
    property int chosenScreen: 0
    // UTILITY > DISPLAY > FULL SCREEN: the DJ mode covers the whole monitor (default). The
    // player and PREPARATION stay in a window. (Not read before the core is ready.)
    property bool djFullScreen: true
    function setDjFullScreen(on) {
        root.djFullScreen = on;
        Mixxx.Config.setAndroidSetting("dj_full_screen", on ? "1" : "0");
        if (!isMobile && !root.desktopPlayer)
            root.visibility = on ? Window.FullScreen : Window.Maximized;
    }
    // The window was shown full screen once (the start).
    property bool startShown: false
    Timer {
        id: startShownTimer

        interval: 5000
        onTriggered: root.startShown = true
    }
    // Leaving full screen, Windows may give the window its old size once more, and a monitor with
    // another scale factor changes it too: a window larger than its monitor is made to fit.
    Timer {
        id: fitTimer

        interval: 600
        onTriggered: {
            const area = Qt.application.screens.find(s => s.name === root.screen.name);
            if (!area || root.visibility !== Window.Windowed)
                return;
            if (root.width <= area.width * 0.95 && root.height <= area.height * 0.9)
                return;
            console.warn("FLXXX3 window: too large for the monitor,", root.width, "x", root.height, "on", area.width, "x", area.height);
            root.width = Math.min(root.width, Math.round(area.width * 0.8));
            root.height = Math.min(root.height, Math.round(area.height * 0.8));
            root.x = area.virtualX + Math.round((area.width - root.width) / 2);
            root.y = area.virtualY + Math.round((area.height - root.height) / 2);
        }
    }
    function moveToScreen(index) {
        const target = Qt.application.screens[index];
        if (isMobile || !target)
            return;
        root.chosenScreen = index + 1;
        const before = root.visibility;
        // A full screen window does not move: a small window first, it lies completely on the
        // other monitor and gets full screen there.
        root.visibility = Window.Windowed;
        root.screen = target;
        root.width = Math.max(root.minimumWidth, Math.round(target.width * 0.6));
        root.height = Math.max(root.minimumHeight, Math.round(target.height * 0.6));
        root.x = target.virtualX + 40;
        root.y = target.virtualY + 40;
        root.visibility = before === Window.FullScreen ? Window.FullScreen : Window.Maximized;
    }
    function updateVisibility() {
        if (!Mixxx.Core.ready) {
            return;
        }
        // FLXXX3 on Android: the activity is full screen from its start (MainActivity.onCreate).
        // Switching the window to full screen here, about 5 s after the start while Qt was
        // drawing, laid the Android window out again, which crashed the app now and then in the
        // system graphics (libgui / RenderThread), mostly at the first start after an installation.
        if (isMobile && Mixxx.Product.ui) {
            // ADVANCED SETTINGS > START > SCREEN: kept for the next start (LauncherActivity).
            Mixxx.DeviceStatus.setStartMonitor(parseInt(Mixxx.Config.androidSetting("adv_start_screen", "2")) || 2);
            return;
        }
        root.djFullScreen = Mixxx.Config.androidSetting("dj_full_screen", "1") === "1";
        // The main window tells the mode only after it was built: at the start the one it will
        // take without a controller (applyStartMode there; with one the DJ mode follows).
        const startMode = Mixxx.Config.androidSetting("start_mode_nomixer", "last");
        const inPlayer = root.desktopPlayer || (!content.item && (startMode === "last"
                ? Mixxx.Config.androidSetting("player_mode", "0") === "1" : startMode !== "dj"));
        // FLXXX3 on the desktop: on the monitor chosen in ADVANCED SETTINGS > START (default
        // the second one; the last one there is when it is not connected).
        if (Mixxx.Product.ui) {
            const screens = Qt.application.screens;
            const wanted = root.chosenScreen || parseInt(Mixxx.Config.androidSetting("adv_start_screen", "2")) || 2;
            const target = screens[Math.max(0, Math.min(wanted, screens.length) - 1)];
            if (target) {
                root.screen = target;
                // The start is always a maximized window (also the music player): a window placed in
                // the middle of the monitor lay at the right edge, almost outside, with a second
                // monitor at the laptop (2026-12-22). Switched to the player later: a window.
                if (root.desktopPlayer && root.startShown) {
                    // The music player: a normal window, smaller than the screen and in its
                    // middle (it can be maximized as usual).
                    // Measured on this monitor alone: desktopAvailableWidth/Height span all
                    // monitors together, so the window reached below the task bar of the small
                    // one and its lower edge could not be taken (2026-12-30).
                    const w = Math.min(1280, Math.round(target.width * 0.8));
                    const h = Math.min(800, Math.round(target.height * 0.8));
                    root.visibility = Window.Windowed;
                    root.width = w;
                    root.height = h;
                    root.x = target.virtualX + Math.max(0, Math.round((target.width - w) / 2));
                    root.y = target.virtualY + Math.max(0, Math.round((target.height - h) / 2));
                    fitTimer.restart();
                    return;
                }
                // (The mode of the last time comes only a little after the start.)
                if (!root.startShown)
                    startShownTimer.restart();
                console.warn("FLXXX3 window: monitor", screens.indexOf(target) + 1, "of", screens.length,
                        target.name, target.virtualX, target.virtualY, target.width, "x", target.height);
                // A maximized window on that monitor (first a small one that lies completely on it,
                // else Windows maximizes it on the monitor it overlaps most).
                if (!isMobile && !Mixxx.Config.configStartInFullscreenKey && (inPlayer || !root.djFullScreen)) {
                    root.visibility = Window.Windowed;
                    root.width = Math.max(root.minimumWidth, Math.min(root.width, Math.round(target.width * 0.8)));
                    root.height = Math.max(root.minimumHeight, Math.min(root.height, Math.round(target.height * 0.8)));
                    root.x = target.virtualX + 40;
                    root.y = target.virtualY + 40;
                    root.visibility = Window.Maximized;
                    return;
                }
                root.x = target.virtualX;
                root.y = target.virtualY;
            }
        }
        // The DJ mode: full screen (F11 and UTILITY > DISPLAY switch to a maximized window).
        root.visibility = Mixxx.Config.configStartInFullscreenKey || isMobile || Mixxx.Product.ui
                ? Window.FullScreen
                : Window.Windowed;
    }
    // FLXXX3 on the desktop: F11 switches between full screen and a maximized window.
    Shortcut {
        enabled: Mixxx.Product.ui && !root.isMobile
        sequence: "F11"
        onActivated: {
            const full = root.visibility !== Window.FullScreen;
            // In the DJ mode it is the switch in UTILITY > DISPLAY.
            if (Mixxx.Core.ready && !root.desktopPlayer)
                root.setDjFullScreen(full);
            else
                root.visibility = full ? Window.FullScreen : Window.Maximized;
        }
    }

    Connections {
        target: Mixxx.Core
        function onReadyChanged() {
            // Start time: when the core is ready, the window content is built (log).
            if (Mixxx.Core.ready)
                console.warn("FLXXX3 start: core ready");
            root.updateVisibility();
        }
    }

    // Android: Qt closes the window when nothing took the BACK key (e.g. no item has the focus
    // after a text field was closed). Handled like the key itself; QUIT does not come here.
    onClosing: close => {
        if (Qt.platform.os === "android" && content.item && content.item.backPressed) {
            close.accepted = false;
            content.item.backPressed();
        }
    }

    Component.onCompleted: {
        // Desktop: the start size of the window (on phones and tablets the system sets it).
        if (!isMobile) {
            root.width = designWidth;
            root.height = designHeight;
        }
        root.updateVisibility();
    }

    Loader {
        id: content

        anchors.fill: parent
        // A Loader is a focus scope: without the focus the BACK key of Android never reached
        // the main window, and Qt closed the app.
        focus: root.isMobile

        active: Mixxx.Core.ready
        // Built in one go: asynchronously Qt builds it in small slices per frame, which made the
        // start much slower (only the start screen is visible meanwhile anyway).
        asynchronous: false
        onStatusChanged: {
            if (status === Loader.Ready)
                console.warn("FLXXX3 start: main window built");
            if (status === Loader.Error) {
                console.error("Failed to load the Mixxx main window")
                Qt.quit()
            }
        }
        // FLXXX3 (Android and Windows) uses the single-view touch UI (res/qml/AndroidDJ).
        // Given as a file (not as a type in this file): otherwise both main windows with all
        // their parts were compiled before the start window could show.
        Component.onCompleted: setSource(Mixxx.Product.ui ? "AndroidDJ/MainWindow.qml" : "MainWindow.qml",
                                         { applicationWindow: root })
    }
    Rectangle {
        id: splash
        visible: opacity > 0
        color: Mixxx.Product.ui ? "#101014" : Theme.backgroundColor
        anchors.fill: parent

        property bool ready: false

        Component.onCompleted: {
            ready = true
        }

        states: [
            State {
                when: splash.ready && content.status != Loader.Ready

                PropertyChanges {
                    text.opacity: 1
                    logo.opacity: 1
                    logo.y: root.height / 2 - logo.height / 2
                }
            },
            State {
                when: content.status == Loader.Ready && content.active

                PropertyChanges {
                    splash.opacity: 0
                }
            }
        ]
        // FLXXX3: no logo here. The FLXXX3 main window shows its own start screen (in the
        // colours of the DJ view or of the music player); a logo here too gave two start
        // screens one after the other, the first one in the wrong colours and size.
        Row {
            anchors.centerIn: parent
            visible: false

            Text {
                color: "#ffffff"
                font.bold: true
                font.letterSpacing: 4
                font.pixelSize: Math.round(root.height * 0.14)
                text: "FL"
            }
            Text {
                color: "#27a8e0"
                font.bold: true
                font.letterSpacing: 4
                font.pixelSize: Math.round(root.height * 0.14)
                text: "XXX"
            }
            Text {
                color: "#ffffff"
                font.bold: true
                font.letterSpacing: 4
                font.pixelSize: Math.round(root.height * 0.14)
                text: "3"
            }
        }
        Image {
            id: logo
            visible: !Mixxx.Product.ui
            anchors.horizontalCenter: parent.horizontalCenter
            source: "qrc:/images/mixxx-icon-logo-symbolic.svg"
            // height: 64
            opacity: 0
            y: root.height / 2

            Behavior on opacity {
                NumberAnimation { duration: 1500; easing.type: Easing.InOutQuad }
            }

            Behavior on y {
                NumberAnimation { duration: 1500; easing.type: Easing.InOutQuad }
            }
        }
        Text {
            id: text
            visible: !Mixxx.Product.ui
            opacity: 0
            y: logo.y + logo.height*2
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.topMargin: 20
            font.pixelSize: 12
            color: Theme.lightGray3
            text: "DJ your way"
            Behavior on opacity {
                SequentialAnimation {
                    PauseAnimation { duration: 1000 }
                    NumberAnimation { duration: 500; easing.type: Easing.InOutQuad }
                }
            }
        }

        Behavior on opacity {
            NumberAnimation { duration: 500; easing.type: Easing.InOutQuad }
        }
    }
}
