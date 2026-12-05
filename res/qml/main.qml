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
    function setPlayerMode(on) {
        if (isMobile || on === root.desktopPlayer)
            return;
        root.desktopPlayer = on;
        root.updateVisibility();
    }

    color: Theme.backgroundColor
    // Android / iOS: no size here, the system lays the window over the whole screen and gives it
    // the new size when the screen turns (PLAYER mode is upright). A size set here kept the old
    // landscape size after the turn (only a part of the window was on the screen).
    menuBar: content.item ? content.item.menuBar : null
    // The FLXXX3 interface on the desktop needs room for two decks side by side.
    minimumHeight: isMobile ? 0 : (desktopPlayer ? 480 : (Mixxx.Product.ui ? 560 : 300))
    minimumWidth: isMobile ? 0 : (desktopPlayer ? 400 : (Mixxx.Product.ui ? 960 : 680))
    visible: true
    onWidthChanged: if (isMobile) console.info("FLXXX3 window size", width, "x", height, "screen", Screen.width, "x", Screen.height)
    onHeightChanged: if (isMobile) console.info("FLXXX3 window size", width, "x", height, "screen", Screen.width, "x", Screen.height)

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
        // FLXXX3 on the desktop: on the monitor chosen in ADVANCED SETTINGS > START (default
        // the second one; the last one there is when it is not connected).
        if (Mixxx.Product.ui) {
            const screens = Qt.application.screens;
            const wanted = parseInt(Mixxx.Config.androidSetting("adv_start_screen", "2")) || 2;
            const target = screens[Math.max(0, Math.min(wanted, screens.length) - 1)];
            if (target) {
                root.screen = target;
                if (root.desktopPlayer) {
                    // The music player: a normal, maximized window (taskbar and title stay).
                    root.visibility = Window.Maximized;
                    return;
                }
                root.x = target.virtualX;
                root.y = target.virtualY;
            }
        }
        // FLXXX3 starts full screen everywhere (desktop: F11 switches to a maximized window).
        root.visibility = Mixxx.Config.configStartInFullscreenKey || isMobile || Mixxx.Product.ui
                ? Window.FullScreen
                : Window.Windowed;
    }
    // FLXXX3 on the desktop: F11 switches between full screen and a maximized window.
    Shortcut {
        enabled: Mixxx.Product.ui && !root.isMobile
        sequence: "F11"
        onActivated: root.visibility = root.visibility === Window.FullScreen ? Window.Maximized : Window.FullScreen
    }

    Connections {
        target: Mixxx.Core
        function onReadyChanged() {
            root.updateVisibility();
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

        active: Mixxx.Core.ready
        asynchronous: true
        onStatusChanged: {
            if (status === Loader.Error) {
                console.error("Failed to load the Mixxx main window")
                Qt.quit()
            }
        }
        // FLXXX3 (Android and Windows) uses the single-view touch UI (res/qml/AndroidDJ).
        sourceComponent: Mixxx.Product.ui ? androidMainWindow : desktopMainWindow
        Component {
            id: desktopMainWindow

            MainWindow {
                applicationWindow: root
            }
        }
        Component {
            id: androidMainWindow

            AndroidDJ.MainWindow {
                applicationWindow: root
            }
        }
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
