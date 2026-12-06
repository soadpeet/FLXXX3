import "../" as Skin
import Mixxx 1.0 as Mixxx
import QtQuick 2.12
import QtQuick.Controls 2.12

// UTILITY > STREAM OUTPUT (Windows, DJ mode): choose the playback device that gets the set in
// addition to the main output, e.g. a virtual audio cable for streaming. OFF stops it.
Item {
    id: root

    readonly property bool opened: popup.opened

    function open() {
        Mixxx.StreamOutput.refreshDevices();
        popup.open();
    }

    Skin.FitPopup {
        // ESC closes it (keyboard focus while open).
        focus: true
        id: popup

        closePolicy: Popup.CloseOnEscape
        designHeight: 500
        designWidth: 720
        modal: true

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Column {
            anchors.fill: parent
            spacing: 10

            Text {
                color: "#ffffff"
                font.bold: true
                font.pixelSize: 22
                text: "Stream output"
            }
            Text {
                color: "#9a9a9a"
                font.pixelSize: 15
                text: "The set (as recorded) also goes to this device, e.g. a virtual audio cable.\nIn the streaming software choose the recording side of the cable as audio source."
                width: parent.width
                wrapMode: Text.Wrap
            }
            ListView {
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                flickDeceleration: 2500
                flickableDirection: Flickable.VerticalFlick
                height: 300
                maximumFlickVelocity: 6000
                model: [""].concat(Mixxx.StreamOutput.devices)
                width: parent.width

                ScrollBar.vertical: ScrollBar {
                    policy: ScrollBar.AsNeeded
                }
                delegate: Rectangle {
                    required property string modelData
                    readonly property bool chosen: modelData === Mixxx.StreamOutput.device

                    border.color: "#2a2a2a"
                    color: chosen ? "#1d3550" : "#141414"
                    height: 46
                    width: ListView.view.width

                    Text {
                        anchors {
                            left: parent.left
                            leftMargin: 12
                            right: parent.right
                            rightMargin: 12
                            verticalCenter: parent.verticalCenter
                        }
                        color: parent.modelData === "" ? "#9a9a9a" : "#ffffff"
                        elide: Text.ElideRight
                        font.bold: parent.chosen
                        font.pixelSize: 18
                        text: parent.modelData === "" ? "OFF" : parent.modelData
                    }
                    TapHandler {
                        onTapped: {
                            Mixxx.StreamOutput.device = parent.modelData;
                            popup.close();
                        }
                    }
                }
            }
            Rectangle {
                border.color: "#5a5a5a"
                color: "#202020"
                height: 50
                width: 160

                Text {
                    anchors.centerIn: parent
                    color: "#ffffff"
                    font.pixelSize: 18
                    text: "CANCEL"
                }
                TapHandler {
                    onTapped: popup.close()
                }
            }
        }
    }
}
