#pragma once

#include "event_server.h"
#include "graph_model.h"
#include "nvml_collector.h"
#include "proc_collector.h"
#include "system_collector.h"
#include "tap_proxy.h"

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

// Main C++ facade handed to QML as `backend`. Owns polling, NVML, /proc +
// Netlink socket collection, built-in tap proxy, loopback tap supervision,
// event socket ingestion, and the rolling topology/timeline state.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList gpus READ gpus NOTIFY stateChanged)
    Q_PROPERTY(QVariantList drives READ drives NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap ram READ ram NOTIFY stateChanged)
    Q_PROPERTY(QVariantList ramNodes READ ramNodes NOTIFY stateChanged)
    Q_PROPERTY(QVariantList nodes READ nodes NOTIFY stateChanged)
    Q_PROPERTY(QVariantList desktopNodes READ desktopNodes NOTIFY stateChanged)
    Q_PROPERTY(QVariantList edges READ edges NOTIFY stateChanged)
    Q_PROPERTY(QVariantList exchanges READ exchanges NOTIFY exchangesChanged)
    Q_PROPERTY(QVariantList proxies READ proxies NOTIFY proxiesChanged)
    Q_PROPERTY(QVariantMap timelineData READ timelineData NOTIFY stateChanged)
    Q_PROPERTY(QString totalDiskReadText READ totalDiskReadText NOTIFY stateChanged)
    Q_PROPERTY(QString totalDiskWriteText READ totalDiskWriteText NOTIFY stateChanged)
    Q_PROPERTY(bool diskActive READ diskActive NOTIFY stateChanged)

    Q_PROPERTY(bool paused READ paused NOTIFY settingsChanged)
    Q_PROPERTY(bool showDesktop READ showDesktop WRITE setShowDesktop NOTIFY settingsChanged)
    Q_PROPERTY(bool showSpawnEdges READ showSpawnEdges WRITE setShowSpawnEdges NOTIFY settingsChanged)
    Q_PROPERTY(bool agentsAtBottom READ agentsAtBottom WRITE setAgentsAtBottom NOTIFY settingsChanged)
    Q_PROPERTY(int activeView READ activeView WRITE setActiveView NOTIFY settingsChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY settingsChanged)
    Q_PROPERTY(int timelineWindowSec READ timelineWindowSec WRITE setTimelineWindowSec NOTIFY settingsChanged)
    Q_PROPERTY(int inspectorTab READ inspectorTab WRITE setInspectorTab NOTIFY selectionChanged)

    Q_PROPERTY(QString selectedNodeId READ selectedNodeId NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedEdgeId READ selectedEdgeId NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedExchangeId READ selectedExchangeId NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectedNode READ selectedNode NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectedEdge READ selectedEdge NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectedExchange READ selectedExchange NOTIFY selectionChanged)

    Q_PROPERTY(bool nvmlAvailable READ nvmlAvailable CONSTANT)
    Q_PROPERTY(QString nvmlStatus READ nvmlStatus CONSTANT)
    Q_PROPERTY(bool tapActive READ tapActive NOTIFY tapStatusChanged)
    Q_PROPERTY(bool tapNeedsPrivilege READ tapNeedsPrivilege NOTIFY tapStatusChanged)
    Q_PROPERTY(QString tapStatus READ tapStatus NOTIFY tapStatusChanged)
    Q_PROPERTY(QString tapSetupCommand READ tapSetupCommand NOTIFY tapStatusChanged)
    Q_PROPERTY(QString eventSocketPath READ eventSocketPath CONSTANT)
    Q_PROPERTY(int activeEdgeCount READ activeEdgeCount NOTIFY stateChanged)
    Q_PROPERTY(int exchangeCount READ exchangeCount NOTIFY exchangesChanged)
    Q_PROPERTY(QString toastMessage READ toastMessage NOTIFY toastChanged)

