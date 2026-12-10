import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Enikk 1.0

Item {
    id: root

    property var customOffsets: ({})
    property var computedLayout: ({ bays: [], nodes: [], edges: [], contentWidth: 960, contentHeight: 520 })
    property real zoomLevel: 1.0

    function resetLayout() {
        customOffsets = ({})
        zoomLevel = 1.0
        flick.contentX = 0
        flick.contentY = 0
        recomputeLayout()
    }

    function nudgeNode(nodeId, dx, dy) {
        var next = Object.assign({}, customOffsets)
        var cur = next[nodeId] || { x: 0, y: 0 }
        next[nodeId] = { x: cur.x + dx / zoomLevel, y: cur.y + dy / zoomLevel }
        customOffsets = next
        recomputeLayout()
    }

    function estimateAgentCardHeight(n) {
        // Keep agent card height completely invariant to transient rate/traffic spikes.
        var h = 56
        var mc = n.models ? Math.min(3, n.models.length) : 0
        if (mc > 0) h += mc * 22 + 4
        if (n.subModels && n.subModels.length > 0) h += 19
        return h
    }

    function minGpuCardHeight(n, cardW) {
        // Keep tiny VRAM slivers compact and readable on wide GPU bays without clipping SM%.
        var hasModels = n.models && n.models.length > 0
        var hasSub = n.subModels && n.subModels.length > 0
        if (!hasModels && !hasSub)
            return 54
        if (cardW >= 320)
            return hasSub ? 120 : 100
        var mc = Math.min(3, (n.models || []).length)
        return 82 + mc * 22 + (hasSub ? 20 : 0)
    }

    function recomputeLayout() {
        var gpus = backend.gpus || []
        var nodes = backend.nodes || []
        var rawEdges = backend.edges || []
        var bottomMode = !!backend.agentsAtBottom

        var pad = 16
        var colGap = 48
        var rowGap = 44
        var cardGap = 10
        var bayHeaderH = 68
        var bayPad = 12
        var availW = Math.max(760, flick.width)
        var availH = Math.max(460, flick.height - 44) // Leave clean breathing room for bottom-left chips

        var agents = []
        var gpuBuckets = {}
        for (var g = 0; g < gpus.length; ++g)
            gpuBuckets[gpus[g].index] = []

        for (var i = 0; i < nodes.length; ++i) {
            var n = nodes[i]
            if (n.gpuIndex >= 0 && gpuBuckets[n.gpuIndex] !== undefined)
                gpuBuckets[n.gpuIndex].push(n)
            else
                agents.push(n)
        }

        // Completely stable ordering for Agents & Clients (no shuffling on transient socket bursts):
        // Servers first, then agents, sorted alphabetically by name and PID.
        agents.sort(function(a, b) {
            var ra = (a.role === "server") ? 0 : 1
            var rb = (b.role === "server") ? 0 : 1
            if (ra !== rb) return ra - rb
            var nc = (a.name || "").toLowerCase().localeCompare((b.name || "").toLowerCase())
            if (nc !== 0) return nc
            return (a.pid || 0) - (b.pid || 0)
        })

        // Helper: partition width across GPU bays strictly proportional to each GPU's total VRAM.
        function computeGpuWidths(remainingW) {
            var widths = []
            if (gpus.length === 0) return widths
            var totalVramAll = 0
            for (var g0 = 0; g0 < gpus.length; ++g0)
                totalVramAll += Math.max(1, gpus[g0].memTotalBytes || 1)
            var minGpuW = Math.min(250, Math.floor(remainingW / gpus.length))
            var rawW = []
            var deficit = 0
            var surplus = 0
            for (var g1 = 0; g1 < gpus.length; ++g1) {
                var share = Math.max(1, gpus[g1].memTotalBytes || 1) / totalVramAll
                var wExact = remainingW * share
                rawW.push(wExact)
                if (wExact < minGpuW) deficit += (minGpuW - wExact)
                else surplus += (wExact - minGpuW)
            }
            var allocated = 0
            for (var g2 = 0; g2 < gpus.length; ++g2) {
                var bw = rawW[g2]
                if (bw < minGpuW) bw = minGpuW
                else if (deficit > 0 && surplus > 0) bw -= deficit * ((bw - minGpuW) / surplus)
                var rounded = (g2 === gpus.length - 1) ? (remainingW - allocated) : Math.round(bw)
                widths.push(rounded)
                allocated += rounded
            }
            return widths
        }

        var bays = []
        var positionedNodes = []
        var rectById = {}
        var colById = {}
        var zoneById = {}
        var totalContentW = availW
        var totalContentH = availH

        // Shared GPU bay builder.
        function placeGpuBays(startX, startY, gpuWidths, targetH, colOffset) {
            var curX = startX
            var maxBayH = targetH
            var gpuBayIndices = []

            for (var gi = 0; gi < gpus.length; ++gi) {
                var gpu = gpus[gi]
                var bayW = gpuWidths[gi]
                var cardW = bayW - bayPad * 2
                var bucket = gpuBuckets[gpu.index] || []

                // Stable ordering inside GPU bay: 64 MiB VRAM buckets descending, then PID ascending.
                bucket.sort(function(a, b) {
                    var ba = Math.floor((a.vramBytes || 0) / (64 * 1024 * 1024))
                    var bb = Math.floor((b.vramBytes || 0) / (64 * 1024 * 1024))
                    if (ba !== bb) return bb - ba
                    return (a.pid || 0) - (b.pid || 0)
                })

                var usableH = Math.max(200, targetH - bayHeaderH - bayPad)
                var gpuTotal = Math.max(1, gpu.memTotalBytes || 1)
                var totalGaps = Math.max(0, bucket.length - 1) * cardGap
                var poolH = Math.max(120, usableH - totalGaps)

                var heights = []
                var minHeights = []
                var shares = []
                var sumH = 0
                for (var bi = 0; bi < bucket.length; ++bi) {
                    var gn = bucket[bi]
                    var vBytes = gn.vramBytes || 0
                    var share = Math.max(0, Math.min(1.0, vBytes / gpuTotal))
                    shares.push(share)
                    var quantBytes = Math.round(vBytes / (32 * 1024 * 1024)) * (32 * 1024 * 1024)
                    var layoutShare = Math.max(0, Math.min(1.0, quantBytes / gpuTotal))
                    var minH = minGpuCardHeight(gn, cardW)
                    minHeights.push(minH)
                    var propH = Math.round(layoutShare * poolH)
                    var hVal = Math.max(minH, propH)
                    heights.push(hVal)
                    sumH += hVal
                }

                var availForCards = usableH - totalGaps
                if (sumH > availForCards) {
                    var slackTotal = 0
                    for (var s0 = 0; s0 < heights.length; ++s0)
                        slackTotal += Math.max(0, heights[s0] - minHeights[s0])
                    var over = sumH - availForCards
                    if (slackTotal > 0) {
                        var ratio = Math.min(1.0, over / slackTotal)
                        sumH = 0
                        for (var s1 = 0; s1 < heights.length; ++s1) {
                            var slack = Math.max(0, heights[s1] - minHeights[s1])
                            heights[s1] = Math.round(heights[s1] - slack * ratio)
                            sumH += heights[s1]
                        }
                    }
                }

                var gy = startY + bayHeaderH
                for (var bi2 = 0; bi2 < bucket.length; ++bi2) {
                    var gn2 = bucket[bi2]
                    var gh = heights[bi2]
                    var gOff = customOffsets[gn2.id] || { x: 0, y: 0 }
                    var gx = curX + bayPad + gOff.x
                    var gny = gy + gOff.y
                    positionedNodes.push({
                        data: gn2,
                        x: gx,
                        y: gny,
                        w: cardW,
                        h: gh,
                        vramShare: shares[bi2]
                    })
                    rectById[gn2.id] = { x: gx, y: gny, w: cardW, h: gh }
                    colById[gn2.id] = gi + colOffset
                    zoneById[gn2.id] = "gpu"
                    gy += gh + cardGap
                }

                var bayH = Math.max(targetH, gy - startY + bayPad)
                maxBayH = Math.max(maxBayH, bayH)

                var freeH = (startY + bayH - bayPad) - gy
                var freeBytes = Math.max(0, (gpu.memTotalBytes || 0) - (gpu.memUsedBytes || 0))
                var freeGiB = freeBytes / (1024 * 1024 * 1024)
                var freePct = Math.max(0, Math.min(100, Math.round((freeBytes / gpuTotal) * 100)))
                var freeBox = (freeH >= 28) ? {
                    x: bayPad,
                    y: gy - startY,
                    w: cardW,
                    h: freeH,
                    text: qsTr("Free VRAM · %1 GiB (%2%)")
                        .arg(freeGiB.toLocaleString(Qt.locale(), "f", 1))
                        .arg(freePct)
                } : null

                var shortName = (gpu.name || ("GPU " + gpu.index))
                    .replace("NVIDIA GeForce ", "")
                    .replace("NVIDIA ", "")
                gpuBayIndices.push(bays.length)
                bays.push({
                    kind: "gpu",
                    title: "GPU " + gpu.index + " · " + shortName,
                    subtitle: gpu.memUsedGiB.toLocaleString(Qt.locale(), "f", 1)
                        + " / " + gpu.memTotalGiB.toLocaleString(Qt.locale(), "f", 1) + " GiB",
                    x: curX,
                    y: startY,
                    w: bayW,
                    h: bayH,
                    gpu: gpu,
                    freeBox: freeBox
                })
                curX += bayW + colGap
            }

            for (var k = 0; k < gpuBayIndices.length; ++k) {
                var idx = gpuBayIndices[k]
                bays[idx].h = maxBayH
                if (bays[idx].freeBox)
                    bays[idx].freeBox.h = Math.max(28, (maxBayH - bayPad) - bays[idx].freeBox.y)
            }
            return { endX: curX - colGap, maxH: maxBayH }
        }

        if (!bottomMode && gpus.length > 0) {
            // LEFT MODE: Agents sidebar on left, VRAM-scaled GPU bays filling remaining width.
            var agentBayW = Math.max(248, Math.min(310, Math.floor(availW * 0.22)))
            var agentCardW = agentBayW - bayPad * 2
            var remainingW = Math.max(gpus.length * 250, availW - pad * 2 - agentBayW - gpus.length * colGap)
            var gpuWidths = computeGpuWidths(remainingW)

            var agentStackH = 44
            for (var a0 = 0; a0 < agents.length; ++a0)
                agentStackH += estimateAgentCardHeight(agents[a0]) + cardGap
            var targetBayH = Math.max(availH - pad * 2, agentStackH + 14)

            var agentBayX = pad
            var agentY = pad + 44
            for (var a = 0; a < agents.length; ++a) {
                var an = agents[a]
                var ah = estimateAgentCardHeight(an)
                var aOff = customOffsets[an.id] || { x: 0, y: 0 }
                var ax = agentBayX + bayPad + aOff.x
                var ay = agentY + aOff.y
                positionedNodes.push({ data: an, x: ax, y: ay, w: agentCardW, h: ah, vramShare: -1.0 })
                rectById[an.id] = { x: ax, y: ay, w: agentCardW, h: ah }
                colById[an.id] = 0
                zoneById[an.id] = "agents"
                agentY += ah + cardGap
            }
            var agentBayIndex = bays.length
            bays.push({
                kind: "agents",
                title: qsTr("Agents & Clients"),
                subtitle: qsTr("%n processes", "", agents.length),
                x: agentBayX,
                y: pad,
                w: agentBayW,
                h: targetBayH,
                gpu: null,
                freeBox: null
            })

            var gpuRes = placeGpuBays(agentBayX + agentBayW + colGap, pad, gpuWidths, targetBayH, 1)
            bays[agentBayIndex].h = Math.max(targetBayH, gpuRes.maxH)
            totalContentW = Math.max(flick.width, gpuRes.endX + pad)
            totalContentH = Math.max(flick.height, bays[agentBayIndex].h + pad * 2)
        } else {
            // BOTTOM MODE: VRAM-scaled GPU bays span 100% width on top; Agents grid sits cleanly below.
            var fullW = Math.max(720, availW - pad * 2)
            var gpuRemainingW = Math.max(gpus.length * 250, fullW - Math.max(0, gpus.length - 1) * colGap)
            var gpuWidthsB = computeGpuWidths(gpuRemainingW)
            var gridCols = Math.max(2, Math.floor((fullW - bayPad * 2 + cardGap) / (232 + cardGap)))
            var gridCardW = Math.floor((fullW - bayPad * 2 - (gridCols - 1) * cardGap) / gridCols)

            // Pre-measure compact multi-column rows for Agents so GPUs get every spare vertical pixel.
            var rowHeights = []
            var rowCount = agents.length > 0 ? Math.ceil(agents.length / gridCols) : 0
            for (var r = 0; r < rowCount; ++r) {
                var rh = 56
                for (var c = 0; c < gridCols; ++c) {
                    var idxA = r * gridCols + c
                    if (idxA < agents.length)
                        rh = Math.max(rh, estimateAgentCardHeight(agents[idxA]))
                }
                rowHeights.push(rh)
            }
            var agentDockH = 44 + bayPad
            for (var r2 = 0; r2 < rowHeights.length; ++r2)
                agentDockH += rowHeights[r2] + (r2 < rowHeights.length - 1 ? cardGap : 0)
            agentDockH = Math.max(96, agentDockH)

            var gpuTargetH = gpus.length > 0 ? Math.max(300, availH - pad * 2 - rowGap - agentDockH) : 0
            var gpuResB = gpus.length > 0 ? placeGpuBays(pad, pad, gpuWidthsB, gpuTargetH, 0) : { endX: pad + fullW, maxH: 0 }

            var dockY = gpus.length > 0 ? (pad + gpuResB.maxH + rowGap) : pad
            var dockW = Math.max(fullW, gpuResB.endX - pad)
            gridCols = Math.max(2, Math.floor((dockW - bayPad * 2 + cardGap) / (232 + cardGap)))
            gridCardW = Math.floor((dockW - bayPad * 2 - (gridCols - 1) * cardGap) / gridCols)

            var curY = dockY + 42
            for (var r3 = 0; r3 < rowCount; ++r3) {
                var rHeight = rowHeights[r3]
                for (var c3 = 0; c3 < gridCols; ++c3) {
                    var idx3 = r3 * gridCols + c3
                    if (idx3 >= agents.length) break
                    var an3 = agents[idx3]
                    var aOff3 = customOffsets[an3.id] || { x: 0, y: 0 }
                    var ax3 = pad + bayPad + c3 * (gridCardW + cardGap) + aOff3.x
                    var ay3 = curY + aOff3.y
                    positionedNodes.push({ data: an3, x: ax3, y: ay3, w: gridCardW, h: rHeight, vramShare: -1.0 })
                    rectById[an3.id] = { x: ax3, y: ay3, w: gridCardW, h: rHeight }
                    colById[an3.id] = c3
                    zoneById[an3.id] = "agents"
                }
                curY += rHeight + cardGap
            }

            bays.push({
                kind: "agents",
                title: qsTr("Agents & Clients"),
                subtitle: qsTr("%n processes", "", agents.length),
                x: pad,
                y: dockY,
                w: dockW,
                h: Math.max(96, (curY - dockY) + bayPad - (rowCount > 0 ? cardGap : 0)),
                gpu: null,
                freeBox: null
            })

            totalContentW = Math.max(flick.width, pad + dockW + pad)
            totalContentH = Math.max(flick.height, dockY + bays[bays.length - 1].h + pad)
        }

        // Enrich edges with bounding boxes, logical column indices, and zone metadata.
        var positionedEdges = []
        for (var e = 0; e < rawEdges.length; ++e) {
            var re = rawEdges[e]
            var sr = rectById[re.srcNodeId]
            var dr = rectById[re.dstNodeId]
            if (!sr || !dr) continue
            positionedEdges.push({
                id: re.id,
                srcNodeId: re.srcNodeId,
                dstNodeId: re.dstNodeId,
                srcCol: colById[re.srcNodeId] !== undefined ? colById[re.srcNodeId] : 0,
                dstCol: colById[re.dstNodeId] !== undefined ? colById[re.dstNodeId] : 0,
                srcZone: zoneById[re.srcNodeId] || "agents",
                dstZone: zoneById[re.dstNodeId] || "gpu",
                agentsAtBottom: bottomMode,
                kind: re.kind,
                label: re.label,
                activeNow: re.activeNow,
                intensity: re.intensity,
                srcX: sr.x, srcY: sr.y, srcW: sr.w, srcH: sr.h,
                dstX: dr.x, dstY: dr.y, dstW: dr.w, dstH: dr.h
            })
        }

        computedLayout = {
            bays: bays,
            nodes: positionedNodes,
            edges: positionedEdges,
            contentWidth: totalContentW,
            contentHeight: totalContentH
        }
    }

    Connections {
        target: backend
        function onStateChanged() { root.recomputeLayout() }
        function onSettingsChanged() { root.recomputeLayout() }
    }
    Connections {
        target: translator
        function onChanged() { root.recomputeLayout() }
    }
    Component.onCompleted: recomputeLayout()

    Rectangle {
        anchors.fill: parent
        color: theme.background
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        bottomMargin: 44
        contentWidth: root.computedLayout.contentWidth * root.zoomLevel
        contentHeight: root.computedLayout.contentHeight * root.zoomLevel
        boundsBehavior: Flickable.StopAtBounds

        onWidthChanged: root.recomputeLayout()
        onHeightChanged: root.recomputeLayout()

        Item {
            id: stage
            width: root.computedLayout.contentWidth
            height: root.computedLayout.contentHeight
            scale: root.zoomLevel
            transformOrigin: Item.TopLeft

            // Subtle dot grid backdrop.
            Canvas {
                anchors.fill: parent
                z: 0
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.fillStyle = theme.border
                    ctx.globalAlpha = 0.25
                    var step = 28
                    for (var x = step; x < width; x += step) {
                        for (var y = step; y < height; y += step) {
                            ctx.fillRect(x, y, 1.5, 1.5)
                        }
                    }
                }
                Connections {
                    target: theme
                    function onChanged() { parent.requestPaint() }
                }
            }

            // Click empty space to hit-test edges or clear selection.
            MouseArea {
                anchors.fill: parent
                z: 2
                hoverEnabled: true
                onPositionChanged: (mouse) => {
                    edgeCanvas.hoveredEdgeId = edgeCanvas.hitTest(mouse.x, mouse.y)
                }
                onExited: edgeCanvas.hoveredEdgeId = ""
                onClicked: (mouse) => {
                    var hit = edgeCanvas.hitTest(mouse.x, mouse.y)
                    if (hit !== "")
                        backend.selectEdge(hit)
                    else
                        backend.clearSelection()
                }
                onWheel: (wheel) => {
                    if (wheel.modifiers & Qt.ControlModifier) {
                        var delta = wheel.angleDelta.y > 0 ? 0.1 : -0.1
                        root.zoomLevel = Math.max(0.65, Math.min(1.6, root.zoomLevel + delta))
                        wheel.accepted = true
                    } else {
                        wheel.accepted = false
                    }
                }
            }

            // Bay frames (Agents lane + each physical GPU bay).
            Repeater {
                model: root.computedLayout.bays
                delegate: Rectangle {
                    required property var modelData
                    x: modelData.x
                    y: modelData.y
                    width: modelData.w
                    height: modelData.h
                    z: 3
                    radius: Math.min(10, Math.max(0, theme.radius))
                    color: Qt.rgba(Qt.color(theme.surface).r, Qt.color(theme.surface).g, Qt.color(theme.surface).b, 0.58)
                    border.width: 1
                    border.color: modelData.kind === "gpu" ? Qt.rgba(Qt.color(theme.accent).r, Qt.color(theme.accent).g, Qt.color(theme.accent).b, 0.35) : theme.border

                    ColumnLayout {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 12
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Text {
                                Layout.fillWidth: true
                                text: modelData.title
                                color: theme.foreground
                                font.pixelSize: 12
                                font.weight: Font.Bold
                                elide: Text.ElideRight
                            }

                            Text {
                                text: modelData.subtitle
                                color: modelData.kind === "gpu" ? theme.accent : theme.muted
                                font.pixelSize: 11
                                font.family: "monospace"
                            }
                        }

                        // Per-GPU telemetry strip + stacked VRAM bar.
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: modelData.kind === "gpu" && modelData.gpu !== null
                            spacing: 4

                            RowLayout {
                                id: gpuMetaRow
                                Layout.fillWidth: true
                                spacing: 10
                                readonly property var g: modelData.gpu || ({})
                                Text {
                                    text: "SM " + (gpuMetaRow.g.gpuUtil || 0) + "%"
                                    color: (gpuMetaRow.g.gpuUtil || 0) > 20 ? theme.cyan : theme.muted
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                }
                                Text {
                                    text: (gpuMetaRow.g.tempC || 0) + "°C"
                                    color: (gpuMetaRow.g.tempC || 0) > 78 ? theme.red : theme.muted
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                }
                                Text {
                                    visible: (gpuMetaRow.g.powerW || 0) > 0
                                    text: Math.round(gpuMetaRow.g.powerW || 0) + "W"
                                    color: theme.muted
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                }
                                Item { Layout.fillWidth: true }
                                Text {
                                    text: Math.round((gpuMetaRow.g.vramRatio || 0) * 100) + "% VRAM"
                                    color: theme.muted
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                }
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                height: 7
                                radius: Math.min(3, Math.max(0, theme.radius))
                                color: theme.background
                                clip: true

                                Row {
                                    anchors.fill: parent
                                    spacing: 1
                                    Repeater {
                                        model: (modelData.gpu && modelData.gpu.segments) ? modelData.gpu.segments : []
                                        delegate: Rectangle {
                                            required property var modelData
                                            height: parent.height
                                            width: Math.max(3, parent.width * (modelData.ratio || 0))
                                            color: {
                                                if (modelData.role === "server") return theme.accent
                                                if (modelData.role === "compute") return theme.cyan
                                                if (modelData.role === "agent") return theme.green
                                                return theme.muted
                                            }
                                            opacity: modelData.role === "desktop" ? 0.35 : 0.9
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Free VRAM unallocated space indicator inside GPU bays.
                    Rectangle {
                        visible: modelData.kind === "gpu" && modelData.freeBox !== null
                        x: modelData.freeBox ? modelData.freeBox.x : 0
                        y: modelData.freeBox ? modelData.freeBox.y : 0
                        width: modelData.freeBox ? modelData.freeBox.w : 0
                        height: modelData.freeBox ? modelData.freeBox.h : 0
                        radius: Math.min(6, Math.max(0, theme.radius))
                        color: Qt.rgba(Qt.color(theme.background).r, Qt.color(theme.background).g, Qt.color(theme.background).b, 0.35)
                        border.width: 1
                        border.color: Qt.rgba(Qt.color(theme.border).r, Qt.color(theme.border).g, Qt.color(theme.border).b, 0.45)

                        Text {
                            anchors.centerIn: parent
                            text: modelData.freeBox ? modelData.freeBox.text : ""
                            color: theme.muted
                            opacity: 0.72
                            font.pixelSize: 11
                            font.family: "monospace"
                        }
                    }
                }
            }

            // Bezier directed traffic & spawn edges layer (drawn above cards so paths stay uninterrupted).
            EdgeCanvas {
                id: edgeCanvas
                anchors.fill: parent
                z: 16
                edges: root.computedLayout.edges
                selectedEdgeId: backend.selectedEdgeId
                accentColor: theme.accent
                cyanColor: theme.cyan
                greenColor: theme.green
                mutedColor: theme.muted
                surfaceColor: theme.surface
                foregroundColor: theme.foreground

                NumberAnimation on pulsePhase {
                    from: 0.0
                    to: 1.0
                    duration: 1600
                    loops: Animation.Infinite
                    running: !backend.paused && backend.activeEdgeCount > 0
                }
            }

            // Process & model cards.
            Repeater {
                model: root.computedLayout.nodes
                delegate: NodeCard {
                    required property var modelData
                    x: modelData.x
                    y: modelData.y
                    width: modelData.w
                    allocatedHeight: modelData.h
                    vramShareRatio: modelData.vramShare !== undefined ? modelData.vramShare : -1.0
                    z: backend.selectedNodeId === modelData.data.id ? 13 : 10
                    nodeData: modelData.data
                    selected: backend.selectedNodeId === modelData.data.id
                    onClicked: (nid) => backend.selectNode(nid)
                    onDragDelta: (nid, dx, dy) => root.nudgeNode(nid, dx, dy)
                }
            }
        }
    }

    // Floating bottom-left status/helper chips: desktop GPU bucket + NVML notice + Fit button.
    RowLayout {
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 12
        spacing: 8
        z: 20

        Rectangle {
            visible: !backend.nvmlAvailable
            implicitWidth: nvmlWarn.implicitWidth + 16
            implicitHeight: 26
            radius: Math.min(4, Math.max(0, theme.radius))
            color: theme.surfaceRaised
            border.width: 1
            border.color: theme.yellow
            Text {
                id: nvmlWarn
                anchors.centerIn: parent
                text: backend.nvmlStatus
                color: theme.yellow
                font.pixelSize: 11
            }
        }

        Rectangle {
            visible: backend.desktopNodes.length > 0
            implicitWidth: deskLbl.implicitWidth + 16
            implicitHeight: 26
            radius: Math.min(4, Math.max(0, theme.radius))
            color: backend.showDesktop ? Qt.rgba(Qt.color(theme.accent).r, Qt.color(theme.accent).g, Qt.color(theme.accent).b, 0.2) : theme.surface
            border.width: 1
            border.color: backend.showDesktop ? theme.accent : theme.border

            Text {
                id: deskLbl
                anchors.centerIn: parent
                text: backend.showDesktop
                    ? qsTr("Hide desktop GPUs (%1)").arg(backend.desktopNodes.length)
                    : qsTr("Desktop GPUs hidden (%1)").arg(backend.desktopNodes.length)
                color: backend.showDesktop ? theme.accent : theme.muted
                font.pixelSize: 11
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: backend.setShowDesktop(!backend.showDesktop)
            }
        }

        Rectangle {
            implicitWidth: fitLbl.implicitWidth + 14
            implicitHeight: 26
            radius: Math.min(4, Math.max(0, theme.radius))
            color: theme.surface
            border.width: 1
            border.color: theme.border
            Text {
                id: fitLbl
                anchors.centerIn: parent
                text: qsTr("Reset Layout (F)")
                color: theme.muted
                font.pixelSize: 11
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: root.resetLayout()
            }
        }
    }
}
