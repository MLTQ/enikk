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
        recomputeLayout()
    }

    function nudgeNode(nodeId, dx, dy) {
        var next = Object.assign({}, customOffsets)
        var cur = next[nodeId] || { x: 0, y: 0 }
        next[nodeId] = { x: cur.x + dx / zoomLevel, y: cur.y + dy / zoomLevel }
        customOffsets = next
        recomputeLayout()
    }

    function desiredAgentCardHeight(n, cardW) {
        // Stable desired height (invariant to transient traffic spikes).
        var h = 54
        var mc = n.models ? Math.min(2, n.models.length) : 0
        if (mc > 0) h += (cardW >= 240 ? 22 : mc * 20) + 4
        if (n.subModels && n.subModels.length > 0) h += 18
        return h
    }

    function desiredMinGpuCardHeight(n, cardW) {
        var hasModels = n.models && n.models.length > 0
        var hasSub = n.subModels && n.subModels.length > 0
        if (!hasModels && !hasSub)
            return 52
        if (cardW >= 300)
            return hasSub ? 112 : 92
        return 76 + (hasSub ? 18 : 0)
    }

    function recomputeLayout() {
        var gpus = backend.gpus || []
        var nodes = backend.nodes || []
        var rawEdges = backend.edges || []
        var bottomMode = !!backend.agentsAtBottom

        var W = Math.max(320, viewport.width)
        var H = Math.max(220, viewport.height)

        var pad = W < 820 ? 10 : 14
        var colGap = (gpus.length >= 3 && W < 1040) ? 14 : (W < 820 ? 20 : (W < 1200 ? 32 : 42))
        var rowGap = H < 520 ? 20 : 32
        var cardGap = H < 560 ? 6 : 8
        var bayHeaderH = H < 520 ? 56 : 62
        var bayPad = W < 820 ? 8 : 10
        var innerW = Math.max(280, W - pad * 2)
        var innerH = Math.max(190, H - pad * 2)

        var agents = []
        var gpuBuckets = {}
        for (var g = 0; g < gpus.length; ++g)
            gpuBuckets[gpus[g].index] = []

        for (var i = 0; i < nodes.length; ++i) {
            var n = nodes[i]
            var allocs = n.gpuAllocations || []
            var validAllocs = []
            for (var a = 0; a < allocs.length; ++a) {
                if (gpuBuckets[allocs[a].gpuIndex] !== undefined)
                    validAllocs.push(allocs[a])
            }
            if (validAllocs.length > 0) {
                for (var va = 0; va < validAllocs.length; ++va) {
                    var al = validAllocs[va]
                    var sliceNode = Object.assign({}, n, {
                        cardKey: n.id + "@gpu" + al.gpuIndex,
                        gpuIndex: al.gpuIndex,
                        vramBytes: al.vramBytes,
                        vramText: al.vramText || "",
                        smUtil: al.smUtil || 0,
                        gpuMemUtil: al.gpuMemUtil || 0,
                        smHistory: (al.smHistory && al.smHistory.length > 0) ? al.smHistory : (n.smHistory || []),
                        memUtilHistory: (al.memUtilHistory && al.memUtilHistory.length > 0) ? al.memUtilHistory : (n.memUtilHistory || []),
                        statusBadge: al.statusBadge || n.statusBadge || "IDLE",
                        multiGpuCount: validAllocs.length,
                        isPrimaryGpuSlice: (al.gpuIndex === n.gpuIndex)
                    })
                    gpuBuckets[al.gpuIndex].push(sliceNode)
                }
            } else if (n.gpuIndex >= 0 && gpuBuckets[n.gpuIndex] !== undefined) {
                gpuBuckets[n.gpuIndex].push(Object.assign({}, n, {
                    cardKey: n.id + "@gpu" + n.gpuIndex,
                    multiGpuCount: 1,
                    isPrimaryGpuSlice: true
                }))
            } else {
                agents.push(n)
            }
        }

        // Completely stable ordering for Agents & Clients (zero shuffling on traffic ticks).
        agents.sort(function(a, b) {
            var ra = (a.role === "server") ? 0 : 1
            var rb = (b.role === "server") ? 0 : 1
            if (ra !== rb) return ra - rb
            var nc = (a.name || "").toLowerCase().localeCompare((b.name || "").toLowerCase())
            if (nc !== 0) return nc
            return (a.pid || 0) - (b.pid || 0)
        })

        // Partition available GPU width strictly proportional to each GPU's total VRAM,
        // always summing to exact remainingW so the viewport never overflows horizontally.
        function computeGpuWidths(remainingW) {
            var widths = []
            if (gpus.length === 0) return widths
            var totalVramAll = 0
            for (var g0 = 0; g0 < gpus.length; ++g0)
                totalVramAll += Math.max(1, gpus[g0].memTotalBytes || 1)
            var minGpuW = Math.min(176, Math.floor(remainingW / gpus.length))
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
                widths.push(Math.max(80, rounded))
                allocated += widths[g2]
            }
            return widths
        }

        var bays = []
        var positionedNodes = []
        var rectById = {}
        var colById = {}
        var zoneById = {}
        var gpuSlicesByNodeId = {}

        // Fit a grid of agent cards cleanly inside an exact height budget with zero overflow.
        function placeAgentsGrid(dockX, dockY, dockW, dockH, gridCols) {
            var headerH = 34
            var bodyH = Math.max(40, dockH - headerH - bayPad)
            var rows = agents.length > 0 ? Math.ceil(agents.length / gridCols) : 0
            var gapX = gridCols > 3 ? 6 : 8
            var gapY = rows > 8 ? 4 : (rows > 5 ? 6 : 8)
            var gridCardW = Math.max(96, Math.floor((dockW - bayPad * 2 - Math.max(0, gridCols - 1) * gapX) / gridCols))

            var rowHeights = []
            var sumRowH = 0
            for (var r = 0; r < rows; ++r) {
                var rh = 52
                for (var c = 0; c < gridCols; ++c) {
                    var idxA = r * gridCols + c
                    if (idxA < agents.length)
                        rh = Math.max(rh, desiredAgentCardHeight(agents[idxA], gridCardW))
                }
                rowHeights.push(rh)
                sumRowH += rh
            }

            var availRowsH = Math.max(20, bodyH - Math.max(0, rows - 1) * gapY)
            if (rows > 0 && sumRowH > availRowsH) {
                // Compress row heights so every single card fits with 0px scroll.
                // When tightly packed (< 56px/row), use uniform row heights for a crisp visual grid.
                var minRowFloor = Math.min(24, Math.max(16, Math.floor(availRowsH / rows)))
                var uniformMode = (availRowsH / rows) < 56
                var scale = availRowsH / sumRowH
                var used = 0
                for (var r2 = 0; r2 < rows; ++r2) {
                    var target = uniformMode ? Math.floor(availRowsH / rows) : Math.floor(rowHeights[r2] * scale)
                    var scaled = (r2 === rows - 1)
                        ? Math.max(minRowFloor, availRowsH - used)
                        : Math.max(minRowFloor, target)
                    rowHeights[r2] = scaled
                    used += scaled
                }
            }

            var curY = dockY + headerH
            for (var r3 = 0; r3 < rows; ++r3) {
                var rHeight = rowHeights[r3]
                for (var c3 = 0; c3 < gridCols; ++c3) {
                    var idx3 = r3 * gridCols + c3
                    if (idx3 >= agents.length) break
                    var an = agents[idx3]
                    var aOff = customOffsets[an.id] || { x: 0, y: 0 }
                    var ax = dockX + bayPad + c3 * (gridCardW + gapX) + aOff.x
                    var ay = curY + aOff.y
                    positionedNodes.push({ data: an, x: ax, y: ay, w: gridCardW, h: rHeight, vramShare: -1.0 })
                    rectById[an.id] = { x: ax, y: ay, w: gridCardW, h: rHeight }
                    colById[an.id] = c3
                    zoneById[an.id] = "agents"
                }
                curY += rHeight + gapY
            }

            bays.push({
                kind: "agents",
                title: qsTr("Agents & Clients"),
                subtitle: qsTr("%n processes", "", agents.length),
                x: dockX,
                y: dockY,
                w: dockW,
                h: dockH,
                gpu: null,
                freeBox: null
            })
        }

        // Shared GPU bay builder — strictly bounded to targetH so bays never cause vertical scrolling.
        function placeGpuBays(startX, startY, gpuWidths, targetH, colOffset) {
            var curX = startX
            for (var gi = 0; gi < gpus.length; ++gi) {
                var gpu = gpus[gi]
                var bayW = gpuWidths[gi]
                var cardW = Math.max(60, bayW - bayPad * 2)
                var bucket = gpuBuckets[gpu.index] || []

                bucket.sort(function(a, b) {
                    var ba = Math.floor((a.vramBytes || 0) / (64 * 1024 * 1024))
                    var bb = Math.floor((b.vramBytes || 0) / (64 * 1024 * 1024))
                    if (ba !== bb) return bb - ba
                    return (a.pid || 0) - (b.pid || 0)
                })

                var usableH = Math.max(80, targetH - bayHeaderH - bayPad)
                var gpuTotal = Math.max(1, gpu.memTotalBytes || 1)
                var gGap = bucket.length > 5 ? 5 : cardGap
                var totalGaps = Math.max(0, bucket.length - 1) * gGap
                var availForCards = Math.max(40, usableH - totalGaps)
                var hardMinCap = bucket.length > 0 ? Math.max(26, Math.floor(availForCards / bucket.length)) : 40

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
                    var minH = Math.min(hardMinCap, desiredMinGpuCardHeight(gn, cardW))
                    minHeights.push(minH)
                    var propH = Math.round(layoutShare * availForCards)
                    var hVal = Math.max(minH, propH)
                    heights.push(hVal)
                    sumH += hVal
                }

                // Guarantee cards fit strictly inside availForCards with zero vertical overflow.
                if (sumH > availForCards && heights.length > 0) {
                    var slackTotal = 0
                    for (var s0 = 0; s0 < heights.length; ++s0)
                        slackTotal += Math.max(0, heights[s0] - minHeights[s0])
                    var over = sumH - availForCards
                    if (slackTotal >= over && slackTotal > 0) {
                        var ratio = over / slackTotal
                        sumH = 0
                        for (var s1 = 0; s1 < heights.length; ++s1) {
                            var slack = Math.max(0, heights[s1] - minHeights[s1])
                            heights[s1] = Math.round(heights[s1] - slack * ratio)
                            sumH += heights[s1]
                        }
                    } else {
                        var minCardFloor = Math.min(24, Math.max(18, Math.floor(availForCards / heights.length)))
                        var uniformScale = availForCards / sumH
                        var usedG = 0
                        for (var s2 = 0; s2 < heights.length; ++s2) {
                            heights[s2] = (s2 === heights.length - 1)
                                ? Math.max(minCardFloor, availForCards - usedG)
                                : Math.max(minCardFloor, Math.floor(heights[s2] * uniformScale))
                            usedG += heights[s2]
                        }
                    }
                }

                var gy = startY + bayHeaderH
                for (var bi2 = 0; bi2 < bucket.length; ++bi2) {
                    var gn2 = bucket[bi2]
                    var gh = heights[bi2]
                    var gOff = customOffsets[gn2.cardKey || gn2.id] || { x: 0, y: 0 }
                    var gx = curX + bayPad + gOff.x
                    var gny = gy + gOff.y
                    var gRect = { x: gx, y: gny, w: cardW, h: gh }
                    positionedNodes.push({
                        data: gn2,
                        x: gx,
                        y: gny,
                        w: cardW,
                        h: gh,
                        vramShare: shares[bi2]
                    })
                    if (!gpuSlicesByNodeId[gn2.id])
                        gpuSlicesByNodeId[gn2.id] = []
                    gpuSlicesByNodeId[gn2.id].push({
                        gpuIndex: gpu.index,
                        col: gi + colOffset,
                        rect: gRect,
                        pid: gn2.pid || 0,
                        active: !!gn2.activeTraffic || (gn2.smUtil || 0) >= 15
                    })
                    if (gn2.isPrimaryGpuSlice || !rectById[gn2.id]) {
                        rectById[gn2.id] = gRect
                        colById[gn2.id] = gi + colOffset
                        zoneById[gn2.id] = "gpu"
                    }
                    gy += gh + gGap
                }

                var freeH = (startY + targetH - bayPad) - gy
                var freeBytes = Math.max(0, (gpu.memTotalBytes || 0) - (gpu.memUsedBytes || 0))
                var freeGiB = freeBytes / (1024 * 1024 * 1024)
                var freePct = Math.max(0, Math.min(100, Math.round((freeBytes / gpuTotal) * 100)))
                var freeBox = (freeH >= 24) ? {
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
                bays.push({
                    kind: "gpu",
                    title: "GPU " + gpu.index + " · " + shortName,
                    subtitle: gpu.memUsedGiB.toLocaleString(Qt.locale(), "f", 1)
                        + " / " + gpu.memTotalGiB.toLocaleString(Qt.locale(), "f", 1) + " GiB",
                    x: curX,
                    y: startY,
                    w: bayW,
                    h: targetH,
                    gpu: gpu,
                    freeBox: freeBox
                })
                curX += bayW + colGap
            }
        }

        if (!bottomMode && gpus.length > 0) {
            // LEFT MODE: Agents sidebar auto-switches to 2 columns when many agents exist
            // so everything fits inside exact viewport height without scrolling.
            var agentBodyBudget = Math.max(80, innerH - 34 - bayPad)
            var agentCols = 1
            if (agents.length > 0) {
                var perCard1 = (agentBodyBudget - Math.max(0, agents.length - 1) * 5) / agents.length
                if (perCard1 < 44 && innerW >= 720)
                    agentCols = 2
                var rows2 = Math.ceil(agents.length / 2)
                var perCard2 = (agentBodyBudget - Math.max(0, rows2 - 1) * 5) / Math.max(1, rows2)
                if (agentCols === 2 && perCard2 < 34 && innerW >= 1040)
                    agentCols = 3
            }

            var agentFrac = agentCols === 1 ? 0.22 : (agentCols === 2 ? 0.30 : 0.36)
            var agentMinW = agentCols === 1 ? 172 : (agentCols === 2 ? 280 : 370)
            var agentMaxW = agentCols === 1 ? 290 : (agentCols === 2 ? 450 : 560)
            var maxAgentW = Math.max(120, Math.min(Math.floor(innerW * 0.45), innerW - gpus.length * colGap - gpus.length * 120))
            var agentBayW = Math.min(maxAgentW, Math.max(agentMinW, Math.min(agentMaxW, Math.floor(innerW * agentFrac))))
            var remainingW = Math.max(gpus.length * 80, innerW - agentBayW - gpus.length * colGap)
            var gpuWidths = computeGpuWidths(remainingW)

            placeAgentsGrid(pad, pad, agentBayW, innerH, agentCols)
            placeGpuBays(pad + agentBayW + colGap, pad, gpuWidths, innerH, agentCols)
        } else {
            // BOTTOM MODE (or 0-GPU host): GPUs own the top 100% width; Agents fit in compact rows below.
            var fullW = innerW
            var gpuRemainingW = Math.max(gpus.length * 80, fullW - Math.max(0, gpus.length - 1) * colGap)
            var gpuWidthsB = computeGpuWidths(gpuRemainingW)

            var minGridCardW = fullW < 760 ? 148 : 196
            var gridCols = Math.max(2, Math.floor((fullW - bayPad * 2 + 8) / (minGridCardW + 8)))
            if (agents.length > gridCols * 2 && fullW >= 920)
                gridCols = Math.max(gridCols, Math.floor((fullW - bayPad * 2 + 6) / (164 + 6)))

            var rowCount = agents.length > 0 ? Math.ceil(agents.length / gridCols) : 0
            var desiredDockH = 34 + bayPad + rowCount * 58 + Math.max(0, rowCount - 1) * 6
            var maxDockH = gpus.length > 0 ? Math.max(92, Math.floor(innerH * 0.34)) : innerH
            var actualDockH = gpus.length > 0 ? Math.max(76, Math.min(desiredDockH, maxDockH)) : innerH

            var gpuTargetH = gpus.length > 0 ? Math.max(140, innerH - rowGap - actualDockH) : 0
            if (gpus.length > 0)
                placeGpuBays(pad, pad, gpuWidthsB, gpuTargetH, 0)

            var dockY = gpus.length > 0 ? (pad + gpuTargetH + rowGap) : pad
            placeAgentsGrid(pad, dockY, fullW, actualDockH, gridCols)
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

        // Link multi-GPU shards of the same process with a clean dashed split bridge.
        var sliceKeys = Object.keys(gpuSlicesByNodeId)
        for (var sk = 0; sk < sliceKeys.length; ++sk) {
            var sNid = sliceKeys[sk]
            var sList = gpuSlicesByNodeId[sNid]
            if (!sList || sList.length < 2) continue
            sList.sort(function(a, b) { return a.gpuIndex - b.gpuIndex })
            for (var si = 0; si < sList.length - 1; ++si) {
                var sA = sList[si]
                var sB = sList[si + 1]
                var splitActive = sA.active || sB.active
                positionedEdges.push({
                    id: "split:" + sNid + ":" + sA.gpuIndex + "-" + sB.gpuIndex,
                    srcNodeId: sNid,
                    dstNodeId: sNid,
                    srcCol: sA.col,
                    dstCol: sB.col,
                    srcZone: "gpu",
                    dstZone: "gpu",
                    agentsAtBottom: bottomMode,
                    kind: "split",
                    label: qsTr("split · PID %1").arg(sA.pid),
                    activeNow: splitActive,
                    intensity: splitActive ? 0.85 : 0.6,
                    srcX: sA.rect.x, srcY: sA.rect.y, srcW: sA.rect.w, srcH: sA.rect.h,
                    dstX: sB.rect.x, dstY: sB.rect.y, dstW: sB.rect.w, dstH: sB.rect.h
                })
            }
        }

        computedLayout = {
            bays: bays,
            nodes: positionedNodes,
            edges: positionedEdges,
            contentWidth: W,
            contentHeight: H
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

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Zero-scroll adaptive viewport: always fits 100% of bays and cards inside available space.
        Item {
            id: viewport
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            onWidthChanged: root.recomputeLayout()
            onHeightChanged: root.recomputeLayout()

            Item {
                id: stage
                width: viewport.width
                height: viewport.height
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
                    if (hit.indexOf("split:") === 0) {
                        var parts = hit.split(":")
                        if (parts.length >= 3)
                            backend.selectNode(parts[1] + ":" + parts[2])
                    } else if (hit !== "") {
                        backend.selectEdge(hit)
                    } else {
                        backend.clearSelection()
                    }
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
                        anchors.leftMargin: parent.width < 220 ? 8 : 11
                        anchors.rightMargin: parent.width < 220 ? 8 : 11
                        anchors.topMargin: viewport.height < 520 ? 7 : 10
                        spacing: 4

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6

                            Text {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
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
                                spacing: parent.width < 220 ? 6 : 10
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
                                    visible: (gpuMetaRow.g.powerW || 0) > 0 && gpuMetaRow.width >= 185
                                    text: Math.round(gpuMetaRow.g.powerW || 0) + "W"
                                    color: theme.muted
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                }
                                Item { Layout.fillWidth: true }
                                Text {
                                    text: Math.round((gpuMetaRow.g.vramRatio || 0) * 100) + (gpuMetaRow.width < 175 ? "%" : "% VRAM")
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
                            width: Math.max(0, parent.width - 12)
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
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
                    onDragDelta: (nid, dx, dy) => root.nudgeNode(modelData.data.cardKey || nid, dx, dy)
                }
            }
        }
        } // end viewport

        // Slim docked footer strip so desktop GPU toggle and Reset Layout never overlap cards.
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
                    visible: !backend.nvmlAvailable
                    implicitWidth: nvmlWarn.implicitWidth + 14
                    implicitHeight: 22
                    radius: Math.min(4, Math.max(0, theme.radius))
                    color: theme.surfaceRaised
                    border.width: 1
                    border.color: theme.yellow
                    Text {
                        id: nvmlWarn
                        anchors.centerIn: parent
                        text: backend.nvmlStatus
                        color: theme.yellow
                        font.pixelSize: 10
                    }
                }

                Rectangle {
                    visible: backend.desktopNodes.length > 0
                    implicitWidth: deskLbl.implicitWidth + 14
                    implicitHeight: 22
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
                        font.pixelSize: 10
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.setShowDesktop(!backend.showDesktop)
                    }
                }

                Rectangle {
                    implicitWidth: fitLbl.implicitWidth + 12
                    implicitHeight: 22
                    radius: Math.min(4, Math.max(0, theme.radius))
                    color: theme.surface
                    border.width: 1
                    border.color: theme.border
                    Text {
                        id: fitLbl
                        anchors.centerIn: parent
                        text: qsTr("Reset Layout (F)")
                        color: theme.muted
                        font.pixelSize: 10
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.resetLayout()
                    }
                }

                Item { Layout.fillWidth: true }

                Text {
                    text: qsTr("SM% (solid) · Mem BW% (dashed)")
                    color: theme.muted
                    opacity: 0.72
                    font.pixelSize: 10
                    font.family: "monospace"
                }
            }
        }
    }
}
