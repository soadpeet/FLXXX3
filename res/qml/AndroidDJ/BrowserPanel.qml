import "../" as Skin
import QtQuick 2.12

// The library of the DJ view (BROWSE screen). Its own file so that it is compiled only when
// it is needed (not in the PLAYER mode with the one library). root = MainWindow.qml.
Rectangle {
    property alias library: lib

    color: "#101010"

    // Blocks touches for the main window below (BEAT FX etc.).
    MouseArea {
        acceptedButtons: Qt.AllButtons
        anchors.fill: parent
        preventStealing: true
        onWheel: wheel => wheel.accepted = true
    }
    Skin.Library {
        id: lib

        anchors.fill: parent
        keyCamelot: root.keyCamelot
        matchKeyId: root.matchKeyId
        scrollEnabled: root.browserOpen
    }
}
