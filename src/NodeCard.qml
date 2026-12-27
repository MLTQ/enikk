import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Enikk 1.0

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
    // Contrasting color for secondary Mem BW% dashed trace so curves stay distinct.
    readonly property color secondaryGraphColor: (nodeData.role === "compute") ? theme.accent : theme.cyan

    readonly property string statusBadge: nodeData.statusBadge || "IDLE"
    readonly property bool isHot: statusBadge === "GENERATING" || statusBadge === "TRAINING" || !!nodeData.activeTraffic
    readonly property bool isGpuNode: (nodeData.gpuIndex !== undefined) && (nodeData.gpuIndex >= 0)
    readonly property bool isGpuScaled: vramShareRatio >= 0

    // Adaptive density tiers so cards fit any screen size with zero clipping or scrolling.
    readonly property bool hasAnyModels: !!(nodeData.models && nodeData.models.length > 0)
    readonly property bool hasAnySubModels: !!(nodeData.subModels && nodeData.subModels.length > 0)
    readonly property bool isUltraCompact: height < 38
    readonly property bool isCompactCard: !isUltraCompact && height < 72
    readonly property bool isSpaciousGpu: isGpuNode && height >= ((hasAnyModels || hasAnySubModels) ? 142 : 114)
    readonly property bool isMediumGpu: isGpuNode && !isUltraCompact && height >= 72 && !isSpaciousGpu
    readonly property bool isTight: isUltraCompact || isCompactCard
    readonly property bool isSpacious: isSpaciousGpu

    readonly property var primarySeriesData: isGpuNode ? (nodeData.smHistory || []) : (nodeData.cpuHistory || [])
    readonly property var secondarySeriesData: isGpuNode ? (nodeData.memUtilHistory || []) : []

    readonly property int maxVisibleModels: {
        if (isUltraCompact) return 0
        if (!isGpuNode) {
            if (height >= 64) return width >= 240 ? 2 : 1
            return 0
        }
        if (isCompactCard) return 0
        if (height >= 210) return width >= 300 ? 6 : 3
        if (height >= 150) return width >= 300 ? 4 : 2
        if (height >= 96) return width >= 280 ? 2 : 1
        return 0
    }
    readonly property bool showModels: maxVisibleModels > 0 && hasAnyModels
    readonly property bool showSubModels: height >= 112 && hasAnySubModels
    readonly property bool showSubModelChips: height >= 186 && showSubModels
    readonly property bool fillCardHeight: isMediumGpu || isSpaciousGpu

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

    // Subtle VRAM tint fill on GPU-scaled cards so memory footprint reads immediately.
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

    // Ultra-compact single-row layout when tightly packed on small screens (< 38px tall).
    RowLayout {
        id: ultraRow
        visible: card.isUltraCompact
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 9
        anchors.rightMargin: 7
        spacing: 5

        Rectangle {
            width: 6
            height: 6
            radius: 3
            color: isHot ? roleColor : theme.muted
            opacity: isHot ? 1.0 : 0.55
        }

        Text {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: nodeData.name || nodeData.comm || ""
            color: theme.foreground
            font.pixelSize: 11
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }

        Rectangle {
            visible: card.width >= 158 && !!(nodeData.ports && nodeData.ports.length > 0)
            implicitWidth: uPortTxt.implicitWidth + 6
            implicitHeight: 14
            radius: Math.min(3, Math.max(0, theme.radius))
            color: theme.background
            border.width: 1
            border.color: theme.border
            Text {
                id: uPortTxt
                anchors.centerIn: parent
                text: (nodeData.ports && nodeData.ports.length > 0) ? (":" + nodeData.ports[0]) : ""
                color: theme.cyan
                font.pixelSize: 9
                font.family: "monospace"
            }
        }

        UsageGraph {
            visible: card.isUltraCompact && card.width >= 175
            Layout.preferredWidth: 42
            Layout.preferredHeight: 14
            detailed: false
            primarySeries: card.primarySeriesData
            secondarySeries: card.secondarySeriesData
            primaryColor: card.roleColor
            secondaryColor: card.secondaryGraphColor
            gridColor: theme.border
            mutedColor: theme.muted
            foregroundColor: theme.foreground
            backgroundColor: theme.background
        }

        Text {
            visible: card.width >= 135 && (!!nodeData.vramText || !!nodeData.throughputText)
            text: nodeData.vramText ? nodeData.vramText : (nodeData.throughputText || "")
            color: nodeData.vramText ? theme.foreground : theme.accent
            font.pixelSize: 10
            font.weight: Font.Medium
            font.family: "monospace"
        }

        Rectangle {
            implicitWidth: uBadgeTxt.implicitWidth + 8
            implicitHeight: 15
            radius: Math.min(3, Math.max(0, theme.radius))
            color: isHot ? Qt.rgba(roleColor.r, roleColor.g, roleColor.b, 0.22) : theme.background
            border.width: 1
            border.color: isHot ? roleColor : theme.border
            Text {
                id: uBadgeTxt
                anchors.centerIn: parent
                text: statusBadge
                color: isHot ? roleColor : theme.muted
                font.pixelSize: 8
                font.weight: Font.Bold
            }
        }
    }

    // Standard / Medium / Spacious card layout (>= 38px tall).
    ColumnLayout {
        id: contentCol
        visible: !card.isUltraCompact
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: (card.isCompactCard && !card.showModels && !card.showSubModels) ? undefined : parent.top
        anchors.bottom: card.fillCardHeight ? parent.bottom : undefined
        anchors.verticalCenter: (card.isCompactCard && !card.showModels && !card.showSubModels) ? parent.verticalCenter : undefined
        anchors.leftMargin: card.isCompactCard ? 10 : 12
        anchors.rightMargin: card.isCompactCard ? 8 : 10
        anchors.topMargin: card.isCompactCard ? 5 : 8
        anchors.bottomMargin: card.isCompactCard ? 5 : 8
        spacing: card.isCompactCard ? 3 : 6

        // Row 1: Process title + inline VRAM (when compact GPU) + status pill.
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
                Layout.minimumWidth: 0
                text: nodeData.name || nodeData.comm || ""
                color: theme.foreground
                font.pixelSize: card.isSpaciousGpu ? 15 : (card.isCompactCard ? 12 : 13)
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            Text {
                visible: card.isCompactCard && card.width >= 185 && !!nodeData.vramText
                text: nodeData.vramText || ""
                color: theme.foreground
                font.pixelSize: 11
                font.weight: Font.Medium
                font.family: "monospace"
            }

            Rectangle {
                visible: (nodeData.multiGpuCount || 0) > 1 && card.width >= 165
                implicitWidth: mgTxt.implicitWidth + 8
                implicitHeight: card.isCompactCard ? 16 : 17
                radius: Math.min(4, Math.max(0, theme.radius))
                color: Qt.rgba(Qt.color(theme.cyan).r, Qt.color(theme.cyan).g, Qt.color(theme.cyan).b, 0.16)
                border.width: 1
                border.color: Qt.rgba(Qt.color(theme.cyan).r, Qt.color(theme.cyan).g, Qt.color(theme.cyan).b, 0.65)
                Text {
                    id: mgTxt
                    anchors.centerIn: parent
                    text: (nodeData.multiGpuCount || 2) + "×GPU"
                    color: theme.cyan
                    font.pixelSize: 9
                    font.weight: Font.Bold
                    font.family: "monospace"
                }
            }

            Rectangle {
                implicitWidth: badgeText.implicitWidth + 10
                implicitHeight: card.isCompactCard ? 16 : 17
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

        // Row 2: PID, ports, inline sparkline (on compact GPU or CPU/Agent cards), rate, and VRAM.
        RowLayout {
            Layout.fillWidth: true
            spacing: card.width < 205 ? 4 : 5

            Text {
                text: (card.width < 205 ? "#" : "PID ") + nodeData.pid
                color: theme.muted
                font.pixelSize: 10
                font.family: "monospace"
            }

            Repeater {
                model: (nodeData.ports || []).slice(0, card.width < 220 ? 1 : (card.width < 320 ? 2 : 4))
                delegate: Rectangle {
                    required property var modelData
                    implicitWidth: portTxt.implicitWidth + 7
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

            // Tight GPU cards show inline SM% readout + live sparkline right on Row 2.
            Text {
                visible: card.isCompactCard && card.isGpuNode
                text: "SM " + (nodeData.smUtil || 0) + "%"
                color: (nodeData.smUtil || 0) > 15 ? roleColor : theme.muted
                font.pixelSize: 10
                font.family: "monospace"
            }

            UsageGraph {
                visible: card.isCompactCard && card.isGpuNode && card.width >= 180
                Layout.fillWidth: true
                Layout.minimumWidth: 32
                Layout.preferredHeight: 16
                detailed: false
                primarySeries: card.primarySeriesData
                secondarySeries: card.secondarySeriesData
                primaryColor: card.roleColor
                secondaryColor: card.secondaryGraphColor
                gridColor: theme.border
                mutedColor: theme.muted
                foregroundColor: theme.foreground
                backgroundColor: theme.background
            }

            Item {
                visible: !(card.isCompactCard && card.isGpuNode && card.width >= 180)
                Layout.fillWidth: true
            }

            // CPU/Agent cards embed a live CPU% waveform sparkline in Row 2 without changing card height.
            UsageGraph {
                visible: !card.isGpuNode && !card.isUltraCompact && card.width >= 150
                Layout.preferredWidth: card.width >= 240 ? 56 : 38
                Layout.preferredHeight: 15
                detailed: false
                primarySeries: card.primarySeriesData
                secondarySeries: []
                primaryColor: card.roleColor
                secondaryColor: card.secondaryGraphColor
                gridColor: theme.border
                mutedColor: theme.muted
                foregroundColor: theme.foreground
                backgroundColor: theme.background
            }

            Text {
                visible: !card.isGpuNode && !nodeData.throughputText && (nodeData.cpuPercent || 0) >= 2 && card.width >= 205
                text: Math.round(nodeData.cpuPercent || 0) + "%"
                color: (nodeData.cpuPercent || 0) >= 20 ? roleColor : theme.muted
                font.pixelSize: 10
                font.family: "monospace"
            }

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
                visible: (!card.isCompactCard || card.width < 185) && !!nodeData.vramText
                text: nodeData.vramText || ""
                color: theme.foreground
                font.pixelSize: card.isSpaciousGpu ? 13 : (card.width < 205 ? 10 : 11)
                font.weight: Font.DemiBold
                font.family: "monospace"
            }
        }

        // Row 3: Detected models (capped so embedded usage charts always keep room).
        Flow {
            Layout.fillWidth: true
            spacing: 4
            visible: card.showModels

            Repeater {
                model: (nodeData.models || []).slice(0, card.maxVisibleModels)
                delegate: Rectangle {
                    required property var modelData
                    implicitWidth: Math.min(card.width - 28, modelLbl.implicitWidth + 14)
                    implicitHeight: card.isSpaciousGpu ? 21 : 18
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
                        font.pixelSize: card.isSpaciousGpu ? 11 : 10
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }

            Rectangle {
                readonly property int extraCount: Math.max(0, (nodeData.models || []).length - card.maxVisibleModels)
                visible: extraCount > 0
                implicitWidth: extraLbl.implicitWidth + 10
                implicitHeight: card.isSpaciousGpu ? 21 : 18
                radius: Math.min(4, Math.max(0, theme.radius))
                color: theme.background
                border.width: 1
                border.color: theme.border
                Text {
                    id: extraLbl
                    anchors.centerIn: parent
                    text: "+" + parent.extraCount
                    color: theme.muted
                    font.pixelSize: 10
                    font.family: "monospace"
                }
            }
        }

        // Row 4: Sub-model status chips (expanded when tall, summary when medium).
        ColumnLayout {
            Layout.fillWidth: true
            visible: card.showSubModels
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
                visible: card.showSubModelChips
                spacing: 4
                Repeater {
                    model: nodeData.subModels || []
                    delegate: Rectangle {
                        required property var modelData
                        implicitWidth: smChipRow.implicitWidth + 12
                        implicitHeight: 19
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

        // Row 5a: Medium GPU cards (72–125px) embed a compact horizontal telemetry strip + sparkline.
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: card.isMediumGpu
            Layout.minimumHeight: 20
            spacing: 8
            visible: card.isMediumGpu

            ColumnLayout {
                spacing: 0
                Text {
                    text: "SM " + (nodeData.smUtil || 0) + "%"
                    color: (nodeData.smUtil || 0) > 15 ? roleColor : theme.muted
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                    font.family: "monospace"
                }
                Text {
                    visible: card.height >= 88
                    text: "MEM " + (nodeData.gpuMemUtil || 0) + "%"
                    color: (nodeData.gpuMemUtil || 0) > 15 ? card.secondaryGraphColor : theme.muted
                    font.pixelSize: 9
                    font.family: "monospace"
                }
            }

            UsageGraph {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 18
                detailed: false
                primarySeries: card.primarySeriesData
                secondarySeries: card.secondarySeriesData
                primaryColor: card.roleColor
                secondaryColor: card.secondaryGraphColor
                gridColor: theme.border
                mutedColor: theme.muted
                foregroundColor: theme.foreground
                backgroundColor: theme.background
            }
        }

        // Row 5b: Spacious GPU cards (>= 126px) fill their body with a full live UsageGraph chart
        // showing per-process SM% (solid gradient) + Mem BW% (dashed) + gridlines + peak readout.
        UsageGraph {
            visible: card.isSpaciousGpu
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 46
            detailed: true
            primarySeries: card.primarySeriesData
            secondarySeries: card.secondarySeriesData
            primaryLabel: "SM " + (nodeData.smUtil || 0) + "%"
            secondaryLabel: "MEM " + (nodeData.gpuMemUtil || 0) + "%"
            primaryColor: card.roleColor
            secondaryColor: card.secondaryGraphColor
            gridColor: theme.border
            mutedColor: theme.muted
            foregroundColor: theme.foreground
            backgroundColor: theme.background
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