public:
    explicit Backend(bool demoMode = false, bool autoStart = true, QObject *parent = nullptr);
    ~Backend() override = default;

    QVariantList gpus() const { return m_gpusCache; }
    QVariantList drives() const { return m_drivesCache; }
    QVariantMap ram() const { return m_ramCache; }
    QVariantList ramNodes() const { return m_ramNodesCache; }
    QVariantList nodes() const { return m_nodesCache; }
    QVariantList desktopNodes() const { return m_desktopCache; }
    QVariantList edges() const { return m_edgesCache; }
    QVariantList exchanges() const { return m_exchangesCache; }
    QVariantList proxies() const;
    QVariantMap timelineData() const { return m_timelineCache; }
    QString totalDiskReadText() const { return m_totalDiskReadText; }
    QString totalDiskWriteText() const { return m_totalDiskWriteText; }
    bool diskActive() const { return m_diskActive; }

    bool paused() const { return m_paused; }
    bool showDesktop() const { return m_showDesktop; }
    Q_INVOKABLE void setShowDesktop(bool v);
    bool showSpawnEdges() const { return m_showSpawnEdges; }
    Q_INVOKABLE void setShowSpawnEdges(bool v);
    bool agentsAtBottom() const { return m_agentsAtBottom; }
    Q_INVOKABLE void setAgentsAtBottom(bool v);
    int activeView() const { return m_activeView; }
    Q_INVOKABLE void setActiveView(int view);
    QString searchQuery() const { return m_searchQuery; }
    Q_INVOKABLE void setSearchQuery(const QString &q);
    int timelineWindowSec() const { return m_timelineWindowSec; }
    Q_INVOKABLE void setTimelineWindowSec(int sec);
    int inspectorTab() const { return m_inspectorTab; }
    Q_INVOKABLE void setInspectorTab(int tab);

    QString selectedNodeId() const { return m_selectedNodeId; }
    QString selectedEdgeId() const { return m_selectedEdgeId; }
    QString selectedExchangeId() const { return m_selectedExchangeId; }
    QVariantMap selectedNode() const;
    QVariantMap selectedEdge() const;
    QVariantMap selectedExchange() const;

    bool nvmlAvailable() const { return m_demoMode || m_nvml.isAvailable() || !m_gpusCache.isEmpty(); }
    QString nvmlStatus() const { return m_demoMode ? QStringLiteral("Demo mode") : m_nvml.statusMessage(); }
    bool tapActive() const { return m_demoMode || m_events.tapActive(); }
    bool tapNeedsPrivilege() const { return !m_demoMode && m_events.tapNeedsPrivilege(); }
    QString tapStatus() const { return m_demoMode ? QStringLiteral("Demo loopback tap active") : m_events.tapStatusMessage(); }
    QString tapSetupCommand() const;
    QString eventSocketPath() const { return m_events.socketPath(); }
    int activeEdgeCount() const { return m_activeEdgeCount; }
    int exchangeCount() const { return m_model.exchanges().size(); }
    QString toastMessage() const { return m_toastMessage; }

    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void refreshNow();
    Q_INVOKABLE void selectNode(const QString &nodeId);
    Q_INVOKABLE void selectEdge(const QString &edgeId);
    Q_INVOKABLE void selectExchange(const QString &exchangeId);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE QString addProxy(int listenPort, const QString &targetHost, int targetPort, const QString &label = {});
    Q_INVOKABLE void removeProxy(const QString &id);
    Q_INVOKABLE int suggestProxyPort(int targetPort) const;
    Q_INVOKABLE void retryTap();
    Q_INVOKABLE void clearExchanges();
    Q_INVOKABLE bool killProcess(qint64 pid, bool force = true);
    Q_INVOKABLE void copyToClipboard(const QString &text, const QString &confirmation = {});
    Q_INVOKABLE QString pythonSnippet() const;

    QByteArray snapshotJson() const;
    QByteArray exchangesJson() const;

signals:
    void stateChanged();
    void exchangesChanged();
    void proxiesChanged();
    void settingsChanged();
    void selectionChanged();
    void tapStatusChanged();
    void toastChanged();

private:
    void rebuildCaches();
    void showToast(const QString &msg);

    bool m_demoMode = false;
    bool m_persistSettings = false;
    bool m_paused = false;
    bool m_showDesktop = false;
    bool m_showSpawnEdges = true;
    bool m_agentsAtBottom = false;
    int m_activeView = 0; // 0=GPU, 1=Storage, 2=RAM, 3=All
    QString m_searchQuery;
    int m_timelineWindowSec = 900; // 15 minutes default
    int m_inspectorTab = 0;

    QString m_selectedNodeId;
    QString m_selectedEdgeId;
    QString m_selectedExchangeId;

    NvmlCollector m_nvml;
    ProcCollector m_proc;
    SystemCollector m_system;
    TapProxy m_proxy;
    EventServer m_events;
    GraphModel m_model;
    QTimer m_pollTimer;
    QTimer m_toastTimer;
    QString m_toastMessage;

    QVariantList m_gpusCache;
    QVariantList m_drivesCache;
    QVariantMap m_ramCache;
    QVariantList m_ramNodesCache;
    QVariantList m_nodesCache;
    QVariantList m_desktopCache;
    QVariantList m_edgesCache;
    QVariantList m_exchangesCache;
    QVariantMap m_timelineCache;
    QString m_totalDiskReadText;
    QString m_totalDiskWriteText;
    bool m_diskActive = false;
    int m_activeEdgeCount = 0;
};
