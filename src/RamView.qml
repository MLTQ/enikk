import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Enikk 1.0

// Zero-scroll System RAM, Page Cache (mmap'd model weights), Swap/ZRAM, and
// proportional Host RAM process breakdown view.
Item {
    id: root

    property var procLayout: ({ items: [], freeBox: null })

    function recomputeLayout() {
        var list = backend.ramNodes || []
        var ramInfo = backend.ram || ({})
        var totalRam = Math.max(1, ramInfo.totalBytes || 1)

        var W = Math.max(260, procBody.width)
        var H = Math.max(100, procBody.height)
        var gap = H < 260 ? 4 : 6

        // Decide how many top processes fit cleanly with zero scroll; switch to 2 columns on wide windows.
        var cols = (W >= 780 && list.length >= 6) ? 2 : 1
        var maxRowsPerCol = Math.max(3, Math.floor((H + gap) / 34))
        var maxVisible = Math.min(list.length, cols * maxRowsPerCol)
        var visibleList = list.slice(0, maxVisible)

        var colW = Math.floor((W - (cols - 1) * 10) / cols)
        var items = []
        var freeBox = null

        if (cols === 1) {
            // Single column: scale process card heights proportionally to Host RAM footprint!
            var n = visibleList.length
            var totalGaps = Math.max(0, n - 1) * gap
            var availH = Math.max(32, H - totalGaps)
            var minCap = n > 0 ? Math.min(50, Math.max(24, Math.floor(availH / n))) : 40

            var heights = []
            var minHeights = []
            var sumH = 0
            for (var i = 0; i < n; ++i) {
                var nd = visibleList[i]
                var share = Math.max(0, Math.min(1.0, (nd.rssBytes || 0) / totalRam))
                var minH = Math.min(minCap, (nd.ioReadBytesPerSec || 0) >= 1024 * 1024 ? 54 : 42)
                minHeights.push(minH)
                var propH = Math.round(share * availH * 1.15)
                var hVal = Math.max(minH, propH)
                heights.push(hVal)
                sumH += hVal
            }

            if (sumH > availH && n > 0) {
                var slackTot = 0
                for (var s0 = 0; s0 < n; ++s0)
                    slackTot += Math.max(0, heights[s0] - minHeights[s0])
                var over = sumH - availH
                if (slackTot >= over && slackTot > 0) {
                    var ratio = over / slackTot
                    for (var s1 = 0; s1 < n; ++s1) {
                        var sl = Math.max(0, heights[s1] - minHeights[s1])
                        heights[s1] = Math.round(heights[s1] - sl * ratio)
                    }
                } else {
                    var minFloor = Math.min(24, Math.max(18, Math.floor(availH / n)))
                    var uScale = availH / sumH
                    var used = 0
                    for (var s2 = 0; s2 < n; ++s2) {
                        heights[s2] = (s2 === n - 1)
                            ? Math.max(minFloor, availH - used)
                            : Math.max(minFloor, Math.floor(heights[s2] * uScale))
                        used += heights[s2]
                    }
                }
            }

            var yCur = 0
            for (var j = 0; j < n; ++j) {
                items.push({ node: visibleList[j], x: 0, y: yCur, w: colW, h: heights[j] })
                yCur += heights[j] + gap
            }
            var remH = H - yCur
            if (remH >= 24) {
                freeBox = {
                    x: 0, y: yCur, w: colW, h: remH,
                    text: qsTr("Page Cache %1 · Free %2")
                        .arg(ramInfo.cacheText || "0 B")
                        .arg(ramInfo.freeText || "0 B")
                }
            }
        } else {
            // Two-column layout: left column holds the top 3-4 heaviest RAM consumers (proportional!),
            // right column holds the remaining visible consumers in clean uniform rows.
            var leftCount = Math.min(visibleList.length, Math.min(4, Math.max(2, Math.ceil(visibleList.length * 0.35))))
            var rightCount = visibleList.length - leftCount

            var leftAvail = Math.max(32, H - Math.max(0, leftCount - 1) * gap)
            var leftSumRss = 0
            for (var li = 0; li < leftCount; ++li)
                leftSumRss += Math.max(64 * 1024 * 1024, visibleList[li].rssBytes || 0)

            var lMin = Math.min(56, Math.max(28, Math.floor(leftAvail / Math.max(1, leftCount))))
            var lHeights = []
            var lUsed = 0
            for (var li2 = 0; li2 < leftCount; ++li2) {
                var frac = Math.max(64 * 1024 * 1024, visibleList[li2].rssBytes || 0) / Math.max(1, leftSumRss)
                var lh = (li2 === leftCount - 1)
                    ? Math.max(lMin, leftAvail - lUsed)
                    : Math.max(lMin, Math.floor(frac * leftAvail))
                lHeights.push(lh)
                lUsed += lh
            }
            if (lUsed > leftAvail && leftCount > 0) {
                var lScale = leftAvail / lUsed
                var lUsed2 = 0
                for (var li3 = 0; li3 < leftCount; ++li3) {
                    lHeights[li3] = (li3 === leftCount - 1)
                        ? Math.max(24, leftAvail - lUsed2)
                        : Math.max(24, Math.floor(lHeights[li3] * lScale))
                    lUsed2 += lHeights[li3]
                }
            }
            var ly = 0
            for (var lj = 0; lj < leftCount; ++lj) {
                items.push({ node: visibleList[lj], x: 0, y: ly, w: colW, h: lHeights[lj] })
                ly += lHeights[lj] + gap
            }

            if (rightCount > 0) {
                var rightAvail = Math.max(32, H - Math.max(0, rightCount - 1) * gap)
                var rCardH = Math.max(24, Math.min(68, Math.floor(rightAvail / rightCount)))
                var ry = 0
                for (var ri = 0; ri < rightCount; ++ri) {
                    items.push({
                        node: visibleList[leftCount + ri],
                        x: colW + 10,
                        y: ry,
                        w: colW,
                        h: rCardH
                    })
                    ry += rCardH + gap
                }
                var rRem = H - ry
                if (rRem >= 24) {
                    freeBox = {
                        x: colW + 10, y: ry, w: colW, h: rRem,
                        text: qsTr("Page Cache %1 · Free %2")
                            .arg(ramInfo.cacheText || "0 B")
                            .arg(ramInfo.freeText || "0 B")
                    }
                }
            }
        }

        procLayout = { items: items, freeBox: freeBox }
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

        // Main zero-scroll body: Top System Memory bay + Bottom Process RAM bay.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: root.width < 820 ? 10 : 14
            spacing: root.height < 540 ? 8 : 12

            // TOP BAY: System RAM, Page Cache (mmap'd weights), and Swap/ZRAM.
            Rectangle {
                id: sysRamBay
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(122, Math.min(182, Math.round(root.height * 0.29)))
                radius: Math.min(10, Math.max(0, theme.radius))
                color: Qt.rgba(Qt.color(theme.surface).r, Qt.color(theme.surface).g, Qt.color(theme.surface).b, 0.72)
                border.width: 1
                border.color: Qt.rgba(Qt.color(theme.accent).r, Qt.color(theme.accent).g, Qt.color(theme.accent).b, 0.35)

                readonly property var r: backend.ram || ({})

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: sysRamBay.height < 140 ? 8 : 11
                    spacing: sysRamBay.height < 140 ? 5 : 7

                    // Header telemetry strip.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Text {
                            text: qsTr("System RAM")
                            color: theme.foreground
                            font.pixelSize: 13
                            font.weight: Font.Bold
                        }

                        Text {
                            text: (sysRamBay.r.usedText || "0 B") + " / " + (sysRamBay.r.totalText || "0 B")
                                + " (" + (sysRamBay.r.usedPct || 0) + "%)"
                            color: theme.accent
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                            font.family: "monospace"
                        }

                        Text {
                            visible: root.width >= 680
                            text: qsTr("Anon %1").arg(sysRamBay.r.anonText || "0 B")
                            color: theme.foreground
                            font.pixelSize: 10
                            font.family: "monospace"
                        }

                        Text {
                            text: qsTr("Page Cache %1").arg(sysRamBay.r.cacheText || "0 B")
                            color: theme.cyan
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.family: "monospace"
                        }

                        Item { Layout.fillWidth: true }

                        Text {
                            visible: (sysRamBay.r.swapTotalBytes || 0) > 0
                            text: qsTr("Swap/ZRAM %1 / %2 (%3%)")
                                .arg(sysRamBay.r.swapUsedText || "0 B")
                                .arg(sysRamBay.r.swapTotalText || "0 B")
                                .arg(sysRamBay.r.swapPct || 0)
                            color: (sysRamBay.r.swapPct || 0) >= 60 ? theme.yellow : theme.muted
                            font.pixelSize: 10
                            font.family: "monospace"
                        }
                    }

                    // Segmented stacked RAM bar: Anon (accent) | Page Cache / mmap (cyan) | Free (bg).
                    Rectangle {
                        Layout.fillWidth: true
                        height: 9
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: theme.background
                        clip: true

                        Row {
                            anchors.fill: parent
                            spacing: 1
                            Rectangle {
                                height: parent.height
                                width: Math.max(0, parent.width * Math.min(1.0, sysRamBay.r.anonRatio || 0))
                                color: theme.accent
                                opacity: 0.92
                            }
                            Rectangle {
                                height: parent.height
                                width: Math.max(0, parent.width * Math.min(1.0 - (sysRamBay.r.anonRatio || 0), sysRamBay.r.cacheRatio || 0))
                                color: theme.cyan
                                opacity: 0.78
                            }
                        }
                    }

                    // Dual live charts: (1) RAM Used% + Page Cache%  |  (2) Disk-to-RAM Model Load Rate + Swap%.
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 10

                        UsageGraph {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.minimumHeight: 46
                            detailed: true
                            primarySeries: sysRamBay.r.usedPctHistory || []
                            secondarySeries: sysRamBay.r.cachePctHistory || []
                            primaryLabel: "RAM " + (sysRamBay.r.usedPct || 0) + "%"
                            secondaryLabel: "CACHE " + (sysRamBay.r.cachePct || 0) + "%"
                            primaryColor: theme.accent
                            secondaryColor: theme.cyan
                            gridColor: theme.border
                            mutedColor: theme.muted
                            foregroundColor: theme.foreground
                            backgroundColor: theme.background
                        }

                        UsageGraph {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.minimumHeight: 46
                            detailed: true
                            dualAxis: true
                            primarySeries: sysRamBay.r.diskLoadHistory || []
                            secondarySeries: sysRamBay.r.swapPctHistory || []
                            primaryLabel: "DISK→RAM " + (sysRamBay.r.diskLoadRateText || "0 B/s")
                            secondaryLabel: "SWAP " + (sysRamBay.r.swapPct || 0) + "%"
                            peakLabel: sysRamBay.r.diskLoadPeakText || "IDLE"
                            leftTopTickLabel: sysRamBay.r.diskLoadTopTick || ""
                            leftMidTickLabel: sysRamBay.r.diskLoadMidTick || ""
                            topTickLabel: "100%"
                            midTickLabel: "50%"
                            primaryColor: theme.cyan
                            secondaryColor: theme.green
                            gridColor: theme.border
                            mutedColor: theme.muted
                            foregroundColor: theme.foreground
                            backgroundColor: theme.background
                        }
                    }
                }
            }

            // BOTTOM BAY: Proportional Host RAM Process Map (ML servers, loaders, agents, & heavy host procs).
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: Math.min(10, Math.max(0, theme.radius))
                color: Qt.rgba(Qt.color(theme.surface).r, Qt.color(theme.surface).g, Qt.color(theme.surface).b, 0.58)
                border.width: 1
                border.color: theme.border

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            text: qsTr("Host RAM Consumers")
                            color: theme.foreground
                            font.pixelSize: 12
                            font.weight: Font.Bold
                        }
                        Text {
                            text: qsTr("%n processes", "", (backend.ramNodes || []).length)
                            color: theme.muted
                            font.pixelSize: 10
                            font.family: "monospace"
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            visible: root.width >= 640
                            text: qsTr("Click any process to inspect or SIGKILL")
                            color: theme.muted
                            opacity: 0.72
                            font.pixelSize: 10
                        }
                    }

                    Item {
                        id: procBody
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        onWidthChanged: root.recomputeLayout()
                        onHeightChanged: root.recomputeLayout()

                        Repeater {
                            model: root.procLayout.items || []
                            delegate: Rectangle {
                                id: ramCard
                                required property var modelData
                                readonly property var nd: modelData.node || ({})
                                readonly property bool isSelected: backend.selectedNodeId === nd.id
                                readonly property bool isLoading: (nd.ioReadBytesPerSec || 0) >= 2 * 1024 * 1024
                                readonly property bool isUltra: height < 38
                                readonly property bool isDetailed: height >= 94
                                readonly property color roleCol: {
                                    switch (nd.role) {
                                    case "server": return theme.accent
                                    case "compute": return theme.cyan
                                    case "agent": return theme.green
                                    default: return theme.muted
                                    }
                                }

                                x: modelData.x
                                y: modelData.y
                                width: modelData.w
                                height: modelData.h
                                clip: true
                                radius: Math.min(8, Math.max(0, theme.radius))
                                color: isSelected
                                    ? Qt.tint(theme.surfaceRaised, Qt.rgba(Qt.color(theme.accent).r, Qt.color(theme.accent).g, Qt.color(theme.accent).b, 0.14))
                                    : (ramHover.hovered ? theme.surfaceRaised : theme.surface)
                                border.width: isSelected ? 1.8 : (isLoading ? 1.3 : 1.0)
                                border.color: isSelected ? theme.accent : (isLoading ? theme.cyan : theme.border)

                                HoverHandler { id: ramHover }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    width: 4
                                    radius: Math.min(3, Math.max(0, theme.radius))
                                    color: ramCard.isLoading ? theme.cyan : ramCard.roleCol
                                    opacity: ramCard.isSelected || ramCard.isLoading ? 1.0 : 0.72
                                }

                                // Ultra-compact single-row card (<38px).
                                RowLayout {
                                    visible: ramCard.isUltra
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 8
                                    spacing: 6

                                    Text {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: ramCard.nd.name || ""
                                        color: theme.foreground
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        visible: !!ramCard.nd.ioReadText && ramCard.width >= 260
                                        text: "↓" + (ramCard.nd.ioReadText || "")
                                        color: theme.cyan
                                        font.pixelSize: 10
                                        font.family: "monospace"
                                    }
                                    UsageGraph {
                                        visible: ramCard.width >= 240
                                        Layout.preferredWidth: 46
                                        Layout.preferredHeight: 14
                                        detailed: false
                                        primarySeries: ramCard.nd.rssHistory || []
                                        secondarySeries: ramCard.nd.ioReadHistory || []
                                        primaryColor: ramCard.roleCol
                                        secondaryColor: theme.cyan
                                        gridColor: theme.border
                                        mutedColor: theme.muted
                                        foregroundColor: theme.foreground
                                        backgroundColor: theme.background
                                    }
                                    Text {
                                        text: ramCard.nd.rssText || "0 B"
                                        color: theme.foreground
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                        font.family: "monospace"
                                    }
                                }

                                // Standard / Spacious RAM card (>= 38px).
                                ColumnLayout {
                                    visible: !ramCard.isUltra
                                    x: 12
                                    width: Math.max(0, parent.width - 22)
                                    y: ramCard.isDetailed ? 6 : Math.max(4, Math.round((parent.height - implicitHeight) * 0.5))
                                    height: ramCard.isDetailed ? Math.max(0, parent.height - 12) : implicitHeight
                                    spacing: 4

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6

                                        Text {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            text: ramCard.nd.name || ""
                                            color: theme.foreground
                                            font.pixelSize: ramCard.isDetailed ? 13 : 12
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                        }

                                        Text {
                                            visible: !!ramCard.nd.ioReadText
                                            text: "↓ " + (ramCard.nd.ioReadText || "")
                                            color: theme.cyan
                                            font.pixelSize: 10
                                            font.weight: Font.DemiBold
                                            font.family: "monospace"
                                        }

                                        Text {
                                            text: (ramCard.nd.rssText || "0 B") + " (" + Math.round((ramCard.nd.ramShareRatio || 0) * 100) + "%)"
                                            color: theme.foreground
                                            font.pixelSize: 11
                                            font.weight: Font.Bold
                                            font.family: "monospace"
                                        }

                                        Rectangle {
                                            implicitWidth: stBadge.implicitWidth + 8
                                            implicitHeight: 16
                                            radius: Math.min(3, Math.max(0, theme.radius))
                                            color: ramCard.isLoading
                                                ? Qt.rgba(Qt.color(theme.cyan).r, Qt.color(theme.cyan).g, Qt.color(theme.cyan).b, 0.22)
                                                : theme.background
                                            border.width: 1
                                            border.color: ramCard.isLoading ? theme.cyan : theme.border
                                            Text {
                                                id: stBadge
                                                anchors.centerIn: parent
                                                text: ramCard.nd.statusBadge || "IDLE"
                                                color: ramCard.isLoading ? theme.cyan : theme.muted
                                                font.pixelSize: 8
                                                font.weight: Font.Bold
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8

                                        Text {
                                            text: "PID " + (ramCard.nd.pid || 0)
                                            color: theme.muted
                                            font.pixelSize: 10
                                            font.family: "monospace"
                                        }

                                        Text {
                                            visible: !!ramCard.nd.rssAnonText
                                            text: "Anon " + (ramCard.nd.rssAnonText || "")
                                            color: theme.accent
                                            font.pixelSize: 10
                                            font.family: "monospace"
                                        }

                                        Text {
                                            visible: !!ramCard.nd.rssFileText
                                            text: "mmap " + (ramCard.nd.rssFileText || "")
                                            color: theme.cyan
                                            font.pixelSize: 10
                                            font.family: "monospace"
                                        }

                                        Text {
                                            visible: !!ramCard.nd.swapText && ramCard.width >= 300
                                            text: "Swap " + (ramCard.nd.swapText || "")
                                            color: theme.yellow
                                            font.pixelSize: 10
                                            font.family: "monospace"
                                        }

                                        Text {
                                            visible: (ramCard.nd.driveNames || []).length > 0 && ramCard.width >= 360
                                            text: "← " + (ramCard.nd.driveNames || []).join(", ")
                                            color: theme.muted
                                            font.pixelSize: 10
                                            font.family: "monospace"
                                        }

                                        Item { Layout.fillWidth: true }

                                        UsageGraph {
                                            visible: !ramCard.isDetailed && ramCard.width >= 260
                                            Layout.preferredWidth: 74
                                            Layout.preferredHeight: 15
                                            detailed: false
                                            primarySeries: ramCard.nd.rssHistory || []
                                            secondarySeries: ramCard.nd.ioReadHistory || []
                                            primaryColor: ramCard.roleCol
                                            secondaryColor: theme.cyan
                                            gridColor: theme.border
                                            mutedColor: theme.muted
                                            foregroundColor: theme.foreground
                                            backgroundColor: theme.background
                                        }
                                    }

                                    // Detailed RAM% + Disk Read activity chart on tall RAM cards.
                                    UsageGraph {
                                        visible: ramCard.isDetailed
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        Layout.minimumHeight: 42
                                        detailed: ramCard.height >= 115
                                        primarySeries: ramCard.nd.rssHistory || []
                                        secondarySeries: ramCard.nd.ioReadHistory || []
                                        primaryLabel: "RAM " + Math.round((ramCard.nd.ramShareRatio || 0) * 100) + "%"
                                        secondaryLabel: ramCard.nd.ioReadText ? ("READ " + ramCard.nd.ioReadText) : "READ 0 B/s"
                                        primaryColor: ramCard.roleCol
                                        secondaryColor: theme.cyan
                                        gridColor: theme.border
                                        mutedColor: theme.muted
                                        foregroundColor: theme.foreground
                                        backgroundColor: theme.background
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: backend.selectNode(ramCard.nd.id)
                                }
                            }
                        }

                        // Remaining Page Cache & Free RAM zone.
                        Rectangle {
                            visible: root.procLayout.freeBox !== null
                            x: root.procLayout.freeBox ? root.procLayout.freeBox.x : 0
                            y: root.procLayout.freeBox ? root.procLayout.freeBox.y : 0
                            width: root.procLayout.freeBox ? root.procLayout.freeBox.w : 0
                            height: root.procLayout.freeBox ? root.procLayout.freeBox.h : 0
                            radius: Math.min(6, Math.max(0, theme.radius))
                            color: Qt.rgba(Qt.color(theme.background).r, Qt.color(theme.background).g, Qt.color(theme.background).b, 0.35)
                            border.width: 1
                            border.color: Qt.rgba(Qt.color(theme.border).r, Qt.color(theme.border).g, Qt.color(theme.border).b, 0.45)

                            Text {
                                anchors.centerIn: parent
                                width: Math.max(0, parent.width - 12)
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                                text: root.procLayout.freeBox ? root.procLayout.freeBox.text : ""
                                color: theme.muted
                                opacity: 0.72
                                font.pixelSize: 11
                                font.family: "monospace"
                            }
                        }
                    }
                }
            }
        }

        // Slim docked footer strip matching GPU & Storage views.
        Rectangle {
            Layout.fillWidth: true
            height: 32
            color: theme.background

            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: theme.border; opacity: 0.45 }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 8

                Rectangle {
                    visible: backend.desktopNodes.length > 0
                    implicitWidth: ramDeskLbl.implicitWidth + 14
                    implicitHeight: 22
                    radius: Math.min(4, Math.max(0, theme.radius))
                    color: backend.showDesktop ? Qt.rgba(Qt.color(theme.accent).r, Qt.color(theme.accent).g, Qt.color(theme.accent).b, 0.2) : theme.surface
                    border.width: 1
                    border.color: backend.showDesktop ? theme.accent : theme.border
                    Text {
                        id: ramDeskLbl
                        anchors.centerIn: parent
                        text: backend.showDesktop
                            ? qsTr("Hide desktop procs (%1)").arg(backend.desktopNodes.length)
                            : qsTr("Desktop procs hidden (%1)").arg(backend.desktopNodes.length)
                        color: backend.showDesktop ? theme.accent : theme.muted
                        font.pixelSize: 10
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.setShowDesktop(!backend.showDesktop)
                    }
                }

                Item { Layout.fillWidth: true }

                Text {
                    text: qsTr("RAM% (solid) · Page Cache / Disk Read (dashed)")
                    color: theme.muted
                    opacity: 0.72
                    font.pixelSize: 10
                    font.family: "monospace"
                }
            }
        }
    }
}
