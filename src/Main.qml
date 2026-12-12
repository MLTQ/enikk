import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Enikk 1.0

ApplicationWindow {
    id: win
    width: 1380
    height: 860
    minimumWidth: 760
    minimumHeight: 500
    visible: true
    title: "Enikk"
    color: theme.background

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool timelineVisible: true
    property bool inspectorVisible: true

    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: backend.togglePause() }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: backend.refreshNow() }
    Shortcut { sequence: "D"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: backend.setShowDesktop(!backend.showDesktop) }
    Shortcut { sequence: "S"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: backend.setShowSpawnEdges(!backend.showSpawnEdges) }
    Shortcut { sequence: "T"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: win.timelineVisible = !win.timelineVisible }
    Shortcut { sequence: "I"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: win.inspectorVisible = !win.inspectorVisible }
    Shortcut { sequence: "L"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: backend.setAgentsAtBottom(!backend.agentsAtBottom) }
    Shortcut { sequence: "F"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: topologyView.resetLayout() }
    Shortcut { sequence: "1"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: { win.inspectorVisible = true; backend.setInspectorTab(0) } }
    Shortcut { sequence: "2"; context: Qt.ApplicationShortcut; enabled: !searchField.activeFocus; onActivated: { win.inspectorVisible = true; backend.setInspectorTab(1) } }
    Shortcut { sequence: "/"; context: Qt.ApplicationShortcut; onActivated: { searchField.forceActiveFocus(); searchField.selectAll() } }
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (win.helpVisible)
                win.helpVisible = false
            else if (searchField.activeFocus) {
                searchField.focus = false
                if (searchField.text !== "")
                    searchField.text = ""
            } else {
                backend.clearSelection()
            }
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top telemetry header bar.
            Rectangle {
                Layout.fillWidth: true
                height: 46
                color: theme.surface

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 12
                    spacing: 10

                    // Brand mark & live indicator.
                    RowLayout {
                        spacing: 8
                        Rectangle {
                            width: 10; height: 10; radius: 5
                            color: backend.paused ? theme.yellow : theme.green
                        }
                        Text {
                            text: "ENIKK"
                            color: theme.foreground
                            font.pixelSize: 14
                            font.weight: Font.Bold
                            font.letterSpacing: 1.4
                        }
                        Rectangle {
                            implicitWidth: stateTxt.implicitWidth + 10
                            implicitHeight: 19
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: backend.paused ? Qt.rgba(Qt.color(theme.yellow).r, Qt.color(theme.yellow).g, Qt.color(theme.yellow).b, 0.2) : theme.background
                            border.width: 1
                            border.color: backend.paused ? theme.yellow : theme.border
                            Text {
                                id: stateTxt
                                anchors.centerIn: parent
                                text: backend.paused ? qsTr("PAUSED") : qsTr("LIVE")
                                color: backend.paused ? theme.yellow : theme.green
                                font.pixelSize: 10
                                font.weight: Font.Bold
                            }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: backend.togglePause() }
                        }
                    }

                    // Compact per-GPU summary pills.
                    Repeater {
                        model: backend.gpus
                        delegate: Rectangle {
                            required property var modelData
                            implicitWidth: gpuPillRow.implicitWidth + 16
                            implicitHeight: 28
                            radius: Math.min(4, Math.max(0, theme.radius))
                            color: theme.background
                            border.width: 1
                            border.color: theme.border

                            RowLayout {
                                id: gpuPillRow
                                anchors.centerIn: parent
                                spacing: 7
                                Text {
                                    text: "GPU" + modelData.index
                                    color: modelData.index % 2 === 0 ? theme.cyan : theme.accent
                                    font.pixelSize: 10
                                    font.weight: Font.Bold
                                    font.family: "monospace"
                                }
                                Text {
                                    readonly property string lang: translator.language
                                    text: {
                                        void(lang)
                                        return modelData.memUsedGiB.toLocaleString(Qt.locale(), "f", 1)
                                            + "/" + modelData.memTotalGiB.toLocaleString(Qt.locale(), "f", 0) + "G"
                                    }
                                    color: theme.foreground
                                    font.pixelSize: 11
                                    font.family: "monospace"
                                }
                                Text {
                                    text: modelData.gpuUtil + "%"
                                    color: modelData.gpuUtil > 25 ? theme.accent : theme.muted
                                    font.pixelSize: 11
                                    font.family: "monospace"
                                }
                                Text {
                                    text: modelData.tempC + "°"
                                    color: modelData.tempC > 78 ? theme.red : theme.muted
                                    font.pixelSize: 10
                                    font.family: "monospace"
                                }
                            }
                        }
                    }

                    // Loopback prompt tap badge (clickable to open Prompts & Setup tab).
                    Rectangle {
                        implicitWidth: tapPillRow.implicitWidth + 14
                        implicitHeight: 28
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: theme.background
                        border.width: 1
                        border.color: backend.tapActive ? theme.green : theme.yellow

                        RowLayout {
                            id: tapPillRow
                            anchors.centerIn: parent
                            spacing: 5
                            Rectangle { width: 6; height: 6; radius: 3; color: backend.tapActive ? theme.green : theme.yellow }
                            Text {
                                text: backend.tapActive ? qsTr("TAP LIVE") : qsTr("TAP: SETUP")
                                color: backend.tapActive ? theme.green : theme.yellow
                                font.pixelSize: 10
                                font.weight: Font.Bold
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.setInspectorTab(1)
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Search filter.
                    TextField {
                        id: searchField
                        Layout.preferredWidth: Math.max(116, Math.min(190, Math.round(win.width * 0.14)))
                        Layout.preferredHeight: 32
                        placeholderText: qsTr("Filter models, PIDs… (/)")
                        font.pixelSize: 11
                        Material.roundedScale: theme.radius
                        onTextChanged: backend.setSearchQuery(text)
                    }

                    // Agents & Clients dock position toggle (Left | Bottom).
                    Rectangle {
                        implicitWidth: layoutToggleRow.implicitWidth + 4
                        implicitHeight: 28
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: theme.background
                        border.width: 1
                        border.color: theme.border

                        RowLayout {
                            id: layoutToggleRow
                            anchors.centerIn: parent
                            spacing: 2

                            Repeater {
                                model: [
                                    { bottom: false, label: qsTr("Left") },
                                    { bottom: true, label: qsTr("Bottom") }
                                ]
                                delegate: Rectangle {
                                    required property var modelData
                                    readonly property bool active: backend.agentsAtBottom === modelData.bottom
                                    implicitWidth: ltTxt.implicitWidth + 12
                                    implicitHeight: 22
                                    radius: Math.min(3, Math.max(0, theme.radius))
                                    color: active ? theme.accent : "transparent"

                                    Text {
                                        id: ltTxt
                                        anchors.centerIn: parent
                                        text: modelData.label
                                        color: active ? theme.accentForeground : theme.muted
                                        font.pixelSize: 10
                                        font.weight: active ? Font.Bold : Font.Normal
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: backend.setAgentsAtBottom(modelData.bottom)
                                    }
                                }
                            }
                        }
                    }

                    // Toggle timeline, inspector & shortcuts sheet.
                    Rectangle {
                        implicitWidth: 28
                        implicitHeight: 28
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: win.timelineVisible ? theme.surfaceRaised : theme.background
                        border.width: 1
                        border.color: win.timelineVisible ? theme.accent : theme.border
                        Text { anchors.centerIn: parent; text: "T"; color: win.timelineVisible ? theme.accent : theme.muted; font.pixelSize: 11; font.family: "monospace"; font.weight: Font.Bold }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.timelineVisible = !win.timelineVisible }
                    }

                    Rectangle {
                        implicitWidth: 28
                        implicitHeight: 28
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: win.inspectorVisible ? theme.surfaceRaised : theme.background
                        border.width: 1
                        border.color: win.inspectorVisible ? theme.accent : theme.border
                        Text { anchors.centerIn: parent; text: "I"; color: win.inspectorVisible ? theme.accent : theme.muted; font.pixelSize: 11; font.family: "monospace"; font.weight: Font.Bold }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.inspectorVisible = !win.inspectorVisible }
                    }

                    Rectangle {
                        implicitWidth: 28
                        implicitHeight: 28
                        radius: Math.min(4, Math.max(0, theme.radius))
                        color: win.helpVisible ? theme.accent : theme.background
                        border.width: 1
                        border.color: theme.border
                        Text { anchors.centerIn: parent; text: "?"; color: win.helpVisible ? theme.accentForeground : theme.foreground; font.pixelSize: 12; font.weight: Font.Bold }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.helpVisible = !win.helpVisible }
                    }
                }

                Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; height: 1; color: theme.border }
            }

            // Main body: Topology + Timeline (left) | Inspector & Prompts (right).
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Left stack: Live Topology Canvas + Collapsible Rolling Timeline.
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    TopologyView {
                        id: topologyView
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                    }

                    // Bottom synchronized rolling timeline dock.
                    Rectangle {
                        visible: win.timelineVisible
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(112, Math.min(164, Math.round(win.height * 0.18)))
                        color: theme.surface

                        Rectangle { anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; height: 1; color: theme.border }

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.topMargin: 1
                            spacing: 0

                            // Timeline toolbar.
                            Rectangle {
                                Layout.fillWidth: true
                                height: 26
                                color: theme.background
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 8
                                    Text {
                                        text: qsTr("Activity Timeline")
                                        color: theme.foreground
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        text: qsTr("GPU VRAM / SM% · Model Spans · Prompts")
                                        color: theme.muted
                                        font.pixelSize: 10
                                    }
                                    Item { Layout.fillWidth: true }
                                    Repeater {
                                        model: [
                                            { sec: 300, label: "5m" },
                                            { sec: 900, label: "15m" },
                                            { sec: 1800, label: "30m" }
                                        ]
                                        delegate: Rectangle {
                                            required property var modelData
                                            implicitWidth: 34
                                            implicitHeight: 18
                                            radius: Math.min(3, Math.max(0, theme.radius))
                                            color: backend.timelineWindowSec === modelData.sec ? theme.accent : "transparent"
                                            border.width: 1
                                            border.color: backend.timelineWindowSec === modelData.sec ? theme.accent : theme.border
                                            Text {
                                                anchors.centerIn: parent
                                                text: modelData.label
                                                color: backend.timelineWindowSec === modelData.sec ? theme.accentForeground : theme.muted
                                                font.pixelSize: 10
                                                font.family: "monospace"
                                            }
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: backend.setTimelineWindowSec(modelData.sec)
                                            }
                                        }
                                    }
                                }
                            }

                            TimelineCanvas {
                                id: timelineCanvas
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                timelineData: backend.timelineData
                                selectedExchangeId: backend.selectedExchangeId
                                selectedNodeId: backend.selectedNodeId
                                accentColor: theme.accent
                                cyanColor: theme.cyan
                                greenColor: theme.green
                                yellowColor: theme.yellow
                                redColor: theme.red
                                mutedColor: theme.muted
                                surfaceColor: theme.surface
                                borderColor: theme.border
                                foregroundColor: theme.foreground

                                MouseArea {
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onPositionChanged: (mouse) => timelineCanvas.hoverX = mouse.x
                                    onExited: timelineCanvas.hoverX = -1
                                    onClicked: (mouse) => {
                                        var hit = timelineCanvas.hitTest(mouse.x, mouse.y)
                                        if (hit.kind === "exchange" && hit.exchangeId)
                                            backend.selectExchange(hit.exchangeId)
                                        else if (hit.kind === "model" && hit.nodeId)
                                            backend.selectNode(hit.nodeId)
                                    }
                                }
                            }
                        }
                    }
                }

                // Right Inspector & Prompt/Response Drawer.
                InspectorPanel {
                    visible: win.inspectorVisible
                    Layout.preferredWidth: Math.max(280, Math.min(400, Math.round(win.width * 0.27)))
                    Layout.fillHeight: true
                }
            }
        }

        // Transient toast banner.
        Rectangle {
            visible: backend.toastMessage !== ""
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: win.timelineVisible ? 182 : 18
            implicitWidth: toastLbl.implicitWidth + 24
            implicitHeight: 30
            radius: Math.min(6, Math.max(0, theme.radius))
            color: theme.surfaceRaised
            border.width: 1
            border.color: theme.accent
            z: 40

            Text {
                id: toastLbl
                anchors.centerIn: parent
                text: backend.toastMessage
                color: theme.foreground
                font.pixelSize: 12
            }
        }

        HelpOverlay {
            anchors.fill: parent
            visible: win.helpVisible
            z: 50
            onDismissed: win.helpVisible = false
        }
    }
}
