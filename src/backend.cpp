#include "backend.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSettings>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <unistd.h>

Backend::Backend(bool demoMode, bool autoStart, QObject *parent)
    : QObject(parent),
      m_demoMode(demoMode) {
    auto resolver = [this](quint16 localPort) -> qint64 {
        return m_proc.resolveLocalTcpClientPid(localPort);
    };
    m_proxy.setPidResolver(resolver);
    m_events.setPidResolver(resolver);

    connect(&m_proxy, &TapProxy::routesChanged, this, [this] {
        emit proxiesChanged();
        if (m_events.tapActive())
            m_events.startTapHelper(m_proxy.activeListenPorts());
    });
    connect(&m_proxy, &TapProxy::exchangeUpdated, this, [this](const ParsedExchange &ex) {
        m_model.upsertExchange(ex);
        m_exchangesCache = m_model.exchangesToVariant(m_searchQuery);
        emit exchangesChanged();
        if (m_selectedExchangeId == ex.id)
            emit selectionChanged();
    });
    connect(&m_events, &EventServer::exchangeUpdated, this, [this](const ParsedExchange &ex) {
        m_model.upsertExchange(ex);
        m_exchangesCache = m_model.exchangesToVariant(m_searchQuery);
        emit exchangesChanged();
        if (m_selectedExchangeId == ex.id)
            emit selectionChanged();
    });
    connect(&m_events, &EventServer::customModelEvent, this, [this](const CustomModelEvent &ev) {
        m_model.applyCustomModelEvent(ev);
        rebuildCaches();
    });
    connect(&m_events, &EventServer::customStageEvent, this, [this](const CustomStageEvent &ev) {
        m_model.applyCustomStageEvent(ev);
        rebuildCaches();
    });
    connect(&m_events, &EventServer::tapStatusChanged, this, &Backend::tapStatusChanged);

    m_toastTimer.setSingleShot(true);
    m_toastTimer.setInterval(2400);
    connect(&m_toastTimer, &QTimer::timeout, this, [this] {
        m_toastMessage.clear();
        emit toastChanged();
    });

    m_pollTimer.setInterval(500);
    connect(&m_pollTimer, &QTimer::timeout, this, [this] {
        if (!m_paused)
            refreshNow();
    });

    if (m_demoMode) {
        m_model.loadDemoScenario(QDateTime::currentMSecsSinceEpoch());
        m_selectedExchangeId = QStringLiteral("demo-1");
        m_selectedNodeId = QStringLiteral("pid:3001");
        rebuildCaches();
        return;
    }

    if (autoStart) {
        m_persistSettings = true;
        QSettings prefs(QStringLiteral("enikk"), QStringLiteral("enikk"));
        m_agentsAtBottom = prefs.value(QStringLiteral("agentsAtBottom"), false).toBool();
        m_activeView = qBound(0, prefs.value(QStringLiteral("activeView"), 0).toInt(), 3);
        refreshNow();
        m_events.startTapHelper(m_proxy.activeListenPorts());
        m_pollTimer.start();
    }
}

