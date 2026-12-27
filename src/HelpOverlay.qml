import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: overlay
    color: Qt.rgba(0, 0, 0, 0.72)

    signal dismissed()

    MouseArea {
        anchors.fill: parent
        onClicked: overlay.dismissed()
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(460, parent.width - 48)
        implicitHeight: col.implicitHeight + 32
        radius: Math.min(10, Math.max(0, theme.radius))
        color: theme.surface
        border.width: 1
        border.color: theme.accent

        MouseArea { anchors.fill: parent } // Consume clicks inside dialog.

        ColumnLayout {
            id: col
            anchors.fill: parent
            anchors.margins: 18
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Keyboard Shortcuts")
                    color: theme.foreground
                    font.pixelSize: 16
                    font.weight: Font.Bold
                }
                Text {
                    text: "Esc"
                    color: theme.muted
                    font.pixelSize: 11
                    font.family: "monospace"
                }
            }

            Repeater {
                model: [
                    { k: "Space", d: qsTr("Pause / resume live telemetry capture") },
                    { k: "R", d: qsTr("Force immediate refresh") },
                    { k: "Ctrl+1..4", d: qsTr("Switch GPU / Storage / RAM / All view") },
                    { k: "V", d: qsTr("Cycle through GPU, Storage, RAM, and All tabs") },
                    { k: "1 / 2", d: qsTr("Switch Inspector / Prompts & Responses tab") },
                    { k: "D", d: qsTr("Show / hide desktop & browser GPU processes") },
                    { k: "S", d: qsTr("Show / hide parent-child spawn edges") },
                    { k: "L", d: qsTr("Switch Agents bar between Left and Bottom") },
                    { k: "T", d: qsTr("Toggle bottom rolling timeline") },
                    { k: "I", d: qsTr("Toggle right inspector & prompts panel") },
                    { k: "F", d: qsTr("Reset dragged node positions & zoom") },
                    { k: "/", d: qsTr("Focus process / model / prompt search") },
                    { k: "?", d: qsTr("Toggle this shortcut sheet") },
                    { k: "Q", d: qsTr("Quit Enikk") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 12
                    Rectangle {
                        Layout.preferredWidth: 68
                        height: 22
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: theme.background
                        border.width: 1
                        border.color: theme.border
                        Text {
                            anchors.centerIn: parent
                            text: modelData.k
                            color: theme.accent
                            font.pixelSize: 11
                            font.family: "monospace"
                            font.weight: Font.Bold
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: modelData.d
                        color: theme.foreground
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
