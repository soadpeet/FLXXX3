import "../" as Skin
import QtQuick 2.12
import QtQuick.Controls 2.12
import "." as DJ

// UTILITY > RECORDING (DJ mode): format and folder of the recordings.
// AI disclaimer: this file was written autonomously by an AI agent (Claude).
Item {
    id: root

    property string format: "WAV"
    // Empty = the default folder (Music/FLXXX3).
    property string folder: ""
    // Nothing can change while a recording runs.
    property bool recording: false

    signal formatSelected(string name)
    signal folderSelected(string path)

    function open() {
        popup.open();
    }

    Skin.FitPopup {
        // ESC closes it (keyboard focus while open).
        focus: true
        id: popup

        closePolicy: Popup.CloseOnEscape
        designHeight: 320
        designWidth: 560
        modal: true

        background: Rectangle {
            border.color: "#5a5a5a"
            color: "#141414"
        }

        Column {
            anchors.fill: parent
            spacing: 14

            Text {
                color: "#ffffff"
                font.bold: true
                font.pixelSize: 22
                text: "RECORDING"
            }
            Column {
                opacity: root.recording ? 0.5 : 1
                spacing: 4

                DJ.FieldLabel { font.pixelSize: 15; text: "FORMAT" }
                DJ.Segmented {
                    currentIndex: root.format === "MP3" ? 1 : 0
                    enabled: !root.recording
                    fontSize: 16
                    height: 46
                    labels: ["WAV", "MP3"]
                    width: 260

                    onActivated: index => root.formatSelected(index === 1 ? "MP3" : "WAV")
                }
            }
            Column {
                opacity: root.recording ? 0.5 : 1
                spacing: 6
                width: parent.width

                DJ.FieldLabel { font.pixelSize: 15; text: "FOLDER" }
                Text {
                    color: "#ffffff"
                    elide: Text.ElideMiddle
                    font.pixelSize: 16
                    text: root.folder !== "" ? root.folder : "Music/FLXXX3 (DEFAULT)"
                    width: parent.width
                }
                Row {
                    spacing: 10

                    Rectangle {
                        border.color: "#cfcfcf"
                        color: chooseTap.pressed ? "#3a3a3a" : "#2a2a2a"
                        height: 46
                        width: 190

                        Text {
                            anchors.centerIn: parent
                            color: "#ffffff"
                            font.bold: true
                            font.pixelSize: 16
                            text: "CHOOSE FOLDER"
                        }
                        TapHandler {
                            id: chooseTap

                            enabled: !root.recording
                            onTapped: folderPicker.openAt(root.folder)
                        }
                    }
                    Rectangle {
                        border.color: "#cfcfcf"
                        color: defaultTap.pressed ? "#3a3a3a" : "#2a2a2a"
                        height: 46
                        visible: root.folder !== ""
                        width: 130

                        Text {
                            anchors.centerIn: parent
                            color: "#ffffff"
                            font.bold: true
                            font.pixelSize: 16
                            text: "DEFAULT"
                        }
                        TapHandler {
                            id: defaultTap

                            enabled: !root.recording
                            onTapped: root.folderSelected("")
                        }
                    }
                }
            }
            Rectangle {
                border.color: "#5a5a5a"
                color: closeTap.pressed ? "#3a3a3a" : "#202020"
                height: 50
                width: 160

                Text {
                    anchors.centerIn: parent
                    color: "#ffffff"
                    font.pixelSize: 18
                    text: "CLOSE"
                }
                TapHandler {
                    id: closeTap

                    onTapped: popup.close()
                }
            }
        }
    }
    DJ.FolderPicker {
        id: folderPicker

        title: "Folder for the recordings"

        onChosen: path => root.folderSelected(path)
    }
}
