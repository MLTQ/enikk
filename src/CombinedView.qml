import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Enikk 1.0

// Unified zero-scroll hardware pipeline view:
//   Storage Drives (Left)  ──▶  System RAM & Agents (Center)  ──▶  VRAM-Proportional GPUs (Right)
// Live EdgeCanvas draws animated Drive→Process streaming curves, Process↔Process traffic, and multi-GPU splits.
Item {
    id: root

    property var computed: ({ drives: [], ramBox: null, ramProcs: [], gpuBays: [], gpuNodes: [], edges: [] })

    function recomputeLayout() {
        var drives = backend.drives || []
        var gpus = backend.gpus || []
        var nodes = backend.nodes || []
        var ramList = backend.ramNodes || []
        var rawEdges = backend.edges || []

        var W = Math.max(420, viewport.width)
        var H = Math.max(240, viewport.height)
        var pad = W < 900 ? 8 : 12
        var colGap = W < 900 ? 18 : (W < 1260 ? 24 : 32)
        var bayPad = W < 900 ? 7 : 9
        var innerW = Math.max(360, W - pad * 2)
        var innerH = Math.max(200, H - pad * 2)

        // Allocate horizontal widths across the 3 hardware stages:
        // Storage (~22%) | System RAM & Agents (~24%) | GPU Bays (remaining ~54%, split by VRAM)
        var hasGpus = gpus.length > 0
        var storageW = Math.max(148, Math.min(265, Math.floor(innerW * (hasGpus ? 0.22 : 0.44))))
        var ramW = Math.max(164, Math.min(285, Math.floor(innerW * (hasGpus ? 0.24 : 0.52))))
        var gpusTotalW = hasGpus ? Math.max(gpus.length * 110, innerW - storageW - ramW - (gpus.length + 1) * colGap) : 0
        if (hasGpus && storageW + ramW + gpusTotalW + (gpus.length + 1) * colGap > innerW) {
            var excess = (storageW + ramW + gpusTotalW + (gpus.length + 1) * colGap) - innerW
            storageW = Math.max(120, storageW - Math.ceil(excess * 0.45))
            ramW = Math.max(130, ramW - Math.floor(excess * 0.55))
            gpusTotalW = Math.max(gpus.length * 80, innerW - storageW - ramW - (gpus.length + 1) * colGap)
        }

        var driveRects = {}
        var rectByNodeId = {}
        var colByNodeId = {}
        var gpuSlicesByNodeId = {}

        // 1. Storage Drives Column (col 0)
        var storageX = pad
        var driveItems = []
        var drvHeaderH = 34
        var drvBodyH = Math.max(40, innerH - drvHeaderH - bayPad)
        var drvGap = drives.length > 5 ? 5 : 7
        var drvCardW = Math.max(80, storageW - bayPad * 2)
        var drvCount = drives.length
        if (drvCount > 0) {
            var drvCardH = Math.max(28, Math.floor((drvBodyH - (drvCount - 1) * drvGap) / drvCount))
            var dy = pad + drvHeaderH
            for (var di = 0; di < drvCount; ++di) {
                var d = drives[di]
                var dRect = { x: storageX + bayPad, y: dy, w: drvCardW, h: drvCardH }
                driveItems.push({ drive: d, x: dRect.x, y: dRect.y, w: dRect.w, h: dRect.h })
                driveRects[d.name] = dRect
                dy += drvCardH + drvGap
            }
        }

        // 2. System RAM & Agents Column (col 1)
        var ramX = storageX + storageW + colGap
        var ramSummaryH = innerH < 420 ? 74 : 90
        var ramBox = { x: ramX, y: pad, w: ramW, h: innerH, summaryH: ramSummaryH }

        // Put CPU/Agent nodes + top RAM-holding non-GPU (or heavy-RAM) processes inside the RAM column.
        var gpuNodeIdSet = {}
        for (var gi0 = 0; gi0 < nodes.length; ++gi0) {
            if ((nodes[gi0].gpuAllocations && nodes[gi0].gpuAllocations.length > 0) || nodes[gi0].gpuIndex >= 0)
                gpuNodeIdSet[nodes[gi0].id] = true
        }
        var centerProcs = []
        var seenCenter = {}
        // First include non-GPU ML agents/clients so traffic arrows originate cleanly in col 1.
        for (var ci0 = 0; ci0 < nodes.length; ++ci0) {
            var cn = nodes[ci0]
            if (!gpuNodeIdSet[cn.id]) {
                centerProcs.push(cn)
                seenCenter[cn.id] = true
            }
        }
        // Then fill remaining slots with top host RAM consumers (e.g. non-GPU models loading into RAM).
        for (var ri0 = 0; ri0 < ramList.length; ++ri0) {
            var rn = ramList[ri0]
            if (!seenCenter[rn.id] && !gpuNodeIdSet[rn.id]) {
                centerProcs.push(rn)
                seenCenter[rn.id] = true
            }
        }
        centerProcs.sort(function(a, b) {
            var ba = Math.floor((a.rssBytes || 0) / (64 * 1024 * 1024))
            var bb = Math.floor((b.rssBytes || 0) / (64 * 1024 * 1024))
            if (ba !== bb) return bb - ba
            return (a.pid || 0) - (b.pid || 0)
        })

        var ramBodyTop = pad + ramSummaryH + 6
        var ramBodyH = Math.max(40, innerH - ramSummaryH - bayPad - 6)
        var maxCenter = Math.max(1, Math.min(centerProcs.length, Math.floor((ramBodyH + 4) / 28)))
        var shownCenter = centerProcs.slice(0, maxCenter)
        var ramProcGap = shownCenter.length > 7 ? 4 : 6
        var ramProcW = Math.max(80, ramW - bayPad * 2)
        var ramProcItems = []
        if (shownCenter.length > 0) {
            var pH = Math.max(24, Math.min(62, Math.floor((ramBodyH - (shownCenter.length - 1) * ramProcGap) / shownCenter.length)))
            var py = ramBodyTop
            for (var pi = 0; pi < shownCenter.length; ++pi) {
                var pn = shownCenter[pi]
                var pRect = { x: ramX + bayPad, y: py, w: ramProcW, h: pH }
                ramProcItems.push({ node: pn, x: pRect.x, y: pRect.y, w: pRect.w, h: pRect.h })
                rectByNodeId[pn.id] = pRect
                colByNodeId[pn.id] = 1
                py += pH + ramProcGap
            }
        }

        // 3. VRAM-Proportional GPU Bays (cols 2..2+G-1)
        var gpuBays = []
        var gpuNodesOut = []
        if (hasGpus) {
            var gpuBuckets = {}
            var totalVramAll = 0
            for (var g0 = 0; g0 < gpus.length; ++g0) {
                gpuBuckets[gpus[g0].index] = []
                totalVramAll += Math.max(1, gpus[g0].memTotalBytes || 1)
            }
            for (var ni = 0; ni < nodes.length; ++ni) {
                var nd = nodes[ni]
                var allocs = nd.gpuAllocations || []
                var validAllocs = []
                for (var ai = 0; ai < allocs.length; ++ai) {
                    if (gpuBuckets[allocs[ai].gpuIndex] !== undefined)
                        validAllocs.push(allocs[ai])
                }
                if (validAllocs.length > 0) {
                    for (var va = 0; va < validAllocs.length; ++va) {
                        var al = validAllocs[va]
                        gpuBuckets[al.gpuIndex].push(Object.assign({}, nd, {
                            cardKey: nd.id + "@gpu" + al.gpuIndex,
                            gpuIndex: al.gpuIndex,
                            vramBytes: al.vramBytes,
                            vramText: al.vramText || "",
                            smUtil: al.smUtil || 0,
                            gpuMemUtil: al.gpuMemUtil || 0,
                            smHistory: (al.smHistory && al.smHistory.length > 0) ? al.smHistory : (nd.smHistory || []),
                            memUtilHistory: (al.memUtilHistory && al.memUtilHistory.length > 0) ? al.memUtilHistory : (nd.memUtilHistory || []),
                            statusBadge: al.statusBadge || nd.statusBadge || "IDLE",
                            multiGpuCount: validAllocs.length,
                            isPrimaryGpuSlice: (al.gpuIndex === nd.gpuIndex)
                        }))
                    }
                } else if (nd.gpuIndex >= 0 && gpuBuckets[nd.gpuIndex] !== undefined) {
                    gpuBuckets[nd.gpuIndex].push(Object.assign({}, nd, {
                        cardKey: nd.id + "@gpu" + nd.gpuIndex,
                        multiGpuCount: 1,
                        isPrimaryGpuSlice: true
                    }))
                }
            }

            // Partition gpusTotalW proportionally by total VRAM.
            var minGpuW = Math.min(150, Math.floor(gpusTotalW / gpus.length))
            var rawW = [], deficit = 0, surplus = 0
            for (var g1 = 0; g1 < gpus.length; ++g1) {
                var wEx = gpusTotalW * (Math.max(1, gpus[g1].memTotalBytes || 1) / totalVramAll)
                rawW.push(wEx)
                if (wEx < minGpuW) deficit += (minGpuW - wEx)
                else surplus += (wEx - minGpuW)
            }
            var gpuWidths = []
            var allocW = 0
            for (var g2 = 0; g2 < gpus.length; ++g2) {
                var bw = rawW[g2]
                if (bw < minGpuW) bw = minGpuW
                else if (deficit > 0 && surplus > 0) bw -= deficit * ((bw - minGpuW) / surplus)
                var rw = (g2 === gpus.length - 1) ? (gpusTotalW - allocW) : Math.round(bw)
                gpuWidths.push(Math.max(80, rw))
                allocW += gpuWidths[g2]
            }

            var curX = ramX + ramW + colGap
            var bayHeaderH = H < 520 ? 54 : 60
            for (var g3 = 0; g3 < gpus.length; ++g3) {
                var gpu = gpus[g3]
                var bW = gpuWidths[g3]
                var cW = Math.max(60, bW - bayPad * 2)
                var bucket = gpuBuckets[gpu.index] || []
                bucket.sort(function(a, b) {
                    var ba = Math.floor((a.vramBytes || 0) / (64 * 1024 * 1024))
                    var bb = Math.floor((b.vramBytes || 0) / (64 * 1024 * 1024))
                    if (ba !== bb) return bb - ba
                    return (a.pid || 0) - (b.pid || 0)
                })

                var usableH = Math.max(60, innerH - bayHeaderH - bayPad)
                var gGap = bucket.length > 4 ? 5 : 7
                var availCardsH = Math.max(32, usableH - Math.max(0, bucket.length - 1) * gGap)
                var gpuTotal = Math.max(1, gpu.memTotalBytes || 1)
                var minCap = bucket.length > 0 ? Math.min(54, Math.max(24, Math.floor(availCardsH / bucket.length))) : 40

                var hs = [], mins = [], shares = [], sumH = 0
                for (var bi = 0; bi < bucket.length; ++bi) {
                    var gn = bucket[bi]
                    var sh = Math.max(0, Math.min(1.0, (gn.vramBytes || 0) / gpuTotal))
                    shares.push(sh)
                    var mh = Math.min(minCap, (gn.models && gn.models.length > 0) ? 72 : 48)
                    mins.push(mh)
                    var hVal = Math.max(mh, Math.round(sh * availCardsH))
                    hs.push(hVal)
                    sumH += hVal
                }
                if (sumH > availCardsH && hs.length > 0) {
                    var slackT = 0
                    for (var s0 = 0; s0 < hs.length; ++s0) slackT += Math.max(0, hs[s0] - mins[s0])
                    var over = sumH - availCardsH
                    if (slackT >= over && slackT > 0) {
                        var ratio = over / slackT
                        for (var s1 = 0; s1 < hs.length; ++s1)
                            hs[s1] = Math.round(hs[s1] - Math.max(0, hs[s1] - mins[s1]) * ratio)
                    } else {
                        var floorH = Math.min(24, Math.max(18, Math.floor(availCardsH / hs.length)))
                        var uScale = availCardsH / sumH
                        var usedG = 0
                        for (var s2 = 0; s2 < hs.length; ++s2) {
                            hs[s2] = (s2 === hs.length - 1) ? Math.max(floorH, availCardsH - usedG) : Math.max(floorH, Math.floor(hs[s2] * uScale))
                            usedG += hs[s2]
                        }
                    }
                }

                var gy = pad + bayHeaderH
                for (var bi2 = 0; bi2 < bucket.length; ++bi2) {
                    var gn2 = bucket[bi2]
                    var gh = hs[bi2]
                    var gRect = { x: curX + bayPad, y: gy, w: cW, h: gh }
                    gpuNodesOut.push({ data: gn2, x: gRect.x, y: gRect.y, w: gRect.w, h: gRect.h, vramShare: shares[bi2] })
                    if (!gpuSlicesByNodeId[gn2.id]) gpuSlicesByNodeId[gn2.id] = []
                    gpuSlicesByNodeId[gn2.id].push({
                        gpuIndex: gpu.index, col: 2 + g3, rect: gRect, pid: gn2.pid || 0,
                        active: !!gn2.activeTraffic || (gn2.smUtil || 0) >= 15
                    })
                    if (gn2.isPrimaryGpuSlice || !rectByNodeId[gn2.id]) {
                        rectByNodeId[gn2.id] = gRect
                        colByNodeId[gn2.id] = 2 + g3
                    }
                    gy += gh + gGap
                }

                var freeH = (pad + innerH - bayPad) - gy
                var freeBytes = Math.max(0, (gpu.memTotalBytes || 0) - (gpu.memUsedBytes || 0))
                var freePct = Math.max(0, Math.min(100, Math.round((freeBytes / gpuTotal) * 100)))
                var shortName = (gpu.name || ("GPU " + gpu.index)).replace("NVIDIA GeForce ", "").replace("NVIDIA ", "")
                gpuBays.push({
                    title: "GPU " + gpu.index + " · " + shortName,
                    subtitle: gpu.memUsedGiB.toLocaleString(Qt.locale(), "f", 1) + " / " + gpu.memTotalGiB.toLocaleString(Qt.locale(), "f", 0) + "G",
                    x: curX, y: pad, w: bW, h: innerH, gpu: gpu,
                    freeBox: freeH >= 24 ? {
                        x: bayPad, y: gy - pad, w: cW, h: freeH,
                        text: qsTr("Free %1G (%2%)").arg((freeBytes / (1024 * 1024 * 1024)).toLocaleString(Qt.locale(), "f", 1)).arg(freePct)
                    } : null
                })
                curX += bW + colGap
            }
        }

        // 4. Build live edges: Drive→Process streaming curves + Process↔Process + Multi-GPU split bridges.
        var edgesOut = []
        // Drive -> Process edges (active disk streaming or primary model drive links).
        for (var ei0 = 0; ei0 < drives.length; ++ei0) {
            var drv = drives[ei0]
            var dR = driveRects[drv.name]
            if (!dR) continue
            var att = drv.attachedNodes || []
            for (var ai0 = 0; ai0 < att.length; ++ai0) {
                var an = att[ai0]
                var dstR = rectByNodeId[an.nodeId]
                if (!dstR) continue
                var isStreaming = !!an.activeIo
                // Keep combined view clean: show top 2 streaming/model links per drive (hover reveals rate pill).
                if (ai0 >= 2) continue
                edgesOut.push({
                    id: "io:" + drv.name + "->" + an.nodeId,
                    srcNodeId: "drive:" + drv.name,
                    dstNodeId: an.nodeId,
                    srcCol: 0,
                    dstCol: colByNodeId[an.nodeId] !== undefined ? colByNodeId[an.nodeId] : 2,
                    srcZone: "drive",
                    dstZone: "gpu",
                    agentsAtBottom: false,
                    kind: isStreaming ? "io" : "spawn",
                    label: isStreaming ? (drv.name + " → " + (an.ioReadText || an.ioWriteText || drv.readRateText)) : "",
                    activeNow: isStreaming,
                    intensity: isStreaming ? 0.85 : 0.30,
                    srcX: dR.x, srcY: dR.y, srcW: dR.w, srcH: dR.h,
                    dstX: dstR.x, dstY: dstR.y, dstW: dstR.w, dstH: dstR.h
                })
            }
        }

        // Process <-> Process traffic edges.
        for (var e = 0; e < rawEdges.length; ++e) {
            var re = rawEdges[e]
            var sr = rectByNodeId[re.srcNodeId]
            var dr = rectByNodeId[re.dstNodeId]
            if (!sr || !dr) continue
            edgesOut.push({
                id: re.id,
                srcNodeId: re.srcNodeId,
                dstNodeId: re.dstNodeId,
                srcCol: colByNodeId[re.srcNodeId] !== undefined ? colByNodeId[re.srcNodeId] : 1,
                dstCol: colByNodeId[re.dstNodeId] !== undefined ? colByNodeId[re.dstNodeId] : 2,
                srcZone: "agents",
                dstZone: "gpu",
                agentsAtBottom: false,
                kind: re.kind,
                label: re.label,
                activeNow: re.activeNow,
                intensity: re.intensity,
                srcX: sr.x, srcY: sr.y, srcW: sr.w, srcH: sr.h,
                dstX: dr.x, dstY: dr.y, dstW: dr.w, dstH: dr.h
            })
        }

        // Multi-GPU split bridges.
        var sks = Object.keys(gpuSlicesByNodeId)
        for (var sk = 0; sk < sks.length; ++sk) {
            var sNid = sks[sk]
            var sList = gpuSlicesByNodeId[sNid]
            if (!sList || sList.length < 2) continue
            sList.sort(function(a, b) { return a.gpuIndex - b.gpuIndex })
            for (var si = 0; si < sList.length - 1; ++si) {
                var sA = sList[si], sB = sList[si + 1]
                edgesOut.push({
                    id: "split:" + sNid + ":" + sA.gpuIndex + "-" + sB.gpuIndex,
                    srcNodeId: sNid, dstNodeId: sNid,
                    srcCol: sA.col, dstCol: sB.col,
                    srcZone: "gpu", dstZone: "gpu",
                    agentsAtBottom: false,
                    kind: "split",
                    label: qsTr("split · PID %1").arg(sA.pid),
                    activeNow: sA.active || sB.active,
                    intensity: (sA.active || sB.active) ? 0.85 : 0.6,
                    srcX: sA.rect.x, srcY: sA.rect.y, srcW: sA.rect.w, srcH: sA.rect.h,
                    dstX: sB.rect.x, dstY: sB.rect.y, dstW: sB.rect.w, dstH: sB.rect.h
                })
            }
        }

        computed = {
            storageBay: { x: storageX, y: pad, w: storageW, h: innerH },
            drives: driveItems,
            ramBox: ramBox,
            ramProcs: ramProcItems,
            gpuBays: gpuBays,
            gpuNodes: gpuNodesOut,
            edges: edgesOut
        }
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

        Item {
            id: viewport
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            onWidthChanged: root.recomputeLayout()
            onHeightChanged: root.recomputeLayout()

            // Click empty space or edges.
            MouseArea {
                anchors.fill: parent
                z: 2
                hoverEnabled: true
                onPositionChanged: (mouse) => { combinedEdgeCanvas.hoveredEdgeId = combinedEdgeCanvas.hitTest(mouse.x, mouse.y) }
                onExited: combinedEdgeCanvas.hoveredEdgeId = ""
                onClicked: (mouse) => {
                    var hit = combinedEdgeCanvas.hitTest(mouse.x, mouse.y)
                    if (hit.indexOf("split:") === 0) {
                        var parts = hit.split(":")
                        if (parts.length >= 3) backend.selectNode(parts[1] + ":" + parts[2])
                    } else if (hit.indexOf("io:") === 0) {
                        var arrowIdx = hit.indexOf("->")
                        if (arrowIdx > 0) backend.selectNode(hit.slice(arrowIdx + 2))
                    } else if (hit !== "") {
                        backend.selectEdge(hit)
                    } else {
                        backend.clearSelection()
                    }
                }
            }

            // STAGE 1: Storage Drives Bay frame.
            Rectangle {
                visible: !!root.computed.storageBay
                x: root.computed.storageBay ? root.computed.storageBay.x : 0
                y: root.computed.storageBay ? root.computed.storageBay.y : 0
                width: root.computed.storageBay ? root.computed.storageBay.w : 0
                height: root.computed.storageBay ? root.computed.storageBay.h : 0
                z: 3
                radius: Math.min(10, Math.max(0, theme.radius))
                color: Qt.rgba(Qt.color(theme.surface).r, Qt.color(theme.surface).g, Qt.color(theme.surface).b, 0.58)
                border.width: 1
                border.color: backend.diskActive
                    ? Qt.rgba(Qt.color(theme.cyan).r, Qt.color(theme.cyan).g, Qt.color(theme.cyan).b, 0.55)
                    : theme.border

                RowLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    anchors.topMargin: 9
                    spacing: 6
                    Text {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: qsTr("Storage")
                        color: theme.foreground
                        font.pixelSize: 12
                        font.weight: Font.Bold
                        elide: Text.ElideRight
                    }
                    Text {
                        text: backend.totalDiskReadText || "0 B/s"
                        color: backend.diskActive ? theme.cyan : theme.muted
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        font.family: "monospace"
                    }
                }
            }

            // Compact Storage Drive cards inside Stage 1.
            Repeater {
                model: root.computed.drives || []
                delegate: Rectangle {
                    id: miniDrv
                    required property var modelData
                    readonly property var d: modelData.drive || ({})
                    readonly property bool isHot: !!d.active
                    readonly property color drvCol: d.isNvme ? theme.cyan : (!d.rotational ? theme.green : theme.accent)
                    readonly property bool isTiny: height < 46

                    x: modelData.x
                    y: modelData.y
                    width: modelData.w
                    height: modelData.h
                    z: 10
                    clip: true
                    radius: Math.min(6, Math.max(0, theme.radius))
                    color: theme.surface
                    border.width: isHot ? 1.3 : 1.0
                    border.color: isHot ? drvCol : theme.border

                    Rectangle {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: 3
                        radius: Math.min(2, Math.max(0, theme.radius))
                        color: miniDrv.drvCol
                        opacity: miniDrv.isHot ? 1.0 : 0.65
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 9
                        anchors.rightMargin: 7
                        anchors.topMargin: miniDrv.isTiny ? 3 : 5
                        anchors.bottomMargin: miniDrv.isTiny ? 3 : 5
                        spacing: 2

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            Text {
                                text: miniDrv.d.name || ""
                                color: miniDrv.drvCol
                                font.pixelSize: 11
                                font.weight: Font.Bold
                                font.family: "monospace"
                            }
                            Text {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: (miniDrv.d.mountLabels && miniDrv.d.mountLabels.length > 0) ? miniDrv.d.mountLabels[0] : (miniDrv.d.transport || "")
                                color: theme.muted
                                font.pixelSize: 9
                                elide: Text.ElideRight
                            }
                            Text {
                                text: miniDrv.d.readRateText || "0 B/s"
                                color: miniDrv.isHot ? theme.cyan : theme.muted
                                font.pixelSize: 10
                                font.weight: Font.DemiBold
                                font.family: "monospace"
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            visible: !miniDrv.isTiny
                            spacing: 5
                            Text {
                                text: (miniDrv.d.busyPct || 0) + "%"
                                color: (miniDrv.d.busyPct || 0) >= 40 ? theme.yellow : theme.muted
                                font.pixelSize: 9
                                font.family: "monospace"
                            }
                            UsageGraph {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.minimumHeight: 14
                                detailed: false
                                primarySeries: miniDrv.d.readHistory || []
                                secondarySeries: miniDrv.d.writeHistory || []
                                primaryColor: theme.cyan
                                secondaryColor: theme.accent
                                gridColor: theme.border
                                mutedColor: theme.muted
                                foregroundColor: theme.foreground
                                backgroundColor: theme.background
                            }
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.setActiveView(1)
                    }
                }
            }

            // STAGE 2: System RAM & Agents Bay frame.
            Rectangle {
                id: combinedRamBay
                visible: !!root.computed.ramBox
                x: root.computed.ramBox ? root.computed.ramBox.x : 0
                y: root.computed.ramBox ? root.computed.ramBox.y : 0
                width: root.computed.ramBox ? root.computed.ramBox.w : 0
                height: root.computed.ramBox ? root.computed.ramBox.h : 0
                z: 3
                radius: Math.min(10, Math.max(0, theme.radius))
                color: Qt.rgba(Qt.color(theme.surface).r, Qt.color(theme.surface).g, Qt.color(theme.surface).b, 0.58)
                border.width: 1
                border.color: theme.border

                readonly property var r: backend.ram || ({})

                ColumnLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 9
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 5
                        Text {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: qsTr("RAM & Agents")
                            color: theme.foreground
                            font.pixelSize: 12
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                        }
                        Text {
                            text: (combinedRamBay.r.usedText || "0 B") + "/" + (combinedRamBay.r.totalText || "")
                            color: theme.accent
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            font.family: "monospace"
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text {
                            text: qsTr("Cache %1").arg(combinedRamBay.r.cacheText || "0 B")
                            color: theme.cyan
                            font.pixelSize: 9
                            font.family: "monospace"
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            visible: (combinedRamBay.r.swapTotalBytes || 0) > 0
                            text: qsTr("Swap %1%").arg(combinedRamBay.r.swapPct || 0)
                            color: theme.muted
                            font.pixelSize: 9
                            font.family: "monospace"
                        }
                    }

                    // Stacked Anon + Page Cache bar.
                    Rectangle {
                        Layout.fillWidth: true
                        height: 6
                        radius: Math.min(3, Math.max(0, theme.radius))
                        color: theme.background
                        clip: true
                        Row {
                            anchors.fill: parent
                            spacing: 1
                            Rectangle { height: parent.height; width: parent.width * Math.min(1.0, combinedRamBay.r.anonRatio || 0); color: theme.accent; opacity: 0.9 }
                            Rectangle { height: parent.height; width: parent.width * Math.min(1.0 - (combinedRamBay.r.anonRatio || 0), combinedRamBay.r.cacheRatio || 0); color: theme.cyan; opacity: 0.78 }
                        }
                    }

                    UsageGraph {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 20
                        detailed: false
                        primarySeries: combinedRamBay.r.usedPctHistory || []
                        secondarySeries: combinedRamBay.r.cachePctHistory || []
                        primaryColor: theme.accent
                        secondaryColor: theme.cyan
                        gridColor: theme.border
                        mutedColor: theme.muted
                        foregroundColor: theme.foreground
                        backgroundColor: theme.background
                    }
                }
            }

            // Compact RAM & Agent Process cards inside Stage 2.
            Repeater {
                model: root.computed.ramProcs || []
                delegate: NodeCard {
                    required property var modelData
                    x: modelData.x
                    y: modelData.y
                    width: modelData.w
                    allocatedHeight: modelData.h
                    vramShareRatio: -1.0
                    z: backend.selectedNodeId === modelData.node.id ? 13 : 10
                    nodeData: modelData.node
                    selected: backend.selectedNodeId === modelData.node.id
                    onClicked: (nid) => backend.selectNode(nid)
                }
            }

            // STAGE 3: VRAM-Proportional GPU Bays.
            Repeater {
                model: root.computed.gpuBays || []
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
                    border.color: Qt.rgba(Qt.color(theme.accent).r, Qt.color(theme.accent).g, Qt.color(theme.accent).b, 0.35)

                    ColumnLayout {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 9
                        anchors.rightMargin: 9
                        anchors.topMargin: 8
                        spacing: 4

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 5
                            Text {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: modelData.title
                                color: theme.foreground
                                font.pixelSize: 11
                                font.weight: Font.Bold
                                elide: Text.ElideRight
                            }
                            Text {
                                text: modelData.subtitle
                                color: theme.accent
                                font.pixelSize: 10
                                font.family: "monospace"
                            }
                        }

                        RowLayout {
                            id: cGpuMeta
                            Layout.fillWidth: true
                            spacing: 6
                            readonly property var g: modelData.gpu || ({})
                            Text { text: "SM " + (cGpuMeta.g.gpuUtil || 0) + "%"; color: (cGpuMeta.g.gpuUtil || 0) > 20 ? theme.cyan : theme.muted; font.pixelSize: 10; font.family: "monospace" }
                            Text { text: (cGpuMeta.g.tempC || 0) + "°"; color: (cGpuMeta.g.tempC || 0) > 78 ? theme.red : theme.muted; font.pixelSize: 10; font.family: "monospace" }
                            Item { Layout.fillWidth: true }
                            Text { text: Math.round((cGpuMeta.g.vramRatio || 0) * 100) + "%"; color: theme.muted; font.pixelSize: 10; font.family: "monospace" }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            height: 6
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
                                        color: modelData.role === "server" ? theme.accent : (modelData.role === "compute" ? theme.cyan : (modelData.role === "agent" ? theme.green : theme.muted))
                                        opacity: modelData.role === "desktop" ? 0.35 : 0.9
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        visible: modelData.freeBox !== null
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
                            width: Math.max(0, parent.width - 8)
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            text: modelData.freeBox ? modelData.freeBox.text : ""
                            color: theme.muted
                            opacity: 0.72
                            font.pixelSize: 10
                            font.family: "monospace"
                        }
                    }
                }
            }

            // GPU Process cards inside Stage 3.
            Repeater {
                model: root.computed.gpuNodes || []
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
                }
            }

            // Unified dataflow arrows drawn above all cards (Drive → Process, Agent → Server, Multi-GPU split).
            EdgeCanvas {
                id: combinedEdgeCanvas
                anchors.fill: parent
                z: 16
                edges: root.computed.edges || []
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
                    running: !backend.paused && (backend.activeEdgeCount > 0 || backend.diskActive)
                }
            }
        }

        // Slim docked footer strip.
        Rectangle {
            Layout.fillWidth: true
            height: 32
            color: theme.background

            Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: theme.border; opacity: 0.45 }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 10

                Text {
                    text: qsTr("Storage → RAM & Agents → GPUs")
                    color: theme.foreground
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                    font.family: "monospace"
                }

                Item { Layout.fillWidth: true }

                Text {
                    text: qsTr("Click any drive to open Storage · Click any card to inspect")
                    color: theme.muted
                    opacity: 0.72
                    font.pixelSize: 10
                }
            }
        }
    }
}
