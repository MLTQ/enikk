import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: card

    required property var nodeData
    property bool selected: false
    property bool compact: false
    property real vramShareRatio: -1.0 // >= 0 when placed inside a VRAM-scaled GPU bay
    property real allocatedHeight: 0

    signal clicked(string nodeId)
    signal dragDelta(string nodeId, real dx, real dy)

    readonly property color roleColor: {
        switch (nodeData.role) {
        case "server": return theme.accent
        case "compute": return theme.cyan
        case "agent": return theme.green
        default: return theme.muted
        }
    }

    readonly property string statusBadge: nodeData.statusBadge || "IDLE"
    readonly property bool isHot: statusBadge === "GENERATING" || statusBadge === "TRAINING" || nodeData.activeTraffic
    readonly property bool isGpuScaled: vramShareRatio >= 0
    readonly property bool isTight: isGpuScaled && height < 72
    readonly property bool isSpacious: isGpuScaled && height >= 150

    width: 248
    implicitHeight: Math.max(contentCol.implicitHeight + 14, allocatedHeight)
    height: allocatedHeight > 0 ? allocatedHeight : implicitHeight
    clip: true
    radius: Math.min(8, Math.max(0, theme.radius))
    color: selected ? Qt.tint(theme.surfaceRaised, Qt.rgba(Qt.color(theme.accent).r, Qt.color(theme.accent).g, Qt.color(theme.accent).b, 0.14))
                    : (hoverHandler.hovered ? theme.surfaceRaised : theme.surface)
    border.width: selected ? 1.8 : (isHot ? 1.3 : 1.0)
    border.color: selected ? theme.accent : (isHot ? roleColor : theme.border)
    opacity: nodeData.alive ? 1.0 : 0.45

    HoverHandler { id: hoverHandler }

    // Subtle VRAM tint fill on spacious GPU-scaled cards so memory footprint reads immediately.
    Rectangle {
        visible: card.isGpuScaled
        anchors.fill: parent
        radius: card.radius
        color: roleColor
        opacity: selected ? 0.08 : (isHot ? 0.06 : 0.03)
    }

    // Left accent strip encodes role visually at a glance.
    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: card.isGpuScaled ? 4 : 3
        radius: Math.min(3, Math.max(0, theme.radius))
        color: roleColor
        opacity: isHot || selected ? 1.0 : 0.72
    }

    ColumnLayout {
        id: contentCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: card.isSpacious ? parent.bottom : undefined
        anchors.leftMargin: 12
        anchors.rightMargin: 10
        anchors.topMargin: card.isTight ? 6 : 8
        anchors.bottomMargin: card.isTight ? 6 : 8
        spacing: card.isTight ? 3 : 6

        // Row 1: Process title + inline metadata (when tight) + VRAM + status pill.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Rectangle {
                width: 7
                height: 7
                radius: 3.5
                color: isHot ? roleColor : theme.muted
                opacity: isHot ? 1.0 : 0.55
            }

            Text {
                Layout.fillWidth: true
                text: nodeData.name || nodeData.comm || ""
                color: theme.foreground
                font.pixelSize: card.isSpacious ? 15 : 13
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            Text {
                visible: card.isTight && !!nodeData.vramText
                text: nodeData.vramText || ""
                color: theme.foreground
                font.pixelSize: 11
                font.weight: Font.Medium
                font.family: "monospace"
            }

            Rectangle {
                implicitWidth: badgeText.implicitWidth + 10
                implicitHeight: 17
                radius: Math.min(4, Math.max(0, theme.radius))
                color: isHot ? Qt.rgba(roleColor.r, roleColor.g, roleColor.b, 0.22) : theme.background
                border.width: 1
                border.color: isHot ? roleColor : theme.border

                Text {
                    id: badgeText
                    anchors.centerIn: parent
                    text: statusBadge
                    color: isHot ? roleColor : theme.muted
                    font.pixelSize: 9
                    font.weight: Font.Bold
                }
            }
        }

        // Row 2: PID, ports, VRAM share percentage, and VRAM text.
        RowLayout {
            Layout.fillWidth: true
            spacing: 5

            Text {
                text: "PID " + nodeData.pid
                color: theme.muted
                font.pixelSize: 10
                font.family: "monospace"
            }

            Repeater {
                model: (nodeData.ports || []).slice(0, card.width < 320 ? 2 : 4)
                delegate: Rectangle {
                    required property var modelData
                    implicitWidth: portTxt.implicitWidth + 8
                    implicitHeight: 15
                    radius: Math.min(3, Math.max(0, theme.radius))
                    color: theme.background
                    border.width: 1
                    border.color: theme.border
                    Text {
                        id: portTxt
                        anchors.centerIn: parent
                        text: ":" + modelData
                        color: theme.cyan
                        font.pixelSize: 10
                        font.family: "monospace"
                    }
                }
            }

            Text {
                visible: card.isTight && nodeData.gpuIndex >= 0
                text: "SM " + (nodeData.smUtil || 0) + "%"
                color: (nodeData.smUtil || 0) > 15 ? roleColor : theme.muted
                font.pixelSize: 10
                font.family: "monospace"
            }

            Item { Layout.fillWidth: true }

            Text {
                visible: !!nodeData.throughputText
                text: nodeData.throughputText || ""
                color: theme.accent
                font.pixelSize: 10
                font.weight: Font.Medium
                font.family: "monospace"
            }

            Text {
                visible: card.isGpuScaled && card.vramShareRatio > 0.005 && card.width >= 260
                text: Math.round(card.vramShareRatio * 100) + "% VRAM"
                color: roleColor
                font.pixelSize: 10
                font.weight: Font.DemiBold
                font.family: "monospace"
            }

            Text {
                visible: !card.isTight && !!nodeData.vramText
                text: nodeData.vramText || ""
                color: theme.foreground
                font.pixelSize: card.isSpacious ? 13 : 11
                font.weight: Font.DemiBold
                font.family: "monospace"
            }
        }

        // Row 3: Detected models (Flow wraps neatly across wide GPU bays, single column on narrow cards).
        Flow {
            Layout.fillWidth: true
            spacing: 4
            visible: !card.isTight && nodeData.models && nodeData.models.length > 0

            Repeater {
                model: (nodeData.models || []).slice(0, card.isSpacious ? 6 : 3)
                delegate: Rectangle {
                    required property var modelData
                    implicitWidth: Math.min(card.width - 28, modelLbl.implicitWidth + 14)
                    implicitHeight: card.isSpacious ? 22 : 18
                    radius: Math.min(4, Math.max(0, theme.radius))
                    color: Qt.rgba(roleColor.r, roleColor.g, roleColor.b, 0.14)
                    border.width: 1
                    border.color: Qt.rgba(roleColor.r, roleColor.g, roleColor.b, 0.42)

                    Text {
                        id: modelLbl
                        anchors.fill: parent
                        anchors.leftMargin: 7
                        anchors.rightMargin: 7
                        text: modelData
                        color: theme.foreground
                        font.pixelSize: card.isSpacious ? 11 : 10
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        // Row 4: Sub-model status chips (expanded when spacious, summary when medium).
        ColumnLayout {
            Layout.fillWidth: true
            visible: !card.isTight && nodeData.subModels && nodeData.subModels.length > 0
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Text {
                    readonly property int loadedCount: {
                        var c = 0
                        var list = nodeData.subModels || []
                        for (var i = 0; i < list.length; ++i)
                            if (list[i].loaded) c++
                        return c
                    }
                    text: qsTr("%1/%2 sub-models loaded").arg(loadedCount).arg((nodeData.subModels || []).length)
                    color: theme.cyan
                    font.pixelSize: 10
                }
                Item { Layout.fillWidth: true }
                Text {
                    visible: !!nodeData.stageDetail
                    text: nodeData.stageDetail || ""
                    color: theme.muted
                    font.pixelSize: 10
                    elide: Text.ElideRight
                }
            }

            Flow {
                Layout.fillWidth: true
                visible: card.isSpacious
                spacing: 4
                Repeater {
                    model: nodeData.subModels || []
                    delegate: Rectangle {
                        required property var modelData
                        implicitWidth: smChipRow.implicitWidth + 12
                        implicitHeight: 20
                        radius: Math.min(3, Math.max(0, theme.radius))
                        color: theme.background
                        border.width: 1
                        border.color: modelData.loaded ? theme.green : theme.border
                        RowLayout {
                            id: smChipRow
                            anchors.centerIn: parent
                            spacing: 4
                            Rectangle { width: 5; height: 5; radius: 2.5; color: modelData.loaded ? theme.green : theme.muted }
                            Text {
                                text: modelData.name + (modelData.loaded && modelData.vramText ? (" · " + modelData.vramText) : "")
                                color: modelData.loaded ? theme.foreground : theme.muted
                                font.pixelSize: 10
                            }
                        }
                    }
                }
            }
        }

        // Push footer telemetry cleanly to the bottom on tall VRAM-scaled cards.
        Item {
            Layout.fillHeight: card.isSpacious
            visible: card.isSpacious
        }

        // Row 5: Live SM% bar footer for GPU-resident nodes only (throughput lives on Row 2 so agent card heights never shift).
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: !card.isTight && nodeData.gpuIndex >= 0

            Text {
                text: "SM " + (nodeData.smUtil || 0) + "%"
                color: (nodeData.smUtil || 0) > 15 ? roleColor : theme.muted
                font.pixelSize: 10
                font.family: "monospace"
            }

            Rectangle {
                Layout.fillWidth: true
                height: card.isSpacious ? 6 : 5
                radius: Math.min(2, Math.max(0, theme.radius))
                color: theme.background

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: parent.width * Math.min(1.0, Math.max(0.0, (nodeData.smUtil || 0) / 100.0))
                    radius: parent.radius
                    color: roleColor
                }
            }
        }
    }

    MouseArea {
        id: dragArea
        anchors.fill: parent
        preventStealing: true
        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.PointingHandCursor
        property real pressX: 0
        property real pressY: 0
        property bool moved: false

        onPressed: (mouse) => {
            pressX = mouse.x
            pressY = mouse.y
            moved = false
        }
        onPositionChanged: (mouse) => {
            if (!pressed) return
            var dx = mouse.x - pressX
            var dy = mouse.y - pressY
            if (!moved && (Math.abs(dx) > 4 || Math.abs(dy) > 4))
                moved = true
            if (moved)
                card.dragDelta(nodeData.id, dx, dy)
        }
        onReleased: {
            if (!moved)
                card.clicked(nodeData.id)
        }
    }
}
