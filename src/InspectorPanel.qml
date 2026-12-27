import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: panel
    color: theme.surface
    border.width: 0

    property bool showRawPayload: false
    property bool showSystemPrompt: false
    property bool showThinking: true
    property bool showAddProxy: false
    property int killArmedPid: 0

    Timer {
        id: killArmTimer
        interval: 4500
        repeat: false
        onTriggered: panel.killArmedPid = 0
    }

    Connections {
        target: backend
        function onSelectionChanged() {
            if (panel.killArmedPid !== 0 && backend.selectedNode.pid !== panel.killArmedPid) {
                panel.killArmedPid = 0
                killArmTimer.stop()
            }
        }
    }

    // Left divider line.
    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 1
        color: theme.border
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 1
        spacing: 0

        // Segmented header tabs: Inspect | Prompts & Responses.
        Rectangle {
            Layout.fillWidth: true
            height: 40
            color: theme.background

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                spacing: 6

                Repeater {
                    model: [
                        { idx: 0, label: qsTr("Inspect (1)") },
                        { idx: 1, label: qsTr("Prompts & Responses (%1)").arg(backend.exchangeCount) }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        Layout.fillWidth: true
                        height: 28
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: backend.inspectorTab === modelData.idx ? theme.surfaceRaised : "transparent"
                        border.width: backend.inspectorTab === modelData.idx ? 1 : 0
                        border.color: theme.accent

                        Text {
                            anchors.centerIn: parent
                            text: modelData.label
                            color: backend.inspectorTab === modelData.idx ? theme.foreground : theme.muted
                            font.pixelSize: 11
                            font.weight: backend.inspectorTab === modelData.idx ? Font.DemiBold : Font.Normal
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.setInspectorTab(modelData.idx)
                        }
                    }
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: theme.border
            }
        }

        // TAB 0: Node / Edge Inspector.
        Flickable {
            visible: backend.inspectorTab === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: width
            contentHeight: inspectCol.implicitHeight + 24
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: inspectCol
                width: parent.width - 24
                x: 12
                y: 12
                spacing: 12

                // Selected Node view.
                ColumnLayout {
                    id: nodeSection
                    Layout.fillWidth: true
                    visible: backend.selectedNodeId !== "" && backend.selectedNode.id !== undefined
                    spacing: 10
                    readonly property var n: backend.selectedNode

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            Layout.fillWidth: true
                            text: nodeSection.n.name || ""
                            color: theme.foreground
                            font.pixelSize: 16
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                        }
                        Rectangle {
                            implicitWidth: rLbl.implicitWidth + 12
                            implicitHeight: 20
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: theme.surfaceRaised
                            border.width: 1
                            border.color: theme.accent
                            Text {
                                id: rLbl
                                anchors.centerIn: parent
                                text: (nodeSection.n.role || "").toUpperCase()
                                color: theme.accent
                                font.pixelSize: 10
                                font.weight: Font.Bold
                            }
                        }
                    }

                    // Process cleanup actions (SIGTERM + two-step armed SIGKILL).
                    RowLayout {
                        Layout.fillWidth: true
                        visible: !!(nodeSection.n.alive && (nodeSection.n.pid || 0) > 1)
                        spacing: 6
                        readonly property bool armed: panel.killArmedPid === (nodeSection.n.pid || -1)

                        Rectangle {
                            visible: !parent.armed
                            Layout.fillWidth: true
                            height: 28
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: theme.background
                            border.width: 1
                            border.color: theme.border
                            Text {
                                anchors.centerIn: parent
                                text: qsTr("SIGTERM")
                                color: theme.foreground
                                font.pixelSize: 11
                                font.family: "monospace"
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: backend.killProcess(nodeSection.n.pid, false)
                            }
                        }

                        Rectangle {
                            visible: !parent.armed
                            Layout.fillWidth: true
                            height: 28
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: Qt.rgba(Qt.color(theme.red).r, Qt.color(theme.red).g, Qt.color(theme.red).b, 0.14)
                            border.width: 1
                            border.color: theme.red
                            Text {
                                anchors.centerIn: parent
                                text: qsTr("SIGKILL (Free VRAM)")
                                color: theme.red
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                font.family: "monospace"
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    panel.killArmedPid = nodeSection.n.pid
                                    killArmTimer.restart()
                                }
                            }
                        }

                        Rectangle {
                            visible: parent.armed
                            Layout.fillWidth: true
                            height: 28
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: theme.red
                            Text {
                                anchors.centerIn: parent
                                text: qsTr("Confirm SIGKILL PID %1").arg(nodeSection.n.pid || 0)
                                color: "#ffffff"
                                font.pixelSize: 11
                                font.weight: Font.Bold
                                font.family: "monospace"
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    killArmTimer.stop()
                                    panel.killArmedPid = 0
                                    backend.killProcess(nodeSection.n.pid, true)
                                }
                            }
                        }

                        Rectangle {
                            visible: parent.armed
                            implicitWidth: cancelKillTxt.implicitWidth + 16
                            height: 28
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: theme.background
                            border.width: 1
                            border.color: theme.border
                            Text {
                                id: cancelKillTxt
                                anchors.centerIn: parent
                                text: qsTr("Cancel")
                                color: theme.muted
                                font.pixelSize: 11
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    killArmTimer.stop()
                                    panel.killArmedPid = 0
                                }
                            }
                        }
                    }

                    // Key metrics grid.
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 8
                        rowSpacing: 6

                        Repeater {
                            model: [
                                { k: qsTr("PID / PPID"), v: (nodeSection.n.pid || 0) + " / " + (nodeSection.n.ppid || 0) },
                                { k: qsTr("GPU"), v: (nodeSection.n.gpuIndices && nodeSection.n.gpuIndices.length > 1)
                                                     ? ("GPU " + nodeSection.n.gpuIndices.join(" + "))
                                                     : ((nodeSection.n.gpuIndex >= 0) ? ("GPU " + nodeSection.n.gpuIndex) : qsTr("CPU / Host")) },
                                { k: qsTr("VRAM"), v: nodeSection.n.vramText || "0 B" },
                                { k: qsTr("SM / CPU"), v: (nodeSection.n.smUtil || 0) + "% / " + Math.round(nodeSection.n.cpuPercent || 0) + "%" },
                                { k: qsTr("Host RAM"), v: nodeSection.n.rssText || "0 B" },
                                { k: qsTr("Systemd Unit"), v: nodeSection.n.systemdUnit || "—" }
                            ]
                            delegate: Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                implicitHeight: 40
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: theme.border
                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 6
                                    spacing: 1
                                    Text { text: modelData.k; color: theme.muted; font.pixelSize: 9 }
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.v
                                        color: theme.foreground
                                        font.pixelSize: 11
                                        font.family: "monospace"
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }
                    }

                    // Per-GPU breakdown when a single process spans multiple GPUs.
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: !!(nodeSection.n.gpuAllocations && nodeSection.n.gpuAllocations.length > 1)
                        spacing: 4
                        Text { text: qsTr("Per-GPU Split"); color: theme.muted; font.pixelSize: 11; font.weight: Font.DemiBold }
                        Repeater {
                            model: nodeSection.n.gpuAllocations || []
                            delegate: Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                height: 26
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: theme.border
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 8
                                    spacing: 8
                                    Text {
                                        text: "GPU " + modelData.gpuIndex
                                        color: theme.cyan
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                        font.family: "monospace"
                                    }
                                    Text {
                                        text: modelData.vramText || "0 B"
                                        color: theme.foreground
                                        font.pixelSize: 11
                                        font.family: "monospace"
                                    }
                                    Item { Layout.fillWidth: true }
                                    Text {
                                        text: "SM " + (modelData.smUtil || 0) + "% · MEM " + (modelData.gpuMemUtil || 0) + "%"
                                        color: (modelData.smUtil || 0) >= 15 ? theme.accent : theme.muted
                                        font.pixelSize: 10
                                        font.family: "monospace"
                                    }
                                }
                            }
                        }
                    }

                    // Host RAM breakdown & Disk I/O attribution.
                    Rectangle {
                        Layout.fillWidth: true
                        visible: !!(nodeSection.n.rssAnonText || nodeSection.n.rssFileText || nodeSection.n.ioReadText || nodeSection.n.ioWriteText || (nodeSection.n.driveNames && nodeSection.n.driveNames.length > 0))
                        implicitHeight: ramIoCol.implicitHeight + 12
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: theme.background
                        border.width: 1
                        border.color: theme.border
                        ColumnLayout {
                            id: ramIoCol
                            anchors.fill: parent
                            anchors.margins: 7
                            spacing: 3
                            Text {
                                text: qsTr("Memory & Disk I/O")
                                color: theme.muted
                                font.pixelSize: 9
                                font.weight: Font.DemiBold
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                visible: !!(nodeSection.n.rssAnonText || nodeSection.n.rssFileText || nodeSection.n.swapText)
                                Text { visible: !!nodeSection.n.rssAnonText; text: "Anon " + (nodeSection.n.rssAnonText || ""); color: theme.accent; font.pixelSize: 10; font.family: "monospace" }
                                Text { visible: !!nodeSection.n.rssFileText; text: "mmap " + (nodeSection.n.rssFileText || ""); color: theme.cyan; font.pixelSize: 10; font.family: "monospace" }
                                Text { visible: !!nodeSection.n.swapText; text: "Swap " + (nodeSection.n.swapText || ""); color: theme.yellow; font.pixelSize: 10; font.family: "monospace" }
                                Item { Layout.fillWidth: true }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                visible: !!(nodeSection.n.ioReadText || nodeSection.n.ioWriteText || (nodeSection.n.driveNames && nodeSection.n.driveNames.length > 0))
                                Text {
                                    text: "R " + (nodeSection.n.ioReadText || "0 B/s") + " · W " + (nodeSection.n.ioWriteText || "0 B/s")
                                    color: nodeSection.n.ioReadText ? theme.cyan : theme.muted
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                }
                                Item { Layout.fillWidth: true }
                                Text {
                                    visible: !!(nodeSection.n.driveNames && nodeSection.n.driveNames.length > 0)
                                    text: (nodeSection.n.driveNames || []).join(", ")
                                    color: theme.green
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                }
                            }
                        }
                    }

                    // Detected Models.
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: !!(nodeSection.n.models && nodeSection.n.models.length > 0)
                        spacing: 5
                        Text { text: qsTr("Loaded Models"); color: theme.muted; font.pixelSize: 11; font.weight: Font.DemiBold }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 5
                            Repeater {
                                model: nodeSection.n.models || []
                                delegate: Rectangle {
                                    required property var modelData
                                    implicitWidth: Math.min(inspectCol.width, mTxt.implicitWidth + 14)
                                    implicitHeight: 22
                                    radius: Math.min(4, Math.max(0, theme.radius))
                                    color: theme.surfaceRaised
                                    border.width: 1
                                    border.color: theme.accent
                                    Text {
                                        id: mTxt
                                        anchors.fill: parent
                                        anchors.leftMargin: 7
                                        anchors.rightMargin: 7
                                        text: modelData
                                        color: theme.foreground
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                            }
                        }
                    }

                    // SDK Dynamic Sub-Models (load/unload tracking).
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: !!(nodeSection.n.subModels && nodeSection.n.subModels.length > 0)
                        spacing: 4
                        Text { text: qsTr("Dynamic Sub-Models (SDK)"); color: theme.muted; font.pixelSize: 11; font.weight: Font.DemiBold }
                        Repeater {
                            model: nodeSection.n.subModels || []
                            delegate: Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                height: 28
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: modelData.loaded ? theme.green : theme.border
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 8
                                    spacing: 6
                                    Rectangle {
                                        width: 6; height: 6; radius: 3
                                        color: modelData.loaded ? theme.green : theme.muted
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: modelData.name
                                        color: modelData.loaded ? theme.foreground : theme.muted
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        text: modelData.loaded ? (modelData.vramText || qsTr("LOADED")) : qsTr("UNLOADED")
                                        color: modelData.loaded ? theme.green : theme.muted
                                        font.pixelSize: 10
                                        font.family: "monospace"
                                    }
                                }
                            }
                        }
                    }

                    // Listening Ports + one-click Tap Proxy button.
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: !!(nodeSection.n.ports && nodeSection.n.ports.length > 0)
                        spacing: 5
                        Text { text: qsTr("Listening Ports"); color: theme.muted; font.pixelSize: 11; font.weight: Font.DemiBold }
                        Repeater {
                            model: nodeSection.n.ports || []
                            delegate: Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                height: 30
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: theme.border
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 6
                                    Text {
                                        text: "127.0.0.1:" + modelData
                                        color: theme.cyan
                                        font.pixelSize: 11
                                        font.family: "monospace"
                                    }
                                    Item { Layout.fillWidth: true }
                                    Rectangle {
                                        implicitWidth: tapBtnTxt.implicitWidth + 12
                                        implicitHeight: 20
                                        radius: Math.min(3, Math.max(0, theme.radius))
                                        color: theme.surfaceRaised
                                        border.width: 1
                                        border.color: theme.accent
                                        Text {
                                            id: tapBtnTxt
                                            anchors.centerIn: parent
                                            text: qsTr("Tap Proxy")
                                            color: theme.accent
                                            font.pixelSize: 10
                                        }
                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                var lp = backend.suggestProxyPort(modelData)
                                                backend.addProxy(lp, "127.0.0.1", modelData, nodeSection.n.name)
                                                backend.copyToClipboard("http://127.0.0.1:" + lp, qsTr("Proxy started & URL copied: http://127.0.0.1:%1").arg(lp))
                                                backend.setInspectorTab(1)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    // Callers & Callees jump lists.
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: !!((nodeSection.n.callers && nodeSection.n.callers.length > 0) || (nodeSection.n.callees && nodeSection.n.callees.length > 0))
                        spacing: 5
                        Text { text: qsTr("Connections"); color: theme.muted; font.pixelSize: 11; font.weight: Font.DemiBold }

                        Repeater {
                            model: nodeSection.n.callers || []
                            delegate: Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                height: 28
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: modelData.active ? theme.green : theme.border
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 8
                                    Text { text: "IN ←"; color: theme.green; font.pixelSize: 10; font.family: "monospace" }
                                    Text { Layout.fillWidth: true; text: modelData.name; color: theme.foreground; font.pixelSize: 11; elide: Text.ElideRight }
                                    Text { text: modelData.label || ""; color: theme.muted; font.pixelSize: 10; font.family: "monospace" }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: backend.selectNode(modelData.nodeId)
                                }
                            }
                        }
                        Repeater {
                            model: nodeSection.n.callees || []
                            delegate: Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                height: 28
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: modelData.active ? theme.accent : theme.border
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 8
                                    Text { text: "OUT →"; color: theme.accent; font.pixelSize: 10; font.family: "monospace" }
                                    Text { Layout.fillWidth: true; text: modelData.name; color: theme.foreground; font.pixelSize: 11; elide: Text.ElideRight }
                                    Text { text: modelData.label || ""; color: theme.muted; font.pixelSize: 10; font.family: "monospace" }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: backend.selectNode(modelData.nodeId)
                                }
                            }
                        }
                    }

                    // Command line box.
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: !!nodeSection.n.cmdline
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            Text { text: qsTr("Command Line"); color: theme.muted; font.pixelSize: 11; font.weight: Font.DemiBold }
                            Item { Layout.fillWidth: true }
                            Text {
                                text: qsTr("Copy")
                                color: theme.accent
                                font.pixelSize: 10
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: backend.copyToClipboard(nodeSection.n.cmdline)
                                }
                            }
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: cmdTxt.implicitHeight + 14
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: theme.background
                            border.width: 1
                            border.color: theme.border
                            Text {
                                id: cmdTxt
                                anchors.fill: parent
                                anchors.margins: 7
                                text: nodeSection.n.cmdline || ""
                                color: theme.muted
                                font.pixelSize: 10
                                font.family: "monospace"
                                wrapMode: Text.WrapAnywhere
                            }
                        }
                    }
                }

                // Selected Edge view.
                ColumnLayout {
                    id: edgeSection
                    Layout.fillWidth: true
                    visible: backend.selectedEdgeId !== "" && backend.selectedEdge.id !== undefined
                    spacing: 10
                    readonly property var e: backend.selectedEdge

                    Text {
                        Layout.fillWidth: true
                        text: (edgeSection.e.srcName || "") + " → " + (edgeSection.e.dstName || "")
                        color: theme.foreground
                        font.pixelSize: 15
                        font.weight: Font.Bold
                        wrapMode: Text.Wrap
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Button {
                            text: qsTr("Inspect Caller")
                            Material.roundedScale: theme.radius
                            onClicked: backend.selectNode(edgeSection.e.srcNodeId)
                        }
                        Button {
                            text: qsTr("Inspect Target")
                            Material.roundedScale: theme.radius
                            onClicked: backend.selectNode(edgeSection.e.dstNodeId)
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: edgeMeta.implicitHeight + 14
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: theme.background
                        border.width: 1
                        border.color: theme.border
                        ColumnLayout {
                            id: edgeMeta
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 4
                            Text { text: qsTr("Kind: %1  ·  Port: %2").arg(edgeSection.e.kind || "").arg(edgeSection.e.port || 0); color: theme.foreground; font.pixelSize: 11; font.family: "monospace" }
                            Text { text: qsTr("Throughput: %1  ·  Total: %2").arg(edgeSection.e.rateText || "idle").arg(edgeSection.e.totalBytesText || "0 B"); color: theme.cyan; font.pixelSize: 11; font.family: "monospace" }
                            Text { visible: !!edgeSection.e.lastPath; text: qsTr("Last endpoint: %1").arg(edgeSection.e.lastPath || ""); color: theme.muted; font.pixelSize: 11; font.family: "monospace" }
                            Text { visible: !!edgeSection.e.lastModel; text: qsTr("Last model: %1").arg(edgeSection.e.lastModel || ""); color: theme.accent; font.pixelSize: 11 }
                        }
                    }

                    Button {
                        visible: !!edgeSection.e.lastExchangeId
                        Layout.fillWidth: true
                        highlighted: true
                        Material.roundedScale: theme.radius
                        text: qsTr("View Latest Prompt & Response")
                        onClicked: backend.selectExchange(edgeSection.e.lastExchangeId)
                    }
                }

                // Empty state overview.
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: backend.selectedNodeId === "" && backend.selectedEdgeId === ""
                    spacing: 10

                    Text {
                        text: qsTr("Select a process, edge, or timeline bar")
                        color: theme.foreground
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                    }
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("Click any model server, training job, agent, or connection arrow to inspect loaded weights, ports, and callers. Switch to Prompts & Responses to watch live LLM, TTS, and diffusion payloads.")
                        color: theme.muted
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: quickHelpCol.implicitHeight + 16
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: theme.background
                        border.width: 1
                        border.color: theme.border
                        ColumnLayout {
                            id: quickHelpCol
                            anchors.fill: parent
                            anchors.margins: 10
                            spacing: 6
                            Text { text: qsTr("Python SDK Socket"); color: theme.foreground; font.pixelSize: 11; font.weight: Font.DemiBold }
                            Text {
                                Layout.fillWidth: true
                                text: backend.eventSocketPath
                                color: theme.cyan
                                font.pixelSize: 10
                                font.family: "monospace"
                                elide: Text.ElideMiddle
                            }
                            Text {
                                Layout.fillWidth: true
                                text: qsTr("Use sdk/enikk_trace.py in training loops to report dynamic model load/unload events and custom prompts.")
                                color: theme.muted
                                font.pixelSize: 11
                                wrapMode: Text.Wrap
                            }
                            Button {
                                text: qsTr("Copy Python Snippet")
                                Material.roundedScale: theme.radius
                                onClicked: backend.copyToClipboard(backend.pythonSnippet(), qsTr("Copied Python SDK snippet"))
                            }
                        }
                    }
                }
            }
        }

        // TAB 1: Live Prompts & Responses + Capture Controls.
        ColumnLayout {
            visible: backend.inspectorTab === 1
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Capture status & proxy setup strip.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: captureCol.implicitHeight + 16
                color: theme.background

                ColumnLayout {
                    id: captureCol
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 6

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Rectangle {
                            width: 8; height: 8; radius: 4
                            color: backend.tapActive ? theme.green : theme.yellow
                        }
                        Text {
                            Layout.fillWidth: true
                            text: backend.tapActive
                                ? qsTr("Loopback HTTP capture active (zero-config)")
                                : backend.tapStatus
                            color: backend.tapActive ? theme.green : theme.yellow
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }
                        Rectangle {
                            visible: !backend.tapActive
                            implicitWidth: retryTxt.implicitWidth + 10
                            implicitHeight: 20
                            radius: Math.min(3, Math.max(0, theme.radius))
                            color: theme.surfaceRaised
                            border.width: 1
                            border.color: theme.border
                            Text { id: retryTxt; anchors.centerIn: parent; text: qsTr("Retry"); color: theme.foreground; font.pixelSize: 10 }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: backend.retryTap() }
                        }
                    }

                    // Explicit privilege setup helper when CAP_NET_RAW is missing.
                    Rectangle {
                        Layout.fillWidth: true
                        visible: backend.tapNeedsPrivilege
                        implicitHeight: setcapRow.implicitHeight + 8
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: theme.surface
                        border.width: 1
                        border.color: theme.yellow
                        RowLayout {
                            id: setcapRow
                            anchors.fill: parent
                            anchors.margins: 5
                            spacing: 6
                            Text {
                                Layout.fillWidth: true
                                text: backend.tapSetupCommand
                                color: theme.foreground
                                font.pixelSize: 10
                                font.family: "monospace"
                                elide: Text.ElideMiddle
                            }
                            Rectangle {
                                implicitWidth: cpCmd.implicitWidth + 10
                                implicitHeight: 20
                                radius: Math.min(3, Math.max(0, theme.radius))
                                color: theme.accent
                                Text { id: cpCmd; anchors.centerIn: parent; text: qsTr("Copy"); color: theme.accentForeground; font.pixelSize: 10; font.weight: Font.Bold }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: backend.copyToClipboard(backend.tapSetupCommand, qsTr("Copied setcap command — run once, then click Retry"))
                                }
                            }
                        }
                    }

                    // Built-in unprivileged Tap Proxy bar.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text {
                            text: qsTr("Tap Proxies: %1").arg(backend.proxies.length)
                            color: theme.muted
                            font.pixelSize: 10
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: panel.showAddProxy ? qsTr("Close") : qsTr("+ Add Proxy")
                            color: theme.accent
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: panel.showAddProxy = !panel.showAddProxy
                            }
                        }
                        Text {
                            visible: backend.exchangeCount > 0
                            text: qsTr("Clear")
                            color: theme.muted
                            font.pixelSize: 10
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: backend.clearExchanges()
                            }
                        }
                    }

                    // Inline add-proxy form.
                    RowLayout {
                        Layout.fillWidth: true
                        visible: panel.showAddProxy
                        spacing: 5
                        TextField {
                            id: listenField
                            Layout.preferredWidth: 72
                            placeholderText: qsTr("Listen")
                            text: "18004"
                            font.pixelSize: 11
                            Material.roundedScale: theme.radius
                        }
                        Text { text: "→"; color: theme.muted }
                        TextField {
                            id: targetField
                            Layout.preferredWidth: 72
                            placeholderText: qsTr("Target")
                            text: "8004"
                            font.pixelSize: 11
                            Material.roundedScale: theme.radius
                        }
                        TextField {
                            id: labelField
                            Layout.fillWidth: true
                            placeholderText: qsTr("Label")
                            text: "llm-server"
                            font.pixelSize: 11
                            Material.roundedScale: theme.radius
                        }
                        Button {
                            text: qsTr("Start")
                            Material.roundedScale: theme.radius
                            onClicked: {
                                backend.addProxy(parseInt(listenField.text), "127.0.0.1", parseInt(targetField.text), labelField.text)
                                panel.showAddProxy = false
                            }
                        }
                    }

                    // Active proxy chips.
                    Flow {
                        Layout.fillWidth: true
                        visible: backend.proxies.length > 0
                        spacing: 4
                        Repeater {
                            model: backend.proxies
                            delegate: Rectangle {
                                required property var modelData
                                implicitWidth: pxRow.implicitWidth + 12
                                implicitHeight: 20
                                radius: Math.min(3, Math.max(0, theme.radius))
                                color: theme.surfaceRaised
                                border.width: 1
                                border.color: modelData.active ? theme.cyan : theme.red
                                RowLayout {
                                    id: pxRow
                                    anchors.centerIn: parent
                                    spacing: 5
                                    Text {
                                        text: ":" + modelData.listenPort + "→:" + modelData.targetPort + " (" + modelData.requestCount + ")"
                                        color: modelData.active ? theme.cyan : theme.red
                                        font.pixelSize: 10
                                        font.family: "monospace"
                                    }
                                    Text {
                                        text: "×"
                                        color: theme.muted
                                        font.pixelSize: 11
                                        MouseArea {
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: backend.removeProxy(modelData.id)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: theme.border }
            }

            // Exchange list (upper half).
            ListView {
                id: exList
                Layout.fillWidth: true
                Layout.preferredHeight: 190
                clip: true
                model: backend.exchanges
                spacing: 1

                Text {
                    anchors.centerIn: parent
                    width: parent.width - 32
                    visible: exList.count === 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: theme.muted
                    font.pixelSize: 12
                    text: qsTr("No prompts captured yet. Enable loopback tap above, add a Tap Proxy for a model port, or send events via sdk/enikk_trace.py.")
                }

                delegate: Rectangle {
                    required property var modelData
                    width: exList.width
                    height: 54
                    readonly property bool isSel: backend.selectedExchange.id === modelData.id
                    color: isSel ? theme.surfaceRaised : theme.surface

                    Rectangle {
                        anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom
                        width: 3
                        color: isSel ? theme.accent : (modelData.statusCode >= 400 ? theme.red : (modelData.completed ? theme.green : theme.cyan))
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 8
                        anchors.topMargin: 5
                        anchors.bottomMargin: 5
                        spacing: 2

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 5
                            Text {
                                Layout.fillWidth: true
                                text: (modelData.srcName || "?") + " → " + (modelData.dstName || "?")
                                color: theme.foreground
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Text {
                                text: modelData.completed ? (modelData.durationMs + " ms") : qsTr("LIVE")
                                color: modelData.completed ? theme.muted : theme.accent
                                font.pixelSize: 10
                                font.family: "monospace"
                            }
                            Text {
                                text: modelData.timeText || ""
                                color: theme.muted
                                font.pixelSize: 10
                                font.family: "monospace"
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Text {
                                text: modelData.model || modelData.path || ""
                                color: theme.cyan
                                font.pixelSize: 10
                                elide: Text.ElideRight
                                Layout.maximumWidth: 160
                            }
                            Text {
                                Layout.fillWidth: true
                                text: (modelData.promptText || "").replace(/\s+/g, " ")
                                color: theme.muted
                                font.pixelSize: 10
                                elide: Text.ElideRight
                            }
                        }
                    }

                    Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: theme.border; opacity: 0.4 }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.selectExchange(modelData.id)
                    }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: theme.border }

            // Detailed Prompt / Thinking / Response reader (lower half).
            Flickable {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: detailCol.implicitHeight + 24
                boundsBehavior: Flickable.StopAtBounds

                ColumnLayout {
                    id: detailCol
                    width: parent.width - 20
                    x: 10
                    y: 10
                    spacing: 8
                    readonly property var ex: backend.selectedExchange
                    visible: !!(detailCol.ex && detailCol.ex.id !== undefined)

                    // Header metadata strip.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Text {
                            Layout.fillWidth: true
                            text: (detailCol.ex.method || "") + " " + (detailCol.ex.path || "")
                            color: theme.foreground
                            font.pixelSize: 11
                            font.weight: Font.Bold
                            font.family: "monospace"
                            elide: Text.ElideRight
                        }
                        Text {
                            text: (detailCol.ex.statusCode || "…") + " · " + (detailCol.ex.source || "")
                            color: (detailCol.ex.statusCode >= 400) ? theme.red : theme.green
                            font.pixelSize: 10
                            font.family: "monospace"
                        }
                        Text {
                            text: panel.showRawPayload ? qsTr("Parsed") : qsTr("Raw")
                            color: theme.accent
                            font.pixelSize: 10
                            font.weight: Font.DemiBold
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: panel.showRawPayload = !panel.showRawPayload
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text { visible: !!detailCol.ex.model; text: detailCol.ex.model || ""; color: theme.accent; font.pixelSize: 11; elide: Text.ElideRight }
                        Text { visible: (detailCol.ex.ttftMs || -1) >= 0; text: "TTFT " + detailCol.ex.ttftMs + "ms"; color: theme.muted; font.pixelSize: 10; font.family: "monospace" }
                        Text {
                            visible: (detailCol.ex.promptTokens || 0) > 0 || (detailCol.ex.completionTokens || 0) > 0
                            text: (detailCol.ex.promptTokens || 0) + "→" + (detailCol.ex.completionTokens || 0) + " tok"
                            color: theme.muted
                            font.pixelSize: 10
                            font.family: "monospace"
                        }
                    }

                    // Parsed conversation view.
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: !panel.showRawPayload
                        spacing: 8

                        // System prompt (collapsible).
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: !!detailCol.ex.systemPrompt
                            spacing: 3
                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    text: (panel.showSystemPrompt ? "▾ " : "▸ ") + qsTr("System Prompt")
                                    color: theme.muted
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: panel.showSystemPrompt = !panel.showSystemPrompt }
                                }
                            }
                            Rectangle {
                                visible: panel.showSystemPrompt
                                Layout.fillWidth: true
                                implicitHeight: sysTxt.implicitHeight + 12
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: theme.border
                                Text {
                                    id: sysTxt
                                    anchors.left: parent.left; anchors.right: parent.right
                                    anchors.margins: 6; y: 6
                                    text: detailCol.ex.systemPrompt || ""
                                    color: theme.muted
                                    font.pixelSize: 11
                                    wrapMode: Text.Wrap
                                }
                            }
                        }

                        // Prompt / Input.
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: !!detailCol.ex.promptText
                            spacing: 3
                            RowLayout {
                                Layout.fillWidth: true
                                Text { text: qsTr("Prompt / Input"); color: theme.cyan; font.pixelSize: 10; font.weight: Font.Bold }
                                Item { Layout.fillWidth: true }
                                Text {
                                    text: qsTr("Copy")
                                    color: theme.muted
                                    font.pixelSize: 10
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: backend.copyToClipboard(detailCol.ex.promptText) }
                                }
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: Math.max(30, prTxt.contentHeight + 14)
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: Qt.rgba(Qt.color(theme.cyan).r, Qt.color(theme.cyan).g, Qt.color(theme.cyan).b, 0.4)
                                TextEdit {
                                    id: prTxt
                                    x: 7; y: 7
                                    width: parent.width - 14
                                    readOnly: true
                                    selectByMouse: true
                                    text: detailCol.ex.promptText || ""
                                    color: theme.foreground
                                    font.pixelSize: 11
                                    wrapMode: TextEdit.Wrap
                                }
                            }
                        }

                        // Thinking / Reasoning (collapsible).
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: !!detailCol.ex.thinkingText
                            spacing: 3
                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    text: (panel.showThinking ? "▾ " : "▸ ") + qsTr("Thinking / Reasoning")
                                    color: theme.magenta
                                    font.pixelSize: 10
                                    font.weight: Font.Bold
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: panel.showThinking = !panel.showThinking }
                                }
                            }
                            Rectangle {
                                visible: panel.showThinking
                                Layout.fillWidth: true
                                implicitHeight: Math.max(30, thTxt.contentHeight + 14)
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: Qt.rgba(Qt.color(theme.magenta).r, Qt.color(theme.magenta).g, Qt.color(theme.magenta).b, 0.4)
                                TextEdit {
                                    id: thTxt
                                    x: 7; y: 7
                                    width: parent.width - 14
                                    readOnly: true
                                    selectByMouse: true
                                    text: detailCol.ex.thinkingText || ""
                                    color: theme.muted
                                    font.pixelSize: 11
                                    wrapMode: TextEdit.Wrap
                                }
                            }
                        }

                        // Assistant Response / Output.
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 3
                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    text: detailCol.ex.completed ? qsTr("Response") : qsTr("Response (streaming…)")
                                    color: theme.green
                                    font.pixelSize: 10
                                    font.weight: Font.Bold
                                }
                                Item { Layout.fillWidth: true }
                                Text {
                                    visible: !!detailCol.ex.responseText
                                    text: qsTr("Copy")
                                    color: theme.muted
                                    font.pixelSize: 10
                                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: backend.copyToClipboard(detailCol.ex.responseText) }
                                }
                            }
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: Math.max(36, rsTxt.contentHeight + 14)
                                radius: Math.min(4, Math.max(0, theme.radius))
                                color: theme.background
                                border.width: 1
                                border.color: Qt.rgba(Qt.color(theme.green).r, Qt.color(theme.green).g, Qt.color(theme.green).b, 0.4)
                                TextEdit {
                                    id: rsTxt
                                    x: 7; y: 7
                                    width: parent.width - 14
                                    readOnly: true
                                    selectByMouse: true
                                    text: detailCol.ex.responseText || (detailCol.ex.completed ? qsTr("(empty body)") : qsTr("Waiting for tokens…"))
                                    color: detailCol.ex.responseText ? theme.foreground : theme.muted
                                    font.pixelSize: 11
                                    wrapMode: TextEdit.Wrap
                                }
                            }
                        }
                    }

                    // Raw HTTP view.
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: panel.showRawPayload
                        spacing: 6
                        Text { text: qsTr("Raw Request"); color: theme.cyan; font.pixelSize: 10; font.weight: Font.Bold }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: Math.max(32, rawReqTxt.contentHeight + 12)
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: theme.background
                            border.width: 1
                            border.color: theme.border
                            TextEdit {
                                id: rawReqTxt
                                x: 6; y: 6
                                width: parent.width - 12
                                readOnly: true; selectByMouse: true
                                text: detailCol.ex.rawRequest || ""
                                color: theme.muted; font.pixelSize: 10; font.family: "monospace"
                                wrapMode: TextEdit.WrapAnywhere
                            }
                        }
                        Text { text: qsTr("Raw Response"); color: theme.green; font.pixelSize: 10; font.weight: Font.Bold }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: Math.max(32, rawResTxt.contentHeight + 12)
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: theme.background
                            border.width: 1
                            border.color: theme.border
                            TextEdit {
                                id: rawResTxt
                                x: 6; y: 6
                                width: parent.width - 12
                                readOnly: true; selectByMouse: true
                                text: detailCol.ex.rawResponse || ""
                                color: theme.muted; font.pixelSize: 10; font.family: "monospace"
                                wrapMode: TextEdit.WrapAnywhere
                            }
                        }
                    }
                }
            }
        }
    }
}