void Backend::refreshNow() {
    if (m_demoMode) {
        rebuildCaches();
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const QVector<GpuSnapshot> gpus = m_nvml.sample();

    QSet<qint64> gpuPids;
    QSet<qint64> computeGpuPids;
    for (const auto &g : gpus) {
        for (const auto &p : g.processes) {
            gpuPids.insert(p.pid);
            if (p.isCompute)
                computeGpuPids.insert(p.pid);
        }
    }

    const ProcSnapshot proc = m_proc.sample(gpuPids, computeGpuPids);
    const SystemSnapshot sys = m_system.sample(nowMs);
    m_model.updateSnapshot(nowMs, gpus, proc, sys);
    rebuildCaches();
}

void Backend::rebuildCaches() {
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    m_gpusCache = m_model.gpusToVariant();
    m_drivesCache = m_model.drivesToVariant(m_showDesktop, m_searchQuery);
    m_ramCache = m_model.ramToVariant();
    m_ramNodesCache = m_model.ramNodesToVariant(m_showDesktop, m_searchQuery);
    m_nodesCache = m_model.nodesToVariant(m_showDesktop, m_searchQuery);
    m_desktopCache = m_model.desktopNodesToVariant();

    double totR = 0.0, totW = 0.0;
    bool anyBusy = false;
    for (const auto &ds : m_model.drives()) {
        totR += ds.sample.readBytesPerSec;
        totW += ds.sample.writeBytesPerSec;
        if (ds.sample.busyPct >= 10)
            anyBusy = true;
    }
    auto fmtRate = [](double bps) -> QString {
        if (bps >= 1024.0 * 1024.0 * 1024.0)
            return QStringLiteral("%1 GiB/s").arg(bps / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
        if (bps >= 1024.0 * 1024.0)
            return QStringLiteral("%1 MiB/s").arg(bps / (1024.0 * 1024.0), 0, 'f', 1);
        if (bps >= 1024.0)
            return QStringLiteral("%1 KiB/s").arg(bps / 1024.0, 0, 'f', 0);
        return QStringLiteral("0 B/s");
    };
    m_totalDiskReadText = fmtRate(totR);
    m_totalDiskWriteText = fmtRate(totW);
    m_diskActive = anyBusy || (totR + totW >= 512.0 * 1024.0);

    QSet<QString> visIds;
    for (const QVariant &nv : m_nodesCache)
        visIds.insert(nv.toMap().value(QStringLiteral("id")).toString());

    m_edgesCache = m_model.edgesToVariant(visIds, m_showSpawnEdges);
    m_activeEdgeCount = 0;
    for (const QVariant &ev : m_edgesCache) {
        if (ev.toMap().value(QStringLiteral("activeNow")).toBool())
            m_activeEdgeCount++;
    }

    m_exchangesCache = m_model.exchangesToVariant(m_searchQuery);
    m_timelineCache = m_model.timelineToVariant(nowMs, m_timelineWindowSec);

    emit stateChanged();
    emit exchangesChanged();
    emit selectionChanged();
}

QVariantList Backend::proxies() const {
    QVariantList out;
    for (const auto &r : m_proxy.routes()) {
        QVariantMap m;
        m.insert(QStringLiteral("id"), r.id);
        m.insert(QStringLiteral("listenPort"), static_cast<int>(r.listenPort));
        m.insert(QStringLiteral("targetHost"), r.targetHost);
        m.insert(QStringLiteral("targetPort"), static_cast<int>(r.targetPort));
        m.insert(QStringLiteral("label"), r.label);
        m.insert(QStringLiteral("active"), r.active);
        m.insert(QStringLiteral("error"), r.error);
        m.insert(QStringLiteral("requestCount"), r.requestCount);
        out.append(m);
    }
    return out;
}

void Backend::togglePause() {
    m_paused = !m_paused;
    emit settingsChanged();
    showToast(m_paused ? tr("Capture paused") : tr("Capture resumed"));
}

void Backend::setShowDesktop(bool v) {
    if (m_showDesktop == v)
        return;
    m_showDesktop = v;
    emit settingsChanged();
    rebuildCaches();
}

void Backend::setShowSpawnEdges(bool v) {
    if (m_showSpawnEdges == v)
        return;
    m_showSpawnEdges = v;
    emit settingsChanged();
    rebuildCaches();
}

void Backend::setAgentsAtBottom(bool v) {
    if (m_agentsAtBottom == v)
        return;
    m_agentsAtBottom = v;
    if (m_persistSettings) {
        QSettings prefs(QStringLiteral("enikk"), QStringLiteral("enikk"));
        prefs.setValue(QStringLiteral("agentsAtBottom"), m_agentsAtBottom);
    }
    emit settingsChanged();
    showToast(m_agentsAtBottom ? tr("Agents bar moved below GPUs") : tr("Agents bar moved to left"));
}

void Backend::setActiveView(int view) {
    const int clamped = qBound(0, view, 3);
    if (m_activeView == clamped)
        return;
    m_activeView = clamped;
    if (m_persistSettings) {
        QSettings prefs(QStringLiteral("enikk"), QStringLiteral("enikk"));
        prefs.setValue(QStringLiteral("activeView"), m_activeView);
    }
    emit settingsChanged();
}

void Backend::setSearchQuery(const QString &q) {
    if (m_searchQuery == q)
        return;
    m_searchQuery = q;
    emit settingsChanged();
    rebuildCaches();
}

void Backend::setTimelineWindowSec(int sec) {
    const int clamped = qBound(60, sec, 1800);
    if (m_timelineWindowSec == clamped)
        return;
    m_timelineWindowSec = clamped;
    emit settingsChanged();
    rebuildCaches();
}

void Backend::setInspectorTab(int tab) {
    const int clamped = qBound(0, tab, 1);
    if (m_inspectorTab == clamped)
        return;
    m_inspectorTab = clamped;
    emit selectionChanged();
}

void Backend::selectNode(const QString &nodeId) {
    m_selectedNodeId = nodeId;
    m_selectedEdgeId.clear();
    m_inspectorTab = 0;
    emit selectionChanged();
}

void Backend::selectEdge(const QString &edgeId) {
    m_selectedEdgeId = edgeId;
    m_selectedNodeId.clear();
    m_inspectorTab = 0;
    if (const auto *e = m_model.findEdge(edgeId)) {
        if (!e->lastExchangeId.isEmpty())
            m_selectedExchangeId = e->lastExchangeId;
    }
    emit selectionChanged();
}

void Backend::selectExchange(const QString &exchangeId) {
    m_selectedExchangeId = exchangeId;
    m_inspectorTab = 1;
    emit selectionChanged();
}

void Backend::clearSelection() {
    m_selectedNodeId.clear();
    m_selectedEdgeId.clear();
    emit selectionChanged();
}

QVariantMap Backend::selectedNode() const {
    if (const auto *n = m_model.findNode(m_selectedNodeId))
        return m_model.nodeToVariant(*n);
    return {};
}

QVariantMap Backend::selectedEdge() const {
    if (const auto *e = m_model.findEdge(m_selectedEdgeId))
        return m_model.edgeToVariant(*e);
    return {};
}

QVariantMap Backend::selectedExchange() const {
    if (const auto *ex = m_model.findExchange(m_selectedExchangeId))
        return m_model.exchangeToVariant(*ex);
    if (!m_model.exchanges().isEmpty())
        return m_model.exchangeToVariant(m_model.exchanges().first());
    return {};
}

QString Backend::tapSetupCommand() const {
    const QString bin = m_events.tapBinaryPath().isEmpty()
        ? QStringLiteral("/usr/lib/enikk/enikk-tap")
        : m_events.tapBinaryPath();
    return QStringLiteral("sudo setcap cap_net_raw=ep %1").arg(bin);
}

QString Backend::addProxy(int listenPort, const QString &targetHost, int targetPort, const QString &label) {
    if (listenPort <= 0 || listenPort > 65535 || targetPort <= 0 || targetPort > 65535) {
        showToast(tr("Invalid port range"));
        return {};
    }
    const QString id = m_proxy.addRoute(static_cast<quint16>(listenPort), targetHost, static_cast<quint16>(targetPort), label);
    showToast(tr("Tap proxy listening on 127.0.0.1:%1 -> :%2").arg(listenPort).arg(targetPort));
    return id;
}

void Backend::removeProxy(const QString &id) {
    if (m_proxy.removeRoute(id))
        showToast(tr("Tap proxy removed"));
}

int Backend::suggestProxyPort(int targetPort) const {
    int candidate = targetPort + 10000;
    if (candidate > 65000)
        candidate = 18000 + (targetPort % 1000);
    const auto active = m_proxy.activeListenPorts();
    while (active.contains(static_cast<quint16>(candidate)) && candidate < 65000)
        candidate++;
    return candidate;
}

void Backend::retryTap() {
    if (m_demoMode)
        return;
    m_events.startTapHelper(m_proxy.activeListenPorts());
}

void Backend::clearExchanges() {
    m_model.clearExchanges();
    m_selectedExchangeId.clear();
    m_exchangesCache.clear();
    emit exchangesChanged();
    emit selectionChanged();
    showToast(tr("Cleared captured exchanges"));
}

bool Backend::killProcess(qint64 pid, bool force) {
    if (m_demoMode) {
        showToast(tr("Demo mode: simulated %1 for PID %2").arg(force ? QStringLiteral("SIGKILL") : QStringLiteral("SIGTERM")).arg(pid));
        return false;
    }
    if (pid <= 1 || pid == static_cast<qint64>(getpid())) {
        showToast(tr("Refused to signal protected PID %1").arg(pid));
        return false;
    }

    const int sig = force ? SIGKILL : SIGTERM;
    const QString sigName = force ? QStringLiteral("SIGKILL") : QStringLiteral("SIGTERM");
    if (::kill(static_cast<pid_t>(pid), sig) != 0) {
        const int err = errno;
        showToast(tr("%1 PID %2 failed: %3").arg(sigName).arg(pid).arg(QString::fromLocal8Bit(std::strerror(err))));
        return false;
    }

    QString unitNote;
    if (const auto *n = m_model.findNode(QStringLiteral("pid:%1").arg(pid))) {
        if (!n->systemdUnit.isEmpty())
            unitNote = tr(" (%1 may auto-restart)").arg(n->systemdUnit);
    }
    showToast(tr("Sent %1 to PID %2%3").arg(sigName).arg(pid).arg(unitNote));
    QTimer::singleShot(220, this, &Backend::refreshNow);
    return true;
}

void Backend::copyToClipboard(const QString &text, const QString &confirmation) {
    if (QClipboard *cb = QGuiApplication::clipboard())
        cb->setText(text);
    showToast(confirmation.isEmpty() ? tr("Copied to clipboard") : confirmation);
}

QString Backend::pythonSnippet() const {
    return QStringLiteral(
        "from enikk_trace import EnikkClient\n"
        "enikk = EnikkClient()\n"
        "enikk.model_load('small-critic-v2', gpu=0, vram_mb=1400)\n"
        "enikk.exchange(target='llm-server', dst_port=8004, model='Qwen3-32B', prompt=p, response=r)");
}

void Backend::showToast(const QString &msg) {
    m_toastMessage = msg;
    emit toastChanged();
    m_toastTimer.start();
}

QByteArray Backend::snapshotJson() const {
    QJsonObject root;
    root.insert(QStringLiteral("timestampMs"), QDateTime::currentMSecsSinceEpoch());
    root.insert(QStringLiteral("nvmlAvailable"), nvmlAvailable());
    root.insert(QStringLiteral("nvmlStatus"), nvmlStatus());
    root.insert(QStringLiteral("tapActive"), tapActive());
    root.insert(QStringLiteral("tapStatus"), tapStatus());
    root.insert(QStringLiteral("eventSocket"), eventSocketPath());
    root.insert(QStringLiteral("gpus"), QJsonArray::fromVariantList(m_gpusCache));
    root.insert(QStringLiteral("drives"), QJsonArray::fromVariantList(m_drivesCache));
    root.insert(QStringLiteral("ram"), QJsonObject::fromVariantMap(m_ramCache));
    root.insert(QStringLiteral("nodes"), QJsonArray::fromVariantList(m_nodesCache));
    root.insert(QStringLiteral("edges"), QJsonArray::fromVariantList(m_edgesCache));
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

QByteArray Backend::exchangesJson() const {
    QJsonObject root;
    root.insert(QStringLiteral("exchanges"), QJsonArray::fromVariantList(m_exchangesCache));
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}
