import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Enikk 1.0

// Zero-scroll responsive Storage view showing all physical drives (NVMe, SATA/USB SSD, HDD),
// live read/write throughput waveforms, capacity/temp/busy telemetry, and streaming ML processes.
Item {
    id: root

    property var layout: ({ cards: [], cols: 2 })

    function recomputeLayout() {
        var drives = backend.drives || []
        var W = Math.max(320, viewport.width)
        var H = Math.max(200, viewport.height)
        var pad = W < 820 ? 10 : 14
        var gap = W < 820 ? 8 : 12
        var innerW = Math.max(280, W - pad * 2)
        var innerH = Math.max(160, H - pad * 2)

        var n = drives.length
        if (n === 0) {
            layout = { cards: [], cols: 1 }
            return
        }

        // Choose optimal column count maximizing card area and aspect ratio without scrolling.
        var bestCols = 1
        var bestScore = -1
        var maxCols = Math.min(n, W < 760 ? 2 : (W < 1200 ? 3 : 4))
        for (var c = 1; c <= maxCols; ++c) {
            var rows = Math.ceil(n / c)
            var cw = (innerW - (c - 1) * gap) / c
            var ch = (innerH - (rows - 1) * gap) / rows
            if (cw < 200 || ch < 110) continue
            var aspect = cw / Math.max(1, ch)
            var aspectPenalty = Math.abs(Math.log(Math.max(0.25, aspect / 1.85)))
            var score = (cw * ch) / (1.0 + aspectPenalty * 0.9)
            if (score > bestScore) {
                bestScore = score
                bestCols = c
            }
        }
        if (bestScore < 0)
            bestCols = Math.max(1, Math.min(n, Math.floor(innerW / 190)))

        var rowCount = Math.ceil(n / bestCols)
        var cardW = Math.floor((innerW - (bestCols - 1) * gap) / bestCols)
        var cardH = Math.floor((innerH - (rowCount - 1) * gap) / rowCount)

        var cards = []
        for (var i = 0; i < n; ++i) {
            var r = Math.floor(i / bestCols)
            var col = i % bestCols
            // Last row expands nicely if partially filled and single-item.
            var itemsInRow = (r === rowCount - 1) ? (n - r * bestCols) : bestCols
            var wThis = (itemsInRow < bestCols && itemsInRow === 1 && bestCols <= 2)
                ? innerW
                : cardW
            cards.push({
                drive: drives[i],
                x: pad + col * (cardW + gap),
                y: pad + r * (cardH + gap),
                w: wThis,
                h: cardH
            })
        }

        layout = { cards: cards, cols: bestCols }
    }

    Connections {
        target: backend
        function onStateChanged() { root.recomputeLayout() }
        function onSettingsChanged() { root.recomputeLayout() }
    }
    Component.onCompleted: recomputeLayout()

    Rectangle {
        anchors.fill: parent
        color: theme.background
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Zero-scroll adaptive drive grid viewport.
        Item {
            id: viewport
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            onWidthChanged: root.recomputeLayout()
            onHeightChanged: root.recomputeLayout()

            // Empty state if no block devices match search filter.
            Text {
                anchors.centerIn: parent
                visible: (root.layout.cards || []).length === 0
                text: qsTr("No storage drives match filter")
                color: theme.muted
                font.pixelSize: 13
            }

            Repeater {
                model: root.layout.cards || []
                delegate: Rectangle {
                    id: driveCard
                    required property var modelData
                    readonly property var d: modelData.drive || ({})
                    readonly property bool isHot: !!d.active
                    readonly property color typeColor: d.isNvme ? theme.cyan : (!d.rotational ? theme.green : theme.accent)
                    readonly property bool isTight: height < 155
                    readonly property bool isSpacious: height >= 205
                    readonly property var attached: d.attachedNodes || []

                    x: modelData.x
                    y: modelData.y
                    width: modelData.w
                    height: modelData.h
                    clip: true
                    radius: Math.min(10, Math.max(0, theme.radius))
                    color: theme.surface
                    border.width: isHot ? 1.4 : 1.0
                    border.color: isHot ? typeColor : theme.border

                    // Subtle activity wash when drive is actively streaming.
                    Rectangle {
                        anchors.fill: parent
                        radius: driveCard.radius
                        color: driveCard.typeColor
                        opacity: driveCard.isHot ? 0.05 : 0.015
                    }

                    // Left class accent bar.
                    Rectangle {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: 4
                        radius: Math.min(3, Math.max(0, theme.radius))
                        color: driveCard.typeColor
                        opacity: driveCard.isHot ? 1.0 : 0.65
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 13
                        anchors.rightMargin: 10
                        anchors.topMargin: driveCard.isTight ? 7 : 10
                        anchors.bottomMargin: driveCard.isTight ? 7 : 9
                        spacing: driveCard.isTight ? 4 : 6

                        // Row 1: Drive name + model + transport badge + temp + size.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Rectangle {
                                width: 7; height: 7; radius: 3.5
                                color: driveCard.isHot ? driveCard.typeColor : theme.muted
                                opacity: driveCard.isHot ? 1.0 : 0.55
                            }

                            Text {
                                text: driveCard.d.name || ""
                                color: driveCard.typeColor
                                font.pixelSize: driveCard.isTight ? 12 : 13
                                font.weight: Font.Bold
                                font.family: "monospace"
                            }

                            Text {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: driveCard.d.model || ""
                                color: theme.foreground
                                font.pixelSize: driveCard.isTight ? 11 : 12
                                font.weight: Font.Medium
                                elide: Text.ElideRight
                            }

                            Rectangle {
                                implicitWidth: trTxt.implicitWidth + 10
                                implicitHeight: 17
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: Qt.rgba(driveCard.typeColor.r, driveCard.typeColor.g, driveCard.typeColor.b, 0.16)
                                border.width: 1
                                border.color: Qt.rgba(driveCard.typeColor.r, driveCard.typeColor.g, driveCard.typeColor.b, 0.55)
                                Text {
                                    id: trTxt
                                    anchors.centerIn: parent
                                    text: driveCard.d.transport || "DISK"
                                    color: driveCard.typeColor
                                    font.pixelSize: 9
                                    font.weight: Font.Bold
                                    font.family: "monospace"
                                }
                            }

                            Text {
                                visible: (driveCard.d.tempC || 0) > 0
                                text: (driveCard.d.tempC || 0) + "°C"
                                color: (driveCard.d.tempC || 0) >= 68 ? theme.red : theme.muted
                                font.pixelSize: 10
                                font.family: "monospace"
                            }

                            Text {
                                text: driveCard.d.sizeText || ""
                                color: theme.foreground
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                font.family: "monospace"
                            }
                        }

                        // Row 2: Live Read / Write rates, Busy %, QD, and Mount labels.
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Text {
                                text: "R " + (driveCard.d.readRateText || "0 B/s")
                                color: (driveCard.d.readBytesPerSec || 0) >= 512 * 1024 ? theme.cyan : theme.muted
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                font.family: "monospace"
                            }

                            Text {
                                text: "W " + (driveCard.d.writeRateText || "0 B/s")
                                color: (driveCard.d.writeBytesPerSec || 0) >= 512 * 1024 ? theme.accent : theme.muted
                                font.pixelSize: 10
                                font.family: "monospace"
                            }

                            Text {
                                visible: driveCard.width >= 260
                                text: (driveCard.d.busyPct || 0) + "% busy"
                                color: (driveCard.d.busyPct || 0) >= 50 ? theme.yellow : theme.muted
                                font.pixelSize: 10
                                font.family: "monospace"
                            }

                            Text {
                                visible: (driveCard.d.queueDepth || 0) > 0 && driveCard.width >= 310
                                text: "QD " + (driveCard.d.queueDepth || 0)
                                color: theme.cyan
                                font.pixelSize: 10
                                font.family: "monospace"
                            }

                            Item { Layout.fillWidth: true }

                            Repeater {
                                model: (driveCard.d.mountLabels || []).slice(0, driveCard.width < 290 ? 1 : 2)
                                delegate: Rectangle {
                                    required property var modelData
                                    implicitWidth: Math.min(110, mLbl.implicitWidth + 10)
                                    implicitHeight: 16
                                    radius: Math.min(3, Math.max(0, theme.radius))
                                    color: theme.background
                                    border.width: 1
                                    border.color: theme.border
                                    Text {
                                        id: mLbl
                                        anchors.fill: parent
                                        anchors.leftMargin: 5
                                        anchors.rightMargin: 5
                                        text: modelData
                                        color: theme.muted
                                        font.pixelSize: 9
                                        font.family: "monospace"
                                        elide: Text.ElideRight
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }
                        }

                        // Row 3: Mounted capacity bar.
                        RowLayout {
                            Layout.fillWidth: true
                            visible: (driveCard.d.fsTotalBytes || 0) > 0 && !driveCard.isTight
                            spacing: 6

                            Rectangle {
                                Layout.fillWidth: true
                                height: 5
                                radius: Math.min(2, Math.max(0, theme.radius))
                                color: theme.background
                                clip: true
                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: parent.width * Math.min(1.0, Math.max(0.0, driveCard.d.fsUsedRatio || 0))
                                    radius: parent.radius
                                    color: (driveCard.d.fsUsedRatio || 0) > 0.9 ? theme.red : driveCard.typeColor
                                    opacity: 0.78
                                }
                            }

                            Text {
                                text: (driveCard.d.fsUsedText || "0 B") + " / " + (driveCard.d.fsTotalText || "")
                                color: theme.muted
                                font.pixelSize: 9
                                font.family: "monospace"
                            }
                        }

                        // Row 4: Live Read (left cyan Y-axis, solid) + Write (right accent Y-axis, dashed) UsageGraph.
                        UsageGraph {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.minimumHeight: 40
                            detailed: !driveCard.isTight
                            dualAxis: true
                            primarySeries: driveCard.d.readHistory || []
                            secondarySeries: driveCard.d.writeHistory || []
                            primaryLabel: "R " + (driveCard.d.readRateText || "0 B/s")
                            secondaryLabel: "W " + (driveCard.d.writeRateText || "0 B/s")
                            peakLabel: driveCard.d.peakRateText || "IDLE"
                            leftTopTickLabel: driveCard.d.readTopTickLabel || ""
                            leftMidTickLabel: driveCard.d.readMidTickLabel || ""
                            topTickLabel: driveCard.d.writeTopTickLabel || ""
                            midTickLabel: driveCard.d.writeMidTickLabel || ""
                            primaryColor: theme.cyan
                            secondaryColor: theme.accent
                            gridColor: theme.border
                            mutedColor: theme.muted
                            foregroundColor: theme.foreground
                            backgroundColor: theme.background
                        }

                        // Row 5: Attached / streaming ML processes on this drive (clickable -> Inspector).
                        Flow {
                            Layout.fillWidth: true
                            visible: driveCard.attached.length > 0 && driveCard.height >= 145
                            spacing: 4

                            Repeater {
                                model: driveCard.attached.slice(0, driveCard.isSpacious ? 4 : 2)
                                delegate: Rectangle {
                                    id: procChip
                                    required property var modelData
                                    readonly property bool isSel: backend.selectedNodeId === modelData.nodeId
                                    implicitWidth: Math.min(driveCard.width - 28, chipRow.implicitWidth + 12)
                                    implicitHeight: 20
                                    radius: Math.min(4, Math.max(0, theme.radius))
                                    color: isSel
                                        ? Qt.rgba(Qt.color(theme.accent).r, Qt.color(theme.accent).g, Qt.color(theme.accent).b, 0.22)
                                        : (modelData.activeIo
                                            ? Qt.rgba(Qt.color(theme.cyan).r, Qt.color(theme.cyan).g, Qt.color(theme.cyan).b, 0.16)
                                            : theme.background)
                                    border.width: 1
                                    border.color: isSel ? theme.accent : (modelData.activeIo ? theme.cyan : theme.border)

                                    RowLayout {
                                        id: chipRow
                                        anchors.fill: parent
                                        anchors.leftMargin: 6
                                        anchors.rightMargin: 6
                                        spacing: 5
                                        Rectangle {
                                            width: 5; height: 5; radius: 2.5
                                            color: modelData.activeIo ? theme.cyan : theme.muted
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            text: modelData.name + (modelData.model ? (" · " + modelData.model) : "")
                                            color: theme.foreground
                                            font.pixelSize: 10
                                            elide: Text.ElideRight
                                        }
                                        Text {
                                            visible: !!modelData.ioReadText || !!modelData.ioWriteText
                                            text: modelData.ioReadText ? ("↓" + modelData.ioReadText) : ("↑" + modelData.ioWriteText)
                                            color: modelData.ioReadText ? theme.cyan : theme.accent
                                            font.pixelSize: 9
                                            font.weight: Font.DemiBold
                                            font.family: "monospace"
                                        }
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: backend.selectNode(procChip.modelData.nodeId)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Slim docked footer strip matching GPU view.
        Rectangle {
            Layout.fillWidth: true
            height: 32
            color: theme.background

            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: theme.border; opacity: 0.45 }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 12

                Text {
                    text: qsTr("%n drives", "", (backend.drives || []).length)
                    color: theme.foreground
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                    font.family: "monospace"
                }

                Text {
                    text: qsTr("Total Read: %1").arg(backend.totalDiskReadText || "0 B/s")
                    color: backend.diskActive ? theme.cyan : theme.muted
                    font.pixelSize: 10
                    font.family: "monospace"
                }

                Text {
                    text: qsTr("Total Write: %1").arg(backend.totalDiskWriteText || "0 B/s")
                    color: theme.muted
                    font.pixelSize: 10
                    font.family: "monospace"
                }

                Item { Layout.fillWidth: true }

                Text {
                    text: root.width < 760
                        ? qsTr("R: Left · W: Right")
                        : qsTr("Read: Left axis (solid) · Write: Right axis (dashed)")
                    color: theme.muted
                    opacity: 0.72
                    font.pixelSize: 10
                    font.family: "monospace"
                }
            }
        }
    }
}
