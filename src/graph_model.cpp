#include "graph_model.h"

#include <QDateTime>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace {

constexpr int kMaxHistorySamples = 60; // ~30s of live per-card usage history at 2 Hz

QString inferStatusBadgeForUtil(const NodeState &n, int smUtil) {
    if (!n.alive)
        return QStringLiteral("EXITED");
    if (!n.stage.isEmpty())
        return n.stage.toUpper();
    if (smUtil >= 15) {
        if (n.role == QLatin1String("compute"))
            return QStringLiteral("TRAINING");
        return QStringLiteral("GENERATING");
    }
    if (n.ioReadBytesPerSec >= 5.0 * 1024.0 * 1024.0)
        return QStringLiteral("LOADING");
    if (n.activeTraffic)
        return QStringLiteral("ACTIVE");
    if (!n.listeningPorts.isEmpty())
        return QStringLiteral("READY");
    return QStringLiteral("IDLE");
}

QString inferStatusBadge(const NodeState &n) {
    return inferStatusBadgeForUtil(n, n.smUtil);
}

QString formatRate(double bps) {
    if (bps >= 1024.0 * 1024.0 * 1024.0)
        return QStringLiteral("%1 GiB/s").arg(bps / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    if (bps >= 1024.0 * 1024.0)
        return QStringLiteral("%1 MiB/s").arg(bps / (1024.0 * 1024.0), 0, 'f', 1);
    if (bps >= 1024.0)
        return QStringLiteral("%1 KiB/s").arg(bps / 1024.0, 0, 'f', 1);
    if (bps >= 1.0)
        return QStringLiteral("%1 B/s").arg(static_cast<int>(bps));
    return {};
}

QString formatCompactRateTick(double bps) {
    if (bps >= 1024.0 * 1024.0 * 1024.0)
        return QStringLiteral("%1G/s").arg(bps / (1024.0 * 1024.0 * 1024.0), 0, 'f', 1);
    if (bps >= 1024.0 * 1024.0)
        return QStringLiteral("%1M/s").arg(bps / (1024.0 * 1024.0), 0, 'f', 0);
    if (bps >= 1024.0)
        return QStringLiteral("%1K/s").arg(bps / 1024.0, 0, 'f', 0);
    return QStringLiteral("0");
}

QVariantList normalizeBpsHistory(const QVector<double> &hist, double scaleBps) {
    QVariantList out;
    out.reserve(hist.size());
    const double denom = qMax(1.0, scaleBps);
    for (double v : hist)
        out.append(qBound(0, static_cast<int>(std::lround((v / denom) * 100.0)), 100));
    return out;
}

} // namespace

void GraphModel::updateSnapshot(qint64 nowMs, const QVector<GpuSnapshot> &gpus, const ProcSnapshot &proc,
                                const SystemSnapshot &sys) {
    m_gpus = gpus;
    m_portToPid = proc.listeningPortToPid;

    // Update storage drives & preserve 60-sample rolling read/write/busy histories.
    QHash<QString, DriveState> prevDrives;
    for (const auto &ds : m_drives)
        prevDrives.insert(ds.sample.name, ds);

    double aggregateDiskReadBps = 0.0;
    QVector<DriveState> nextDrives;
    nextDrives.reserve(sys.drives.size());
    for (const auto &d : sys.drives) {
        DriveState st = prevDrives.value(d.name);
        st.sample = d;
        st.readBpsHistory.append(qMax(0.0, d.readBytesPerSec));
        if (st.readBpsHistory.size() > kMaxHistorySamples)
            st.readBpsHistory.removeFirst();
        st.writeBpsHistory.append(qMax(0.0, d.writeBytesPerSec));
        if (st.writeBpsHistory.size() > kMaxHistorySamples)
            st.writeBpsHistory.removeFirst();
        st.busyHistory.append(qBound(0, d.busyPct, 100));
        if (st.busyHistory.size() > kMaxHistorySamples)
            st.busyHistory.removeFirst();
        aggregateDiskReadBps += qMax(0.0, d.readBytesPerSec);
        nextDrives.append(st);
    }
    m_drives = nextDrives;

    // Update System RAM / Page Cache / Swap rolling histories.
    if (sys.ram.totalBytes > 0) {
        m_ram.sample = sys.ram;
        const int usedPct = qBound(0, static_cast<int>(std::lround((static_cast<double>(sys.ram.usedBytes) / static_cast<double>(sys.ram.totalBytes)) * 100.0)), 100);
        const int cachePct = qBound(0, static_cast<int>(std::lround((static_cast<double>(sys.ram.cacheBytes) / static_cast<double>(sys.ram.totalBytes)) * 100.0)), 100);
        const int swapPct = sys.ram.swapTotalBytes > 0
            ? qBound(0, static_cast<int>(std::lround((static_cast<double>(sys.ram.swapUsedBytes) / static_cast<double>(sys.ram.swapTotalBytes)) * 100.0)), 100)
            : 0;
        m_ram.usedPctHistory.append(usedPct);
        if (m_ram.usedPctHistory.size() > kMaxHistorySamples)
            m_ram.usedPctHistory.removeFirst();
        m_ram.cachePctHistory.append(cachePct);
        if (m_ram.cachePctHistory.size() > kMaxHistorySamples)
            m_ram.cachePctHistory.removeFirst();
        m_ram.swapPctHistory.append(swapPct);
        if (m_ram.swapPctHistory.size() > kMaxHistorySamples)
            m_ram.swapPctHistory.removeFirst();
        m_ram.diskReadBpsHistory.append(aggregateDiskReadBps);
        if (m_ram.diskReadBpsHistory.size() > kMaxHistorySamples)
            m_ram.diskReadBpsHistory.removeFirst();
    }

    // Map each PID to its GPU allocations (a process can allocate on multiple GPUs).
    QHash<qint64, QVector<QPair<int, GpuProcessSample>>> pidGpuAlloc;
    for (const auto &gpu : gpus) {
        for (const auto &gp : gpu.processes)
            pidGpuAlloc[gp.pid].append({gpu.index, gp});
    }

    // Determine which PIDs belong in the graph: GPU processes, ML servers/compute/agents,
    // parents of GPU processes, SDK processes, or heavy Host RAM / active Disk I/O processes
    // (tagged "host" so GPU view stays uncluttered while RAM & Storage views show them).
    QSet<qint64> includedPids;
    for (auto it = proc.processes.begin(); it != proc.processes.end(); ++it) {
        const auto &p = it.value();
        const bool isHeavyHost = (p.rssBytes >= 128ULL * 1024 * 1024)
            || (p.ioReadBytesPerSec >= 1024.0 * 1024.0)
            || (p.ioWriteBytesPerSec >= 1024.0 * 1024.0);
        if (p.role == QLatin1String("server") || p.role == QLatin1String("compute")
            || p.role == QLatin1String("agent") || pidGpuAlloc.contains(p.pid)
            || m_sdkModelsByPid.contains(p.pid) || m_sdkStageByPid.contains(p.pid)
            || isHeavyHost) {
            includedPids.insert(p.pid);
        }
    }
    // Include parents of ML GPU processes only when they are also ML/agent processes.
    const QSet<qint64> initialIncluded = includedPids;
    for (const qint64 pid : initialIncluded) {
        if (!proc.processes.contains(pid))
            continue;
        const auto &p = proc.processes[pid];
        if (p.role == QLatin1String("desktop"))
            continue;
        if (p.ppid > 1 && proc.processes.contains(p.ppid)) {
            const auto &parent = proc.processes[p.ppid];
            if (parent.role == QLatin1String("agent") || parent.role == QLatin1String("server")
                || parent.role == QLatin1String("compute")) {
                includedPids.insert(parent.pid);
            }
        }
    }

    // Mark all existing nodes dead before refreshing alive ones.
    for (auto it = m_nodes.begin(); it != m_nodes.end(); ++it) {
        it->alive = false;
        it->activeTraffic = false;
        it->throughputBytesPerSec = 0.0;
    }

    for (const qint64 pid : includedPids) {
        if (!proc.processes.contains(pid))
            continue;
        const ProcessInfo &p = proc.processes[pid];
        const QString nid = nodeIdForPid(pid);
        auto &node = m_nodes[nid];
        const bool isNew = node.id.isEmpty();
        if (isNew) {
            node.id = nid;
            node.firstSeenMs = nowMs;
        }
        node.pid = p.pid;
        node.ppid = p.ppid;
        node.name = p.displayName;
        node.comm = p.comm;
        node.role = (p.role == QLatin1String("system") && !pidGpuAlloc.contains(pid))
            ? QStringLiteral("host")
            : p.role;
        node.systemdUnit = p.systemdUnit;
        node.cmdline = p.cmdline;
        node.cwd = p.cwd;
        node.rssBytes = p.rssBytes;
        node.rssAnonBytes = p.rssAnonBytes;
        node.rssFileBytes = p.rssFileBytes;
        node.swapBytes = p.swapBytes;
        node.ioReadBytesPerSec = p.ioReadBytesPerSec;
        node.ioWriteBytesPerSec = p.ioWriteBytesPerSec;
        node.ioReadTotalBytes = p.ioReadTotalBytes;
        node.ioWriteTotalBytes = p.ioWriteTotalBytes;
        node.cpuPercent = p.cpuPercent;
        node.listeningPorts = p.listeningPorts;
        node.startEpochMs = p.startEpochMs;
        node.alive = true;
        node.lastSeenMs = nowMs;

        // Attribute physical storage drives from open/mmap'd model weight paths (with cwd fallback for active ML I/O).
        node.driveNames.clear();
        if (!sys.mounts.isEmpty()) {
            for (const QString &mp : p.openModelPaths) {
                const QString drv = SystemCollector::resolveDriveForPath(mp, sys.mounts);
                if (!drv.isEmpty() && !node.driveNames.contains(drv))
                    node.driveNames.append(drv);
            }
            if (node.driveNames.isEmpty() && !p.cwd.isEmpty()
                && (node.role == QLatin1String("server") || node.role == QLatin1String("compute")
                    || p.ioReadBytesPerSec >= 512.0 * 1024.0 || p.ioWriteBytesPerSec >= 512.0 * 1024.0)) {
                const QString drv = SystemCollector::resolveDriveForPath(p.cwd, sys.mounts);
                if (!drv.isEmpty())
                    node.driveNames.append(drv);
            }
        }

        // GPU residency: place processes into EVERY physical GPU bay they occupy when
        // they hold a CUDA/compute context or >= 150 MiB VRAM (supports single-PID
        // multi-GPU tensor/pipeline splits across 2, 4, or 8+ GPUs). Lightweight GUI
        // launchers (e.g. tray windows using ~50 MiB OpenGL) stay in Agents & Clients.
        QHash<int, NodeGpuAllocation> prevAllocs;
        for (const auto &existing : node.gpuAllocations)
            prevAllocs.insert(existing.gpuIndex, existing);

        node.gpuIndex = -1;
        node.gpuIndices.clear();
        node.gpuAllocations.clear();
        node.vramBytes = 0;
        node.smUtil = 0;
        node.gpuMemUtil = 0;
        if (pidGpuAlloc.contains(pid)) {
            quint64 maxVramOnOne = 0;
            bool anyCompute = false;
            int bestGpu = -1;
            QHash<int, GpuProcessSample> mergedByGpu;
            for (const auto &pair : pidGpuAlloc[pid]) {
                const int gIdx = pair.first;
                const auto &gs = pair.second;
                auto &m = mergedByGpu[gIdx];
                m.pid = gs.pid;
                m.vramBytes = qMax(m.vramBytes, gs.vramBytes);
                m.smUtil = qMax(m.smUtil, gs.smUtil);
                m.memUtil = qMax(m.memUtil, gs.memUtil);
                m.encUtil = qMax(m.encUtil, gs.encUtil);
                m.decUtil = qMax(m.decUtil, gs.decUtil);
                m.isCompute = m.isCompute || gs.isCompute;
                m.isGraphics = m.isGraphics || gs.isGraphics;
            }

            QVector<int> sortedGpuIds = mergedByGpu.keys().toVector();
            std::sort(sortedGpuIds.begin(), sortedGpuIds.end());

            for (int gIdx : sortedGpuIds) {
                const auto &gs = mergedByGpu[gIdx];
                node.gpuIndices.append(gIdx);
                node.vramBytes += gs.vramBytes;
                if (gs.isCompute)
                    anyCompute = true;
                if (gs.vramBytes >= maxVramOnOne) {
                    maxVramOnOne = gs.vramBytes;
                    bestGpu = gIdx;
                }
                node.smUtil = qMax(node.smUtil, gs.smUtil);
                node.gpuMemUtil = qMax(node.gpuMemUtil, gs.memUtil);
            }

            if (node.role == QLatin1String("desktop") || anyCompute || node.vramBytes >= 150ULL * 1024 * 1024) {
                node.gpuIndex = bestGpu;
                for (int gIdx : sortedGpuIds) {
                    const auto &gs = mergedByGpu[gIdx];
                    NodeGpuAllocation alloc = prevAllocs.value(gIdx);
                    alloc.gpuIndex = gIdx;
                    alloc.vramBytes = gs.vramBytes;
                    alloc.smUtil = gs.smUtil;
                    alloc.gpuMemUtil = gs.memUtil;
                    alloc.isCompute = gs.isCompute;
                    alloc.isGraphics = gs.isGraphics;
                    alloc.smHistory.append(qBound(0, gs.smUtil, 100));
                    if (alloc.smHistory.size() > kMaxHistorySamples)
                        alloc.smHistory.removeFirst();
                    alloc.memUtilHistory.append(qBound(0, gs.memUtil, 100));
                    if (alloc.memUtilHistory.size() > kMaxHistorySamples)
                        alloc.memUtilHistory.removeFirst();
                    node.gpuAllocations.append(alloc);
                }
            }
        }

        // Merge detected models + SDK dynamic sub-models.
        QStringList mergedModels = p.detectedModels;
        node.subModels = m_sdkModelsByPid.value(pid);
        for (const auto &sm : node.subModels) {
            if (sm.loaded && !mergedModels.contains(sm.name))
                mergedModels.append(sm.name);
        }
        node.models = mergedModels;

        if (m_sdkStageByPid.contains(pid)) {
            const auto &st = m_sdkStageByPid[pid];
            if (nowMs - st.timestampMs < 120000) {
                node.stage = st.stage;
                node.stageDetail = st.detail;
            } else {
                node.stage.clear();
                node.stageDetail.clear();
            }
        }

        node.smHistory.append(qBound(0, node.smUtil, 100));
        if (node.smHistory.size() > kMaxHistorySamples)
            node.smHistory.removeFirst();

        node.memUtilHistory.append(qBound(0, node.gpuMemUtil, 100));
        if (node.memUtilHistory.size() > kMaxHistorySamples)
            node.memUtilHistory.removeFirst();

        const int cpuClamped = qBound(0, static_cast<int>(std::lround(node.cpuPercent)), 100);
        node.cpuHistory.append(cpuClamped);
        if (node.cpuHistory.size() > kMaxHistorySamples)
            node.cpuHistory.removeFirst();

        const int rssPct = (m_ram.sample.totalBytes > 0)
            ? qBound(0, static_cast<int>(std::lround((static_cast<double>(node.rssBytes) / static_cast<double>(m_ram.sample.totalBytes)) * 100.0)), 100)
            : 0;
        node.rssHistory.append(rssPct);
        if (node.rssHistory.size() > kMaxHistorySamples)
            node.rssHistory.removeFirst();

        node.ioReadBpsHistory.append(qMax(0.0, node.ioReadBytesPerSec));
        if (node.ioReadBpsHistory.size() > kMaxHistorySamples)
            node.ioReadBpsHistory.removeFirst();
    }

    // Prune ghost nodes past kNodeGhostMs.
    for (auto it = m_nodes.begin(); it != m_nodes.end();) {
        if (!it->alive && (nowMs - it->lastSeenMs > kNodeGhostMs))
            it = m_nodes.erase(it);
        else
            ++it;
    }

    // Decay existing edges before applying live sockets.
    for (auto it = m_edges.begin(); it != m_edges.end(); ++it) {
        it->activeNow = false;
        it->bytesPerSec *= 0.4;
        if (it->bytesPerSec < 8.0)
            it->bytesPerSec = 0.0;
        const qint64 age = qMax<qint64>(0, nowMs - it->lastActiveMs);
        it->intensity = qBound(0.0, 1.0 - static_cast<double>(age) / static_cast<double>(kEdgeDecayMs), 1.0);
    }

    // Apply live socket edges from NETLINK_SOCK_DIAG.
    for (const auto &se : proc.edges) {
        const QString srcId = nodeIdForPid(se.srcPid);
        const QString dstId = nodeIdForPid(se.dstPid);
        if (!m_nodes.contains(srcId) || !m_nodes.contains(dstId))
            continue;
        if (m_nodes[srcId].role == QLatin1String("desktop") || m_nodes[dstId].role == QLatin1String("desktop"))
            continue;

        auto &edge = m_edges[se.key];
        if (edge.id.isEmpty()) {
            edge.id = se.key;
            edge.srcNodeId = srcId;
            edge.dstNodeId = dstId;
            edge.kind = se.protocol;
            edge.port = se.dstPort;
            edge.firstSeenMs = nowMs;
        }

        const quint64 totalBytes = se.bytesSent + se.bytesReceived;
        double rate = 0.0;
        if (m_prevEdgeBytes.contains(se.key)) {
            const auto &prev = m_prevEdgeBytes[se.key];
            const qint64 dtMs = nowMs - prev.timestampMs;
            if (dtMs > 50 && totalBytes >= prev.totalBytes) {
                rate = static_cast<double>(totalBytes - prev.totalBytes) / (static_cast<double>(dtMs) / 1000.0);
            }
        }
        m_prevEdgeBytes[se.key] = ByteCounter{totalBytes, nowMs};

        edge.totalBytes = totalBytes;
        edge.bytesPerSec = rate;
        edge.activeNow = (rate > 16.0);
        edge.lastActiveMs = edge.activeNow ? nowMs : qMax(edge.lastActiveMs, nowMs - (kEdgeDecayMs / 2));
        edge.intensity = edge.activeNow ? 1.0 : qMax(edge.intensity, 0.45);

        if (se.protocol == QLatin1String("unix")) {
            edge.label = se.unixPath.section('/', -1);
        } else {
            const QString rStr = formatRate(rate);
            if (!edge.lastPath.isEmpty() && (nowMs - edge.lastActiveMs < 15000)) {
                edge.label = rStr.isEmpty()
                    ? QStringLiteral(":%1 %2").arg(se.dstPort).arg(edge.lastPath)
                    : QStringLiteral(":%1 · %2").arg(se.dstPort).arg(rStr);
            } else {
                edge.label = rStr.isEmpty()
                    ? QStringLiteral(":%1").arg(se.dstPort)
                    : QStringLiteral(":%1 · %2").arg(se.dstPort).arg(rStr);
            }
        }

        if (edge.activeNow) {
            m_nodes[srcId].activeTraffic = true;
            m_nodes[dstId].activeTraffic = true;
            m_nodes[srcId].throughputBytesPerSec += rate;
            m_nodes[dstId].throughputBytesPerSec += rate;
        }
    }

    // Add structural parent -> child spawn edges (e.g. launcher -> model-serve, pipeline -> ComfyUI).
    for (auto it = m_nodes.begin(); it != m_nodes.end(); ++it) {
        const auto &child = it.value();
        if (!child.alive || child.role == QLatin1String("desktop") || child.ppid <= 1)
            continue;
        const QString parentId = nodeIdForPid(child.ppid);
        if (!m_nodes.contains(parentId) || m_nodes[parentId].role == QLatin1String("desktop"))
            continue;
        const QString spawnKey = QStringLiteral("spawn:%1->%2").arg(child.ppid).arg(child.pid);
        auto &edge = m_edges[spawnKey];
        if (edge.id.isEmpty()) {
            edge.id = spawnKey;
            edge.srcNodeId = parentId;
            edge.dstNodeId = child.id;
            edge.kind = QStringLiteral("spawn");
            edge.label = QStringLiteral("spawned");
            edge.firstSeenMs = nowMs;
        }
        edge.lastActiveMs = nowMs;
        edge.intensity = 0.5;
    }

    // Prune expired or orphaned edges.
    for (auto it = m_edges.begin(); it != m_edges.end();) {
        const bool endpointsExist = m_nodes.contains(it->srcNodeId) && m_nodes.contains(it->dstNodeId);
        const bool expired = (it->kind != QLatin1String("spawn")) && (nowMs - it->lastActiveMs > kEdgeDecayMs);
        if (!endpointsExist || expired)
            it = m_edges.erase(it);
        else
            ++it;
    }

    updateTimeline(nowMs);
}

void GraphModel::applyCustomModelEvent(const CustomModelEvent &ev) {
    const qint64 nowMs = ev.timestampMs > 0 ? ev.timestampMs : QDateTime::currentMSecsSinceEpoch();
    auto &list = m_sdkModelsByPid[ev.pid];
    bool updated = false;
    for (auto &sm : list) {
        if (sm.name == ev.model) {
            sm.loaded = ev.loaded;
            if (ev.gpuIndex >= 0)
                sm.gpuIndex = ev.gpuIndex;
            if (ev.vramBytes > 0)
                sm.vramBytes = ev.vramBytes;
            if (!ev.tag.isEmpty())
                sm.tag = ev.tag;
            sm.lastChangedMs = nowMs;
            updated = true;
            break;
        }
    }
    if (!updated) {
        SubModelState sm;
        sm.name = ev.model;
        sm.gpuIndex = ev.gpuIndex;
        sm.vramBytes = ev.vramBytes;
        sm.tag = ev.tag;
        sm.loaded = ev.loaded;
        sm.lastChangedMs = nowMs;
        list.append(sm);
    }

    // Record model residency span directly on the timeline.
    const QString spanKey = QStringLiteral("sdk-model:%1:%2").arg(ev.pid).arg(ev.model);
    if (ev.loaded) {
        TimelineSpan sp;
        sp.id = spanKey + QStringLiteral("@%1").arg(nowMs);
        sp.kind = QStringLiteral("model");
        sp.gpuIndex = ev.gpuIndex >= 0 ? ev.gpuIndex : 0;
        sp.label = ev.model;
        sp.nodeId = nodeIdForPid(ev.pid);
        sp.detail = ev.tag.isEmpty() ? QStringLiteral("SDK load") : ev.tag;
        sp.vramBytes = ev.vramBytes;
        sp.active = true;
        sp.startMs = nowMs;
        sp.endMs = nowMs;
        m_spans.insert(spanKey, sp);
    } else if (m_spans.contains(spanKey)) {
        m_spans[spanKey].active = false;
        m_spans[spanKey].endMs = nowMs;
        // Archive closed span under unique ID so reload creates a distinct bar.
        const TimelineSpan closed = m_spans.take(spanKey);
        m_spans.insert(closed.id, closed);
    }

    // Reflect immediately on the live node if present.
    const QString nid = nodeIdForPid(ev.pid);
    if (m_nodes.contains(nid)) {
        m_nodes[nid].subModels = list;
        if (ev.loaded && !m_nodes[nid].models.contains(ev.model))
            m_nodes[nid].models.append(ev.model);
        else if (!ev.loaded)
            m_nodes[nid].models.removeAll(ev.model);
    }
}

void GraphModel::applyCustomStageEvent(const CustomStageEvent &ev) {
    m_sdkStageByPid[ev.pid] = ev;
    const QString nid = nodeIdForPid(ev.pid);
    if (m_nodes.contains(nid)) {
        m_nodes[nid].stage = ev.stage;
        m_nodes[nid].stageDetail = ev.detail;
    }
}

QString GraphModel::resolveNodeName(qint64 pid, quint16 port, const QString &fallback) const {
    if (pid > 0) {
        const QString nid = nodeIdForPid(pid);
        if (m_nodes.contains(nid))
            return m_nodes[nid].name;
    }
    if (port > 0 && m_portToPid.contains(port)) {
        const QString nid = nodeIdForPid(m_portToPid[port]);
        if (m_nodes.contains(nid))
            return m_nodes[nid].name;
    }
    if (!fallback.isEmpty())
        return fallback;
    if (port > 0)
        return QStringLiteral(":%1").arg(port);
    if (pid > 0)
        return QStringLiteral("pid %1").arg(pid);
    return QStringLiteral("unknown");
}

void GraphModel::upsertExchange(const ParsedExchange &incoming) {
    ParsedExchange ex = incoming;
    if (ex.dstPid <= 0 && ex.dstPort > 0 && m_portToPid.contains(ex.dstPort))
        ex.dstPid = m_portToPid.value(ex.dstPort);
    ex.srcName = resolveNodeName(ex.srcPid, ex.srcPort, ex.srcName);
    ex.dstName = resolveNodeName(ex.dstPid, ex.dstPort, ex.dstName);

    // Infer model name from destination node if HTTP request didn't specify one.
    if (ex.model.isEmpty() && ex.dstPid > 0) {
        const QString dnid = nodeIdForPid(ex.dstPid);
        if (m_nodes.contains(dnid) && !m_nodes[dnid].models.isEmpty())
            ex.model = m_nodes[dnid].models.first();
    }

    bool found = false;
    for (auto &existing : m_exchanges) {
        if (existing.id == ex.id) {
            existing = ex;
            found = true;
            break;
        }
    }
    if (!found) {
        m_exchanges.prepend(ex);
        if (m_exchanges.size() > kMaxExchanges)
            m_exchanges.resize(kMaxExchanges);
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 spanStart = ex.timestampMs > 0 ? ex.timestampMs : nowMs;
    const qint64 spanEnd = ex.completed ? qMax(spanStart + 150, spanStart + ex.durationMs) : nowMs;

    // Record exchange span on timeline.
    TimelineSpan sp;
    sp.id = QStringLiteral("ex:%1").arg(ex.id);
    sp.kind = QStringLiteral("exchange");
    sp.gpuIndex = -1;
    if (ex.dstPid > 0 && m_nodes.contains(nodeIdForPid(ex.dstPid)))
        sp.gpuIndex = m_nodes[nodeIdForPid(ex.dstPid)].gpuIndex;
    sp.label = QStringLiteral("%1 -> %2").arg(ex.srcName, ex.dstName);
    sp.detail = ex.model.isEmpty() ? ex.path : ex.model;
    sp.exchangeId = ex.id;
    sp.nodeId = ex.dstPid > 0 ? nodeIdForPid(ex.dstPid) : QString();
    sp.statusCode = ex.statusCode;
    sp.active = !ex.completed;
    sp.startMs = spanStart;
    sp.endMs = spanEnd;
    m_spans.insert(sp.id, sp);

    // Boost or synthesize a live edge on the graph so even 5ms HTTP requests glow visibly.
    if (ex.srcPid > 0 && ex.dstPid > 0 && ex.srcPid != ex.dstPid) {
        const QString srcId = nodeIdForPid(ex.srcPid);
        const QString dstId = nodeIdForPid(ex.dstPid);
        if (m_nodes.contains(srcId) && m_nodes.contains(dstId)) {
            const QString edgeKey = ex.dstPort > 0
                ? QStringLiteral("tcp:%1->%2:%3").arg(ex.srcPid).arg(ex.dstPid).arg(ex.dstPort)
                : QStringLiteral("http:%1->%2").arg(ex.srcPid).arg(ex.dstPid);
            auto &edge = m_edges[edgeKey];
            if (edge.id.isEmpty()) {
                edge.id = edgeKey;
                edge.srcNodeId = srcId;
                edge.dstNodeId = dstId;
                edge.kind = QStringLiteral("http");
                edge.port = ex.dstPort;
                edge.firstSeenMs = nowMs;
            }
            edge.activeNow = !ex.completed;
            edge.intensity = 1.0;
            edge.lastActiveMs = nowMs;
            edge.lastExchangeId = ex.id;
            edge.lastModel = ex.model;
            edge.lastPath = ex.path;
            if (!found)
                edge.exchangeCount++;
            edge.label = ex.path.isEmpty()
                ? QStringLiteral(":%1").arg(ex.dstPort)
                : QStringLiteral("%1 %2").arg(ex.method, ex.path);
            m_nodes[srcId].activeTraffic = !ex.completed;
            m_nodes[dstId].activeTraffic = !ex.completed;
        }
    }
}

void GraphModel::clearExchanges() {
    m_exchanges.clear();
    for (auto it = m_spans.begin(); it != m_spans.end();) {
        if (it->kind == QLatin1String("exchange"))
            it = m_spans.erase(it);
        else
            ++it;
    }
}

void GraphModel::updateTimeline(qint64 nowMs) {
    const qint64 cutoff = nowMs - kTimelineHorizonMs;

    // Sample GPU metrics at ~1 Hz into the rolling 30-minute ring buffer.
    if (nowMs - m_lastTimelineTickMs >= 950) {
        m_lastTimelineTickMs = nowMs;
        TimelineGpuTick tick;
        tick.timestampMs = nowMs;
        for (const auto &g : m_gpus) {
            const double vr = g.memTotalBytes > 0
                ? static_cast<double>(g.memUsedBytes) / static_cast<double>(g.memTotalBytes)
                : 0.0;
            tick.vramRatios.append(qBound(0.0, vr, 1.0));
            tick.utilRatios.append(qBound(0.0, static_cast<double>(g.gpuUtil) / 100.0, 1.0));
        }
        if (m_ram.sample.totalBytes > 0) {
            tick.ramUsedRatio = qBound(0.0, static_cast<double>(m_ram.sample.usedBytes) / static_cast<double>(m_ram.sample.totalBytes), 1.0);
            tick.ramCacheRatio = qBound(0.0, static_cast<double>(m_ram.sample.cacheBytes) / static_cast<double>(m_ram.sample.totalBytes), 1.0);
        }
        double totR = 0.0, totW = 0.0;
        for (const auto &ds : m_drives) {
            totR += ds.sample.readBytesPerSec;
            totW += ds.sample.writeBytesPerSec;
        }
        tick.diskReadMBps = totR / (1024.0 * 1024.0);
        tick.diskWriteMBps = totW / (1024.0 * 1024.0);
        m_gpuTicks.append(tick);
        while (!m_gpuTicks.isEmpty() && m_gpuTicks.first().timestampMs < cutoff)
            m_gpuTicks.removeFirst();
    }

    // Track GPU process residency spans automatically across every GPU a process occupies.
    QSet<QString> liveProcSpanKeys;
    for (auto it = m_nodes.begin(); it != m_nodes.end(); ++it) {
        const auto &n = it.value();
        if (!n.alive || n.gpuIndex < 0 || n.role == QLatin1String("desktop"))
            continue;
        auto touchSpan = [&](int gIdx, quint64 vram) {
            const QString key = QStringLiteral("proc-gpu:%1:%2").arg(n.id).arg(gIdx);
            liveProcSpanKeys.insert(key);
            auto &sp = m_spans[key];
            if (sp.id.isEmpty()) {
                sp.id = key;
                sp.kind = QStringLiteral("model");
                sp.gpuIndex = gIdx;
                sp.nodeId = n.id;
                sp.startMs = nowMs;
            }
            sp.label = !n.models.isEmpty() ? n.models.first() : n.name;
            sp.detail = n.name;
            sp.vramBytes = vram;
            sp.active = true;
            sp.endMs = nowMs;
        };
        if (!n.gpuAllocations.isEmpty()) {
            for (const auto &alloc : n.gpuAllocations)
                touchSpan(alloc.gpuIndex, alloc.vramBytes);
        } else {
            touchSpan(n.gpuIndex, n.vramBytes);
        }
    }

    for (auto it = m_spans.begin(); it != m_spans.end();) {
        if (it->id.startsWith(QLatin1String("proc-gpu:")) && !liveProcSpanKeys.contains(it->id)) {
            it->active = false;
        } else if (it->active && it->kind == QLatin1String("model")) {
            it->endMs = nowMs;
        }
        if (!it->active && it->endMs < cutoff)
            it = m_spans.erase(it);
        else
            ++it;
    }
}

void GraphModel::loadDemoScenario(qint64 nowMs) {
    m_gpus.clear();
    m_drives.clear();
    m_ram = RamState{};
    m_nodes.clear();
    m_edges.clear();
    m_exchanges.clear();
    m_gpuTicks.clear();
    m_spans.clear();

    // Two synthetic GPUs for deterministic demo / README screenshots (no personal data).
    GpuSnapshot g0;
    g0.index = 0;
    g0.name = QStringLiteral("RTX 4070 Ti");
    g0.uuid = QStringLiteral("GPU-DEMO-0");
    g0.memTotalBytes = 12ULL * 1024 * 1024 * 1024;
    g0.memUsedBytes = 6800ULL * 1024 * 1024;
    g0.gpuUtil = 54;
    g0.memUtil = 42;
    g0.tempC = 61;
    g0.powerW = 148.0;
    g0.powerLimitW = 285.0;

    GpuSnapshot g1;
    g1.index = 1;
    g1.name = QStringLiteral("RTX 4090");
    g1.uuid = QStringLiteral("GPU-DEMO-1");
    g1.memTotalBytes = 24ULL * 1024 * 1024 * 1024;
    g1.memUsedBytes = 19400ULL * 1024 * 1024;
    g1.gpuUtil = 78;
    g1.memUtil = 71;
    g1.tempC = 68;
    g1.powerW = 312.0;
    g1.powerLimitW = 450.0;
    m_gpus = {g0, g1};

    auto addNode = [&](qint64 pid, qint64 ppid, const QString &name, const QString &role,
                       int gpuIdx, quint64 vramMiB, int sm, const QStringList &models,
                       const QVector<quint16> &ports, const QString &unit, const QString &stage = {}) {
        NodeState n;
        n.id = nodeIdForPid(pid);
        n.pid = pid;
        n.ppid = ppid;
        n.name = name;
        n.comm = name;
        n.role = role;
        n.gpuIndex = gpuIdx;
        if (gpuIdx >= 0)
            n.gpuIndices = {gpuIdx};
        n.vramBytes = vramMiB * 1024ULL * 1024ULL;
        n.smUtil = sm;
        n.models = models;
        n.listeningPorts = ports;
        n.systemdUnit = unit;
        n.stage = stage;
        n.alive = true;
        n.activeTraffic = sm > 20;
        n.firstSeenMs = nowMs - 600000;
        n.lastSeenMs = nowMs;
        n.startEpochMs = nowMs - 900000;
        n.gpuMemUtil = qBound(0, static_cast<int>(sm * 0.72), 100);
        n.cpuPercent = (gpuIdx < 0) ? (14.0 + (pid % 17)) : (8.0 + sm * 0.25);
        for (int i = 0; i < 48; ++i) {
            const double phase = (i * 0.28) + (pid % 7);
            const int smPt = (gpuIdx >= 0)
                ? qBound(2, static_cast<int>(sm + std::sin(phase) * 16.0 + std::cos(phase * 2.1) * 7.0), 100)
                : 0;
            const int memPt = (gpuIdx >= 0)
                ? qBound(2, static_cast<int>(n.gpuMemUtil + std::cos(phase * 0.85) * 11.0), 100)
                : 0;
            const int cpuPt = qBound(1, static_cast<int>(n.cpuPercent + std::sin(phase * 1.3) * 10.0), 100);
            n.smHistory.append(smPt);
            n.memUtilHistory.append(memPt);
            n.cpuHistory.append(cpuPt);
        }
        if (gpuIdx >= 0) {
            NodeGpuAllocation alloc;
            alloc.gpuIndex = gpuIdx;
            alloc.vramBytes = n.vramBytes;
            alloc.smUtil = n.smUtil;
            alloc.gpuMemUtil = n.gpuMemUtil;
            alloc.isCompute = true;
            alloc.smHistory = n.smHistory;
            alloc.memUtilHistory = n.memUtilHistory;
            n.gpuAllocations.append(alloc);
        }
        m_nodes.insert(n.id, n);
    };

    addNode(1001, 1, QStringLiteral("agent-orchestrator"), QStringLiteral("agent"), -1, 0, 0, {}, {34955}, QStringLiteral("agent-gateway.service"));
    addNode(1002, 1, QStringLiteral("video-pipeline"), QStringLiteral("agent"), -1, 0, 0, {}, {5178}, QStringLiteral("video-pipeline.service"));
    addNode(1003, 1, QStringLiteral("rl-trainer"), QStringLiteral("compute"), 0, 2900, 62,
            {QStringLiteral("reward-tiny-1.5b"), QStringLiteral("policy-lora-v4")}, {}, {}, QStringLiteral("ROLLOUT"));
    addNode(2001, 1, QStringLiteral("llama-server"), QStringLiteral("server"), 0, 2600, 38,
            {QStringLiteral("SmallJudge-8B-Q4_K_M.gguf")}, {8090}, QStringLiteral("judge-llm.service"));
    addNode(2002, 1, QStringLiteral("tts-server"), QStringLiteral("server"), 0, 1150, 18,
            {QStringLiteral("kokoro-82m.onnx")}, {8005}, QStringLiteral("tts-server.service"));
    addNode(3001, 1, QStringLiteral("llm-runner"), QStringLiteral("server"), 1, 15800, 81,
            {QStringLiteral("Reasoning-32B-FP4"), QStringLiteral("Draft-2B-Spec")}, {8004}, QStringLiteral("llm-runner.service"));
    addNode(3002, 1002, QStringLiteral("video-diffusion"), QStringLiteral("server"), 1, 3400, 24,
            {QStringLiteral("wan2.1-i2v-14b-fp8.safetensors")}, {8188}, {});

    // Synthetic drives & RAM for deterministic demo / README screenshots (no personal data).
    auto addDemoDrive = [&](const QString &name, const QString &model, const QString &transport,
                            bool isNvme, bool rota, quint64 sizeGiB, quint64 usedGiB,
                            const QString &mountPt, const QString &mountLbl, int tempC,
                            double readMBps, double writeMBps, int busyPct, int qd, double seed) {
        DriveState ds;
        ds.sample.name = name;
        ds.sample.model = model;
        ds.sample.transport = transport;
        ds.sample.isNvme = isNvme;
        ds.sample.rotational = rota;
        ds.sample.sizeBytes = sizeGiB * 1024ULL * 1024 * 1024;
        ds.sample.fsTotalBytes = sizeGiB * 1024ULL * 1024 * 1024;
        ds.sample.fsUsedBytes = usedGiB * 1024ULL * 1024 * 1024;
        ds.sample.mountPoints = {mountPt};
        ds.sample.mountLabels = {mountLbl};
        ds.sample.tempC = tempC;
        ds.sample.readBytesPerSec = readMBps * 1024.0 * 1024.0;
        ds.sample.writeBytesPerSec = writeMBps * 1024.0 * 1024.0;
        ds.sample.busyPct = busyPct;
        ds.sample.queueDepth = qd;
        for (int i = 0; i < 48; ++i) {
            const double ph = i * 0.25 + seed;
            const double rScale = qMax(0.0, 0.72 + 0.36 * std::sin(ph) + 0.18 * std::cos(ph * 2.3));
            const double wScale = qMax(0.0, 0.65 + 0.40 * std::cos(ph * 1.2));
            ds.readBpsHistory.append(readMBps * 1024.0 * 1024.0 * rScale);
            ds.writeBpsHistory.append(writeMBps * 1024.0 * 1024.0 * wScale);
            ds.busyHistory.append(qBound(0, static_cast<int>(busyPct * rScale), 100));
        }
        m_drives.append(ds);
    };
    addDemoDrive(QStringLiteral("nvme0n1"), QStringLiteral("NVMe Gen4 System 2TB"), QStringLiteral("NVMe"),
                 true, false, 1860, 1120, QStringLiteral("/home"), QStringLiteral("/home"), 49, 420.0, 68.0, 34, 4, 0.4);
    addDemoDrive(QStringLiteral("nvme1n1"), QStringLiteral("NVMe Gen4 Models 4TB"), QStringLiteral("NVMe"),
                 true, false, 3720, 2680, QStringLiteral("/mnt/models"), QStringLiteral("models"), 56, 2180.0, 18.0, 88, 24, 1.7);
    addDemoDrive(QStringLiteral("sda"), QStringLiteral("SATA SSD Scratch 2TB"), QStringLiteral("SATA SSD"),
                 false, false, 1860, 840, QStringLiteral("/mnt/datasets"), QStringLiteral("datasets"), 37, 145.0, 24.0, 26, 2, 2.9);
    addDemoDrive(QStringLiteral("sdb"), QStringLiteral("SATA HDD Archive 8TB"), QStringLiteral("SATA HDD"),
                 false, true, 7450, 5120, QStringLiteral("/mnt/archive"), QStringLiteral("archive"), 33, 6.4, 0.0, 4, 0, 4.1);

    m_ram.sample.totalBytes = 64ULL * 1024 * 1024 * 1024;
    m_ram.sample.anonBytes = 19ULL * 1024 * 1024 * 1024;
    m_ram.sample.cacheBytes = 27ULL * 1024 * 1024 * 1024;
    m_ram.sample.usedBytes = 24ULL * 1024 * 1024 * 1024;
    m_ram.sample.availableBytes = 40ULL * 1024 * 1024 * 1024;
    m_ram.sample.freeBytes = 13ULL * 1024 * 1024 * 1024;
    m_ram.sample.dirtyBytes = 64ULL * 1024 * 1024;
    m_ram.sample.swapTotalBytes = 32ULL * 1024 * 1024 * 1024;
    m_ram.sample.swapUsedBytes = 4600ULL * 1024 * 1024;
    for (int i = 0; i < 48; ++i) {
        const double ph = i * 0.18;
        m_ram.usedPctHistory.append(qBound(10, static_cast<int>(36 + 6 * std::sin(ph) + i * 0.08), 95));
        m_ram.cachePctHistory.append(qBound(10, static_cast<int>(38 + 5 * std::cos(ph * 0.7) + i * 0.12), 95));
        m_ram.swapPctHistory.append(qBound(2, static_cast<int>(14 + 2 * std::sin(ph * 0.5)), 80));
        m_ram.diskReadBpsHistory.append((1900.0 + 900.0 * std::sin(ph * 1.4)) * 1024.0 * 1024.0);
    }

    // Dynamic sub-models on rl-trainer showing 4-model load/unload workflow.
    m_nodes[QStringLiteral("pid:1003")].subModels = {
        {QStringLiteral("critic-0.6b"), 0, 720ULL * 1024 * 1024, QStringLiteral("loaded"), true, nowMs - 30000},
        {QStringLiteral("reward-1.5b"), 0, 1450ULL * 1024 * 1024, QStringLiteral("loaded"), true, nowMs - 18000},
        {QStringLiteral("prm-verifier"), 0, 980ULL * 1024 * 1024, QStringLiteral("unloaded"), false, nowMs - 95000},
        {QStringLiteral("embed-bge-m3"), 0, 640ULL * 1024 * 1024, QStringLiteral("unloaded"), false, nowMs - 140000}
    };

    // Enrich demo nodes with realistic Host RAM breakdown (Anon vs mmap'd weights) and live drive streaming.
    auto setDemoRamIo = [&](const QString &nid, quint64 anonMiB, quint64 fileMiB, quint64 swapMiB,
                            double readMBps, double writeMBps, const QStringList &drives) {
        if (!m_nodes.contains(nid))
            return;
        auto &n = m_nodes[nid];
        n.rssAnonBytes = anonMiB * 1024ULL * 1024;
        n.rssFileBytes = fileMiB * 1024ULL * 1024;
        n.rssBytes = n.rssAnonBytes + n.rssFileBytes;
        n.swapBytes = swapMiB * 1024ULL * 1024;
        n.ioReadBytesPerSec = readMBps * 1024.0 * 1024.0;
        n.ioWriteBytesPerSec = writeMBps * 1024.0 * 1024.0;
        n.driveNames = drives;
        const int basePct = qBound(1, static_cast<int>((static_cast<double>(n.rssBytes) / static_cast<double>(m_ram.sample.totalBytes)) * 100.0), 95);
        for (int i = 0; i < 48; ++i) {
            const double ph = i * 0.22 + (n.pid % 5);
            n.rssHistory.append(qBound(1, static_cast<int>(basePct - 3 + (i / 14.0) + std::sin(ph) * 1.5), 95));
            n.ioReadBpsHistory.append(qMax(0.0, readMBps * (0.75 + 0.35 * std::sin(ph * 1.3)) * 1024.0 * 1024.0));
        }
    };
    setDemoRamIo(QStringLiteral("pid:3001"), 5400, 11800, 0, 1840.0, 12.0, {QStringLiteral("nvme1n1")});
    setDemoRamIo(QStringLiteral("pid:3002"), 3100, 5200, 140, 340.0, 22.0, {QStringLiteral("nvme1n1"), QStringLiteral("nvme0n1")});
    setDemoRamIo(QStringLiteral("pid:1003"), 4800, 2900, 220, 145.0, 48.0, {QStringLiteral("sda"), QStringLiteral("nvme0n1")});
    setDemoRamIo(QStringLiteral("pid:2001"), 1900, 4100, 0, 120.0, 0.0, {QStringLiteral("nvme0n1")});
    setDemoRamIo(QStringLiteral("pid:2002"), 820, 640, 0, 14.0, 0.0, {QStringLiteral("nvme0n1")});
    setDemoRamIo(QStringLiteral("pid:1001"), 640, 180, 0, 2.4, 1.2, {QStringLiteral("nvme0n1")});
    setDemoRamIo(QStringLiteral("pid:1002"), 1180, 420, 80, 6.4, 8.2, {QStringLiteral("sdb")});

    auto addEdge = [&](const QString &key, qint64 src, qint64 dst, const QString &kind,
                       quint16 port, const QString &label, double rate, bool active, double intensity) {
        EdgeState e;
        e.id = key;
        e.srcNodeId = nodeIdForPid(src);
        e.dstNodeId = nodeIdForPid(dst);
        e.kind = kind;
        e.port = port;
        e.label = label;
        e.bytesPerSec = rate;
        e.activeNow = active;
        e.intensity = intensity;
        e.firstSeenMs = nowMs - 300000;
        e.lastActiveMs = active ? nowMs : nowMs - 14000;
        e.exchangeCount = 12;
        m_edges.insert(key, e);
    };

    addEdge(QStringLiteral("tcp:1001->3001:8004"), 1001, 3001, QStringLiteral("http"), 8004,
            QStringLiteral("POST /v1/chat/completions"), 18400, true, 1.0);
    addEdge(QStringLiteral("tcp:1001->2002:8005"), 1001, 2002, QStringLiteral("http"), 8005,
            QStringLiteral("POST /v1/audio/speech"), 42100, true, 0.92);
    addEdge(QStringLiteral("tcp:1002->2001:8090"), 1002, 2001, QStringLiteral("http"), 8090,
            QStringLiteral(":8090 · 6.4 KiB/s"), 6400, true, 0.85);
    addEdge(QStringLiteral("tcp:1002->3002:8188"), 1002, 3002, QStringLiteral("http"), 8188,
            QStringLiteral("POST /prompt"), 3100, false, 0.55);
    addEdge(QStringLiteral("spawn:1002->3002"), 1002, 3002, QStringLiteral("spawn"), 0,
            QStringLiteral("spawned"), 0, false, 0.5);
    addEdge(QStringLiteral("tcp:1003->3001:8004"), 1003, 3001, QStringLiteral("http"), 8004,
            QStringLiteral("POST /v1/chat/completions"), 12900, true, 0.95);

    // Populate 15 minutes of smooth timeline ticks & spans.
    for (int sec = 900; sec >= 0; sec -= 5) {
        TimelineGpuTick t;
        t.timestampMs = nowMs - sec * 1000LL;
        const double wave0 = 0.32 + 0.25 * std::sin(sec * 0.04);
        const double wave1 = 0.58 + 0.28 * std::cos(sec * 0.03);
        t.vramRatios = {0.42 + 0.14 * std::sin(sec * 0.015), 0.78 + 0.06 * std::sin(sec * 0.01)};
        t.utilRatios = {qBound(0.05, wave0, 0.95), qBound(0.1, wave1, 0.98)};
        t.ramUsedRatio = qBound(0.15, 0.36 + 0.08 * std::sin(sec * 0.012), 0.90);
        t.ramCacheRatio = qBound(0.15, 0.42 + 0.07 * std::cos(sec * 0.01), 0.90);
        t.diskReadMBps = qMax(0.0, 1450.0 + 1100.0 * std::sin(sec * 0.035) + 450.0 * std::cos(sec * 0.09));
        t.diskWriteMBps = qMax(0.0, 95.0 + 75.0 * std::cos(sec * 0.05));
        m_gpuTicks.append(t);
    }

    auto addSpan = [&](const QString &id, const QString &kind, int gpuIdx, const QString &label,
                       const QString &nodeId, const QString &exId, qint64 startAgoSec, qint64 endAgoSec, bool active) {
        TimelineSpan sp;
        sp.id = id;
        sp.kind = kind;
        sp.gpuIndex = gpuIdx;
        sp.label = label;
        sp.nodeId = nodeId;
        sp.exchangeId = exId;
        sp.startMs = nowMs - startAgoSec * 1000LL;
        sp.endMs = nowMs - endAgoSec * 1000LL;
        sp.active = active;
        sp.statusCode = 200;
        m_spans.insert(id, sp);
    };

    addSpan(QStringLiteral("s1"), QStringLiteral("model"), 0, QStringLiteral("embed-bge-m3"), QStringLiteral("pid:1003"), {}, 760, 520, false);
    addSpan(QStringLiteral("s2"), QStringLiteral("model"), 0, QStringLiteral("prm-verifier"), QStringLiteral("pid:1003"), {}, 500, 260, false);
    addSpan(QStringLiteral("s3"), QStringLiteral("model"), 0, QStringLiteral("critic-0.6b"), QStringLiteral("pid:1003"), {}, 240, 0, true);
    addSpan(QStringLiteral("s4"), QStringLiteral("model"), 0, QStringLiteral("SmallJudge-8B"), QStringLiteral("pid:2001"), {}, 880, 0, true);
    addSpan(QStringLiteral("s5"), QStringLiteral("model"), 1, QStringLiteral("Reasoning-32B-FP4"), QStringLiteral("pid:3001"), {}, 620, 0, true);
    addSpan(QStringLiteral("s6"), QStringLiteral("model"), 1, QStringLiteral("wan2.1-i2v-14b"), QStringLiteral("pid:3002"), {}, 340, 0, true);

    ParsedExchange ex1;
    ex1.id = QStringLiteral("demo-1");
    ex1.timestampMs = nowMs - 8500;
    ex1.ttftMs = 142;
    ex1.durationMs = 2480;
    ex1.srcPid = 1001;
    ex1.dstPid = 3001;
    ex1.srcName = QStringLiteral("agent-orchestrator");
    ex1.dstName = QStringLiteral("llm-runner");
    ex1.dstPort = 8004;
    ex1.source = QStringLiteral("tap");
    ex1.method = QStringLiteral("POST");
    ex1.path = QStringLiteral("/v1/chat/completions");
    ex1.statusCode = 200;
    ex1.streaming = true;
    ex1.completed = true;
    ex1.protocolKind = QStringLiteral("openai");
    ex1.model = QStringLiteral("Reasoning-32B-FP4");
    ex1.systemPrompt = QStringLiteral("You are a concise robotics telemetry planner. Output structured motion steps.");
    ex1.promptText = QStringLiteral("[user] Summarize the latest 3 camera keyframes and choose the next pan velocity.");
    ex1.thinkingText = QStringLiteral("Keyframe 1 shows stable horizon; keyframe 2 drifts +4 deg left; keyframe 3 stabilizes. Recommend gentle +1.5 deg/s yaw correction.");
    ex1.responseText = QStringLiteral("{\"yaw_rate_dps\": 1.5, \"duration_s\": 2.0, \"summary\": \"Drift corrected smoothly across frames 2-3.\"}");
    ex1.promptTokens = 128;
    ex1.completionTokens = 64;
    m_exchanges.append(ex1);
    addSpan(QStringLiteral("ex:demo-1"), QStringLiteral("exchange"), 1, QStringLiteral("agent-orchestrator -> llm-runner"), QStringLiteral("pid:3001"), ex1.id, 12, 8, false);

    ParsedExchange ex2;
    ex2.id = QStringLiteral("demo-2");
    ex2.timestampMs = nowMs - 42000;
    ex2.ttftMs = 88;
    ex2.durationMs = 640;
    ex2.srcPid = 1001;
    ex2.dstPid = 2002;
    ex2.srcName = QStringLiteral("agent-orchestrator");
    ex2.dstName = QStringLiteral("tts-server");
    ex2.dstPort = 8005;
    ex2.source = QStringLiteral("tap");
    ex2.method = QStringLiteral("POST");
    ex2.path = QStringLiteral("/v1/audio/speech");
    ex2.statusCode = 200;
    ex2.completed = true;
    ex2.protocolKind = QStringLiteral("tts");
    ex2.model = QStringLiteral("kokoro-82m · af_heart");
    ex2.promptText = QStringLiteral("Calibration complete. Drift corrected smoothly across frames two and three.");
    ex2.responseText = QStringLiteral("[audio/wav · 186.4 KiB]");
    m_exchanges.append(ex2);
    addSpan(QStringLiteral("ex:demo-2"), QStringLiteral("exchange"), 0, QStringLiteral("agent-orchestrator -> tts-server"), QStringLiteral("pid:2002"), ex2.id, 46, 42, false);

    ParsedExchange ex3;
    ex3.id = QStringLiteral("demo-3");
    ex3.timestampMs = nowMs - 115000;
    ex3.ttftMs = 95;
    ex3.durationMs = 1120;
    ex3.srcPid = 1003;
    ex3.dstPid = 3001;
    ex3.srcName = QStringLiteral("rl-trainer");
    ex3.dstName = QStringLiteral("llm-runner");
    ex3.dstPort = 8004;
    ex3.source = QStringLiteral("sdk");
    ex3.method = QStringLiteral("POST");
    ex3.path = QStringLiteral("/v1/chat/completions");
    ex3.statusCode = 200;
    ex3.completed = true;
    ex3.protocolKind = QStringLiteral("openai");
    ex3.model = QStringLiteral("Reasoning-32B-FP4");
    ex3.promptText = QStringLiteral("[user] Score rollout candidate #412 for coherence and constraint satisfaction (0.0-1.0).");
    ex3.responseText = QStringLiteral("{\"score\": 0.91, \"notes\": \"Satisfies latency and memory bounds with zero violations.\"}");
    m_exchanges.append(ex3);
    addSpan(QStringLiteral("ex:demo-3"), QStringLiteral("exchange"), 1, QStringLiteral("rl-trainer -> llm-runner"), QStringLiteral("pid:3001"), ex3.id, 120, 115, false);
}

QVector<NodeState> GraphModel::visibleNodes(bool includeDesktop, const QString &search) const {
    const QString q = search.trimmed().toLower();
    QVector<NodeState> out;
    for (const auto &n : m_nodes) {
        if (n.role == QLatin1String("host"))
            continue;
        if (!includeDesktop && n.role == QLatin1String("desktop"))
            continue;
        if (!q.isEmpty()) {
            const bool match = n.name.toLower().contains(q)
                || n.comm.toLower().contains(q)
                || n.systemdUnit.toLower().contains(q)
                || n.cmdline.toLower().contains(q)
                || n.models.join(QLatin1Char(' ')).toLower().contains(q);
            if (!match)
                continue;
        }
        out.append(n);
    }
    std::sort(out.begin(), out.end(), [](const NodeState &a, const NodeState &b) {
        if (a.gpuIndex != b.gpuIndex)
            return a.gpuIndex < b.gpuIndex;
        if (a.vramBytes != b.vramBytes)
            return a.vramBytes > b.vramBytes;
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QVector<NodeState> GraphModel::ramNodes(bool includeDesktop, const QString &search) const {
    const QString q = search.trimmed().toLower();
    QVector<NodeState> out;
    for (const auto &n : m_nodes) {
        if (!n.alive || n.rssBytes == 0)
            continue;
        if (!includeDesktop && n.role == QLatin1String("desktop"))
            continue;
        if (!q.isEmpty()) {
            const bool match = n.name.toLower().contains(q)
                || n.comm.toLower().contains(q)
                || n.systemdUnit.toLower().contains(q)
                || n.cmdline.toLower().contains(q)
                || n.models.join(QLatin1Char(' ')).toLower().contains(q)
                || n.driveNames.join(QLatin1Char(' ')).toLower().contains(q);
            if (!match)
                continue;
        }
        out.append(n);
    }
    std::sort(out.begin(), out.end(), [](const NodeState &a, const NodeState &b) {
        // Stable bucketed RAM sort (64 MiB quantization) to avoid jitter.
        const quint64 ba = a.rssBytes / (64ULL * 1024 * 1024);
        const quint64 bb = b.rssBytes / (64ULL * 1024 * 1024);
        if (ba != bb)
            return ba > bb;
        return a.pid < b.pid;
    });
    return out;
}

QVector<NodeState> GraphModel::desktopNodes() const {
    QVector<NodeState> out;
    for (const auto &n : m_nodes) {
        if (n.role == QLatin1String("desktop"))
            out.append(n);
    }
    std::sort(out.begin(), out.end(), [](const NodeState &a, const NodeState &b) {
        return a.vramBytes > b.vramBytes;
    });
    return out;
}

QVector<EdgeState> GraphModel::visibleEdges(const QSet<QString> &nodeIds, bool includeSpawn) const {
    QVector<EdgeState> out;
    for (const auto &e : m_edges) {
        if (!includeSpawn && e.kind == QLatin1String("spawn"))
            continue;
        if (!nodeIds.contains(e.srcNodeId) || !nodeIds.contains(e.dstNodeId))
            continue;
        out.append(e);
    }
    std::sort(out.begin(), out.end(), [](const EdgeState &a, const EdgeState &b) {
        if (a.activeNow != b.activeNow)
            return a.activeNow > b.activeNow;
        return a.intensity > b.intensity;
    });
    return out;
}

const NodeState *GraphModel::findNode(const QString &id) const {
    auto it = m_nodes.constFind(id);
    return it != m_nodes.constEnd() ? &it.value() : nullptr;
}

const EdgeState *GraphModel::findEdge(const QString &id) const {
    auto it = m_edges.constFind(id);
    return it != m_edges.constEnd() ? &it.value() : nullptr;
}

const ParsedExchange *GraphModel::findExchange(const QString &id) const {
    for (const auto &ex : m_exchanges) {
        if (ex.id == id)
            return &ex;
    }
    return nullptr;
}

QVariantList GraphModel::gpusToVariant() const {
    QVariantList out;
    for (const auto &g : m_gpus) {
        QVariantMap m;
        m.insert(QStringLiteral("index"), g.index);
        m.insert(QStringLiteral("name"), g.name);
        m.insert(QStringLiteral("uuid"), g.uuid);
        m.insert(QStringLiteral("memUsedBytes"), static_cast<qint64>(g.memUsedBytes));
        m.insert(QStringLiteral("memTotalBytes"), static_cast<qint64>(g.memTotalBytes));
        m.insert(QStringLiteral("memUsedGiB"), static_cast<double>(g.memUsedBytes) / (1024.0 * 1024.0 * 1024.0));
        m.insert(QStringLiteral("memTotalGiB"), static_cast<double>(g.memTotalBytes) / (1024.0 * 1024.0 * 1024.0));
        m.insert(QStringLiteral("vramRatio"), g.memTotalBytes > 0 ? static_cast<double>(g.memUsedBytes) / static_cast<double>(g.memTotalBytes) : 0.0);
        m.insert(QStringLiteral("gpuUtil"), g.gpuUtil);
        m.insert(QStringLiteral("memUtil"), g.memUtil);
        m.insert(QStringLiteral("tempC"), g.tempC);
        m.insert(QStringLiteral("powerW"), g.powerW);
        m.insert(QStringLiteral("powerLimitW"), g.powerLimitW);

        // Compute VRAM allocation segments for the stacked bay bar using exact per-GPU slices.
        QVariantList segments;
        quint64 desktopBytes = 0;
        for (const auto &n : m_nodes) {
            if (!n.alive)
                continue;
            quint64 sliceBytes = 0;
            if (!n.gpuAllocations.isEmpty()) {
                for (const auto &alloc : n.gpuAllocations) {
                    if (alloc.gpuIndex == g.index) {
                        sliceBytes = alloc.vramBytes;
                        break;
                    }
                }
            } else if (n.gpuIndex == g.index) {
                sliceBytes = n.vramBytes;
            }
            if (sliceBytes == 0)
                continue;
            if (n.role == QLatin1String("desktop")) {
                desktopBytes += sliceBytes;
                continue;
            }
            QVariantMap seg;
            seg.insert(QStringLiteral("nodeId"), n.id);
            seg.insert(QStringLiteral("label"), n.name);
            seg.insert(QStringLiteral("role"), n.role);
            seg.insert(QStringLiteral("ratio"), g.memTotalBytes > 0 ? static_cast<double>(sliceBytes) / static_cast<double>(g.memTotalBytes) : 0.0);
            segments.append(seg);
        }
        if (desktopBytes > 0 && g.memTotalBytes > 0) {
            QVariantMap seg;
            seg.insert(QStringLiteral("nodeId"), QStringLiteral("desktop"));
            seg.insert(QStringLiteral("label"), QStringLiteral("Desktop"));
            seg.insert(QStringLiteral("role"), QStringLiteral("desktop"));
            seg.insert(QStringLiteral("ratio"), static_cast<double>(desktopBytes) / static_cast<double>(g.memTotalBytes));
            segments.append(seg);
        }
        m.insert(QStringLiteral("segments"), segments);
        out.append(m);
    }
    return out;
}

QVariantMap GraphModel::nodeToVariant(const NodeState &n) const {
    QVariantMap m;
    m.insert(QStringLiteral("id"), n.id);
    m.insert(QStringLiteral("pid"), n.pid);
    m.insert(QStringLiteral("ppid"), n.ppid);
    m.insert(QStringLiteral("name"), n.name);
    m.insert(QStringLiteral("comm"), n.comm);
    m.insert(QStringLiteral("role"), n.role);
    m.insert(QStringLiteral("systemdUnit"), n.systemdUnit);
    m.insert(QStringLiteral("cmdline"), n.cmdline);
    m.insert(QStringLiteral("cwd"), n.cwd);
    m.insert(QStringLiteral("gpuIndex"), n.gpuIndex);
    QVariantList gpuIdxList;
    for (int gi : n.gpuIndices)
        gpuIdxList.append(gi);
    m.insert(QStringLiteral("gpuIndices"), gpuIdxList);
    QVariantList gpuAllocList;
    for (const auto &alloc : n.gpuAllocations) {
        QVariantMap am;
        am.insert(QStringLiteral("gpuIndex"), alloc.gpuIndex);
        am.insert(QStringLiteral("vramBytes"), static_cast<qint64>(alloc.vramBytes));
        am.insert(QStringLiteral("vramText"), alloc.vramBytes > 0 ? HttpParser::formatBytes(alloc.vramBytes) : QString());
        am.insert(QStringLiteral("smUtil"), alloc.smUtil);
        am.insert(QStringLiteral("gpuMemUtil"), alloc.gpuMemUtil);
        am.insert(QStringLiteral("statusBadge"), inferStatusBadgeForUtil(n, alloc.smUtil));
        QVariantList aSmHist, aMemHist;
        for (int v : alloc.smHistory)
            aSmHist.append(v);
        for (int v : alloc.memUtilHistory)
            aMemHist.append(v);
        am.insert(QStringLiteral("smHistory"), aSmHist);
        am.insert(QStringLiteral("memUtilHistory"), aMemHist);
        gpuAllocList.append(am);
    }
    m.insert(QStringLiteral("gpuAllocations"), gpuAllocList);
    m.insert(QStringLiteral("vramBytes"), static_cast<qint64>(n.vramBytes));
    m.insert(QStringLiteral("vramText"), n.vramBytes > 0 ? HttpParser::formatBytes(n.vramBytes) : QString());
    m.insert(QStringLiteral("smUtil"), n.smUtil);
    m.insert(QStringLiteral("gpuMemUtil"), n.gpuMemUtil);
    m.insert(QStringLiteral("rssBytes"), static_cast<qint64>(n.rssBytes));
    m.insert(QStringLiteral("rssText"), HttpParser::formatBytes(n.rssBytes));
    m.insert(QStringLiteral("rssAnonBytes"), static_cast<qint64>(n.rssAnonBytes));
    m.insert(QStringLiteral("rssAnonText"), n.rssAnonBytes > 0 ? HttpParser::formatBytes(n.rssAnonBytes) : QString());
    m.insert(QStringLiteral("rssFileBytes"), static_cast<qint64>(n.rssFileBytes));
    m.insert(QStringLiteral("rssFileText"), n.rssFileBytes > 0 ? HttpParser::formatBytes(n.rssFileBytes) : QString());
    m.insert(QStringLiteral("swapBytes"), static_cast<qint64>(n.swapBytes));
    m.insert(QStringLiteral("swapText"), n.swapBytes > 0 ? HttpParser::formatBytes(n.swapBytes) : QString());
    m.insert(QStringLiteral("ramShareRatio"), m_ram.sample.totalBytes > 0
        ? static_cast<double>(n.rssBytes) / static_cast<double>(m_ram.sample.totalBytes)
        : 0.0);
    m.insert(QStringLiteral("ioReadBytesPerSec"), n.ioReadBytesPerSec);
    m.insert(QStringLiteral("ioWriteBytesPerSec"), n.ioWriteBytesPerSec);
    m.insert(QStringLiteral("ioReadText"), formatRate(n.ioReadBytesPerSec));
    m.insert(QStringLiteral("ioWriteText"), formatRate(n.ioWriteBytesPerSec));
    m.insert(QStringLiteral("ioReadTotalText"), n.ioReadTotalBytes > 0 ? HttpParser::formatBytes(n.ioReadTotalBytes) : QString());
    m.insert(QStringLiteral("ioWriteTotalText"), n.ioWriteTotalBytes > 0 ? HttpParser::formatBytes(n.ioWriteTotalBytes) : QString());
    m.insert(QStringLiteral("driveNames"), n.driveNames);
    m.insert(QStringLiteral("cpuPercent"), n.cpuPercent);
    m.insert(QStringLiteral("models"), n.models);
    m.insert(QStringLiteral("statusBadge"), inferStatusBadge(n));
    m.insert(QStringLiteral("stage"), n.stage);
    m.insert(QStringLiteral("stageDetail"), n.stageDetail);
    m.insert(QStringLiteral("activeTraffic"), n.activeTraffic);
    m.insert(QStringLiteral("throughputText"), formatRate(n.throughputBytesPerSec));
    m.insert(QStringLiteral("alive"), n.alive);

    QVariantList ports;
    for (quint16 p : n.listeningPorts)
        ports.append(static_cast<int>(p));
    m.insert(QStringLiteral("ports"), ports);

    QVariantList smHist;
    for (int v : n.smHistory)
        smHist.append(v);
    m.insert(QStringLiteral("smHistory"), smHist);

    QVariantList memHist;
    for (int v : n.memUtilHistory)
        memHist.append(v);
    m.insert(QStringLiteral("memUtilHistory"), memHist);

    QVariantList cpuHist;
    for (int v : n.cpuHistory)
        cpuHist.append(v);
    m.insert(QStringLiteral("cpuHistory"), cpuHist);

    QVariantList rssHist;
    for (int v : n.rssHistory)
        rssHist.append(v);
    m.insert(QStringLiteral("rssHistory"), rssHist);

    double peakNodeIo = 0.0;
    for (double v : n.ioReadBpsHistory)
        peakNodeIo = qMax(peakNodeIo, v);
    const double nodeIoScale = qMax(peakNodeIo * 1.15, 32.0 * 1024.0 * 1024.0);
    m.insert(QStringLiteral("ioReadHistory"), normalizeBpsHistory(n.ioReadBpsHistory, nodeIoScale));
    m.insert(QStringLiteral("ioReadPeakText"), peakNodeIo > 1024.0 ? formatRate(peakNodeIo) : QString());

    QVariantList subModels;
    for (const auto &sm : n.subModels) {
        QVariantMap smMap;
        smMap.insert(QStringLiteral("name"), sm.name);
        smMap.insert(QStringLiteral("gpuIndex"), sm.gpuIndex);
        smMap.insert(QStringLiteral("vramText"), sm.vramBytes > 0 ? HttpParser::formatBytes(sm.vramBytes) : QString());
        smMap.insert(QStringLiteral("tag"), sm.tag);
        smMap.insert(QStringLiteral("loaded"), sm.loaded);
        subModels.append(smMap);
    }
    m.insert(QStringLiteral("subModels"), subModels);

    // Connected peers for inspector navigation.
    QVariantList callers, callees;
    for (const auto &e : m_edges) {
        if (e.dstNodeId == n.id && m_nodes.contains(e.srcNodeId)) {
            QVariantMap p;
            p.insert(QStringLiteral("nodeId"), e.srcNodeId);
            p.insert(QStringLiteral("name"), m_nodes[e.srcNodeId].name);
            p.insert(QStringLiteral("edgeId"), e.id);
            p.insert(QStringLiteral("label"), e.label);
            p.insert(QStringLiteral("kind"), e.kind);
            p.insert(QStringLiteral("active"), e.activeNow);
            callers.append(p);
        } else if (e.srcNodeId == n.id && m_nodes.contains(e.dstNodeId)) {
            QVariantMap p;
            p.insert(QStringLiteral("nodeId"), e.dstNodeId);
            p.insert(QStringLiteral("name"), m_nodes[e.dstNodeId].name);
            p.insert(QStringLiteral("edgeId"), e.id);
            p.insert(QStringLiteral("label"), e.label);
            p.insert(QStringLiteral("kind"), e.kind);
            p.insert(QStringLiteral("active"), e.activeNow);
            callees.append(p);
        }
    }
    m.insert(QStringLiteral("callers"), callers);
    m.insert(QStringLiteral("callees"), callees);
    return m;
}

QVariantMap GraphModel::edgeToVariant(const EdgeState &e) const {
    QVariantMap m;
    m.insert(QStringLiteral("id"), e.id);
    m.insert(QStringLiteral("srcNodeId"), e.srcNodeId);
    m.insert(QStringLiteral("dstNodeId"), e.dstNodeId);
    m.insert(QStringLiteral("srcName"), m_nodes.contains(e.srcNodeId) ? m_nodes[e.srcNodeId].name : e.srcNodeId);
    m.insert(QStringLiteral("dstName"), m_nodes.contains(e.dstNodeId) ? m_nodes[e.dstNodeId].name : e.dstNodeId);
    m.insert(QStringLiteral("kind"), e.kind);
    m.insert(QStringLiteral("port"), static_cast<int>(e.port));
    m.insert(QStringLiteral("label"), e.label);
    m.insert(QStringLiteral("bytesPerSec"), e.bytesPerSec);
    m.insert(QStringLiteral("rateText"), formatRate(e.bytesPerSec));
    m.insert(QStringLiteral("totalBytesText"), HttpParser::formatBytes(e.totalBytes));
    m.insert(QStringLiteral("activeNow"), e.activeNow);
    m.insert(QStringLiteral("intensity"), e.intensity);
    m.insert(QStringLiteral("exchangeCount"), e.exchangeCount);
    m.insert(QStringLiteral("lastExchangeId"), e.lastExchangeId);
    m.insert(QStringLiteral("lastModel"), e.lastModel);
    m.insert(QStringLiteral("lastPath"), e.lastPath);
    return m;
}

QVariantMap GraphModel::exchangeToVariant(const ParsedExchange &ex) const {
    QVariantMap m;
    m.insert(QStringLiteral("id"), ex.id);
    m.insert(QStringLiteral("timestampMs"), ex.timestampMs);
    m.insert(QStringLiteral("timeText"), QDateTime::fromMSecsSinceEpoch(ex.timestampMs).toString(QStringLiteral("HH:mm:ss")));
    m.insert(QStringLiteral("ttftMs"), ex.ttftMs);
    m.insert(QStringLiteral("durationMs"), ex.durationMs);
    m.insert(QStringLiteral("srcPid"), ex.srcPid);
    m.insert(QStringLiteral("dstPid"), ex.dstPid);
    m.insert(QStringLiteral("srcNodeId"), ex.srcPid > 0 ? nodeIdForPid(ex.srcPid) : QString());
    m.insert(QStringLiteral("dstNodeId"), ex.dstPid > 0 ? nodeIdForPid(ex.dstPid) : QString());
    m.insert(QStringLiteral("srcName"), ex.srcName);
    m.insert(QStringLiteral("dstName"), ex.dstName);
    m.insert(QStringLiteral("dstPort"), static_cast<int>(ex.dstPort));
    m.insert(QStringLiteral("source"), ex.source);
    m.insert(QStringLiteral("method"), ex.method);
    m.insert(QStringLiteral("path"), ex.path);
    m.insert(QStringLiteral("statusCode"), ex.statusCode);
    m.insert(QStringLiteral("streaming"), ex.streaming);
    m.insert(QStringLiteral("completed"), ex.completed);
    m.insert(QStringLiteral("protocolKind"), ex.protocolKind);
    m.insert(QStringLiteral("model"), ex.model);
    m.insert(QStringLiteral("systemPrompt"), ex.systemPrompt);
    m.insert(QStringLiteral("promptText"), ex.promptText);
    m.insert(QStringLiteral("thinkingText"), ex.thinkingText);
    m.insert(QStringLiteral("responseText"), ex.responseText);
    m.insert(QStringLiteral("rawRequest"), ex.rawRequest);
    m.insert(QStringLiteral("rawResponse"), ex.rawResponse);
    m.insert(QStringLiteral("promptTokens"), ex.promptTokens);
    m.insert(QStringLiteral("completionTokens"), ex.completionTokens);
    m.insert(QStringLiteral("requestBytesText"), HttpParser::formatBytes(ex.requestBytes));
    m.insert(QStringLiteral("responseBytesText"), HttpParser::formatBytes(ex.responseBytes));
    return m;
}

QVariantList GraphModel::drivesToVariant(bool includeDesktop, const QString &search) const {
    const QString q = search.trimmed().toLower();
    QVariantList out;
    for (const auto &ds : m_drives) {
        const auto &d = ds.sample;

        // Gather ML/host processes whose open/mapped model files or cwd live on this drive.
        QVector<const NodeState *> attached;
        for (const auto &n : m_nodes) {
            if (!n.alive)
                continue;
            if (!includeDesktop && n.role == QLatin1String("desktop"))
                continue;
            if (n.driveNames.contains(d.name))
                attached.append(&n);
        }
        std::sort(attached.begin(), attached.end(), [](const NodeState *a, const NodeState *b) {
            const double ia = a->ioReadBytesPerSec + a->ioWriteBytesPerSec;
            const double ib = b->ioReadBytesPerSec + b->ioWriteBytesPerSec;
            if ((ia > 64.0 * 1024.0 || ib > 64.0 * 1024.0) && std::abs(ia - ib) > 64.0 * 1024.0)
                return ia > ib;
            const quint64 ma = a->vramBytes + a->rssBytes;
            const quint64 mb = b->vramBytes + b->rssBytes;
            if (ma != mb)
                return ma > mb;
            return a->pid < b->pid;
        });

        if (!q.isEmpty()) {
            bool match = d.name.toLower().contains(q)
                || d.model.toLower().contains(q)
                || d.transport.toLower().contains(q)
                || d.mountLabels.join(QLatin1Char(' ')).toLower().contains(q)
                || d.mountPoints.join(QLatin1Char(' ')).toLower().contains(q);
            if (!match) {
                for (const NodeState *an : attached) {
                    if (an->name.toLower().contains(q)
                        || an->models.join(QLatin1Char(' ')).toLower().contains(q)) {
                        match = true;
                        break;
                    }
                }
            }
            if (!match)
                continue;
        }

        double readPeakBps = 0.0;
        double writePeakBps = 0.0;
        for (double v : ds.readBpsHistory)
            readPeakBps = qMax(readPeakBps, v);
        for (double v : ds.writeBpsHistory)
            writePeakBps = qMax(writePeakBps, v);
        const double readFloorBps = d.isNvme ? (64.0 * 1024.0 * 1024.0) : (16.0 * 1024.0 * 1024.0);
        const double writeFloorBps = d.isNvme ? (32.0 * 1024.0 * 1024.0) : (8.0 * 1024.0 * 1024.0);
        const double readScaleBps = qMax(readPeakBps * 1.15, readFloorBps);
        const double writeScaleBps = qMax(writePeakBps * 1.15, writeFloorBps);

        QString peakSummary;
        if (readPeakBps >= 1024.0 && writePeakBps >= 1024.0)
            peakSummary = QStringLiteral("PK R %1 · W %2").arg(formatCompactRateTick(readPeakBps), formatCompactRateTick(writePeakBps));
        else if (readPeakBps >= 1024.0)
            peakSummary = QStringLiteral("PEAK R ") + formatRate(readPeakBps);
        else if (writePeakBps >= 1024.0)
            peakSummary = QStringLiteral("PEAK W ") + formatRate(writePeakBps);
        else
            peakSummary = QStringLiteral("IDLE");

        QVariantMap m;
        m.insert(QStringLiteral("name"), d.name);
        m.insert(QStringLiteral("model"), d.model);
        m.insert(QStringLiteral("transport"), d.transport);
        m.insert(QStringLiteral("isNvme"), d.isNvme);
        m.insert(QStringLiteral("rotational"), d.rotational);
        m.insert(QStringLiteral("sizeBytes"), static_cast<qint64>(d.sizeBytes));
        m.insert(QStringLiteral("sizeText"), HttpParser::formatBytes(d.sizeBytes));
        m.insert(QStringLiteral("fsTotalBytes"), static_cast<qint64>(d.fsTotalBytes));
        m.insert(QStringLiteral("fsUsedBytes"), static_cast<qint64>(d.fsUsedBytes));
        m.insert(QStringLiteral("fsTotalText"), d.fsTotalBytes > 0 ? HttpParser::formatBytes(d.fsTotalBytes) : QString());
        m.insert(QStringLiteral("fsUsedText"), d.fsUsedBytes > 0 ? HttpParser::formatBytes(d.fsUsedBytes) : QString());
        m.insert(QStringLiteral("fsUsedRatio"), d.fsTotalBytes > 0
            ? qBound(0.0, static_cast<double>(d.fsUsedBytes) / static_cast<double>(d.fsTotalBytes), 1.0)
            : 0.0);
        m.insert(QStringLiteral("mountPoints"), d.mountPoints);
        m.insert(QStringLiteral("mountLabels"), d.mountLabels);
        m.insert(QStringLiteral("tempC"), d.tempC);
        m.insert(QStringLiteral("readBytesPerSec"), d.readBytesPerSec);
        m.insert(QStringLiteral("writeBytesPerSec"), d.writeBytesPerSec);
        m.insert(QStringLiteral("readRateText"), d.readBytesPerSec >= 1024.0 ? formatRate(d.readBytesPerSec) : QStringLiteral("0 B/s"));
        m.insert(QStringLiteral("writeRateText"), d.writeBytesPerSec >= 1024.0 ? formatRate(d.writeBytesPerSec) : QStringLiteral("0 B/s"));
        m.insert(QStringLiteral("peakRateText"), peakSummary);
        m.insert(QStringLiteral("readTopTickLabel"), formatCompactRateTick(readScaleBps));
        m.insert(QStringLiteral("readMidTickLabel"), formatCompactRateTick(readScaleBps * 0.5));
        m.insert(QStringLiteral("writeTopTickLabel"), formatCompactRateTick(writeScaleBps));
        m.insert(QStringLiteral("writeMidTickLabel"), formatCompactRateTick(writeScaleBps * 0.5));
        m.insert(QStringLiteral("topTickLabel"), formatCompactRateTick(readScaleBps));
        m.insert(QStringLiteral("midTickLabel"), formatCompactRateTick(readScaleBps * 0.5));
        m.insert(QStringLiteral("busyPct"), d.busyPct);
        m.insert(QStringLiteral("queueDepth"), d.queueDepth);
        m.insert(QStringLiteral("active"), (d.readBytesPerSec + d.writeBytesPerSec >= 512.0 * 1024.0) || d.busyPct >= 10);
        m.insert(QStringLiteral("readHistory"), normalizeBpsHistory(ds.readBpsHistory, readScaleBps));
        m.insert(QStringLiteral("writeHistory"), normalizeBpsHistory(ds.writeBpsHistory, writeScaleBps));

        QVariantList busyHist;
        for (int v : ds.busyHistory)
            busyHist.append(v);
        m.insert(QStringLiteral("busyHistory"), busyHist);

        QVariantList attachedList;
        for (const NodeState *an : attached) {
            QVariantMap am;
            am.insert(QStringLiteral("nodeId"), an->id);
            am.insert(QStringLiteral("pid"), an->pid);
            am.insert(QStringLiteral("name"), an->name);
            am.insert(QStringLiteral("role"), an->role);
            am.insert(QStringLiteral("model"), an->models.isEmpty() ? QString() : an->models.first());
            am.insert(QStringLiteral("ioReadBytesPerSec"), an->ioReadBytesPerSec);
            am.insert(QStringLiteral("ioWriteBytesPerSec"), an->ioWriteBytesPerSec);
            am.insert(QStringLiteral("ioReadText"), formatRate(an->ioReadBytesPerSec));
            am.insert(QStringLiteral("ioWriteText"), formatRate(an->ioWriteBytesPerSec));
            am.insert(QStringLiteral("activeIo"), (an->ioReadBytesPerSec + an->ioWriteBytesPerSec) >= 512.0 * 1024.0);
            am.insert(QStringLiteral("rssText"), HttpParser::formatBytes(an->rssBytes));
            am.insert(QStringLiteral("vramText"), an->vramBytes > 0 ? HttpParser::formatBytes(an->vramBytes) : QString());
            attachedList.append(am);
        }
        m.insert(QStringLiteral("attachedNodes"), attachedList);
        out.append(m);
    }
    return out;
}

QVariantMap GraphModel::ramToVariant() const {
    const auto &r = m_ram.sample;
    QVariantMap m;
    const double total = r.totalBytes > 0 ? static_cast<double>(r.totalBytes) : 1.0;
    const double usedRatio = r.totalBytes > 0 ? qBound(0.0, static_cast<double>(r.usedBytes) / total, 1.0) : 0.0;
    const double anonRatio = r.totalBytes > 0 ? qBound(0.0, static_cast<double>(r.anonBytes) / total, 1.0) : 0.0;
    const double cacheRatio = r.totalBytes > 0 ? qBound(0.0, static_cast<double>(r.cacheBytes) / total, 1.0) : 0.0;
    const double freeRatio = r.totalBytes > 0 ? qBound(0.0, static_cast<double>(r.freeBytes) / total, 1.0) : 0.0;
    const double swapRatio = r.swapTotalBytes > 0
        ? qBound(0.0, static_cast<double>(r.swapUsedBytes) / static_cast<double>(r.swapTotalBytes), 1.0)
        : 0.0;

    m.insert(QStringLiteral("totalBytes"), static_cast<qint64>(r.totalBytes));
    m.insert(QStringLiteral("usedBytes"), static_cast<qint64>(r.usedBytes));
    m.insert(QStringLiteral("availableBytes"), static_cast<qint64>(r.availableBytes));
    m.insert(QStringLiteral("freeBytes"), static_cast<qint64>(r.freeBytes));
    m.insert(QStringLiteral("anonBytes"), static_cast<qint64>(r.anonBytes));
    m.insert(QStringLiteral("cacheBytes"), static_cast<qint64>(r.cacheBytes));
    m.insert(QStringLiteral("dirtyBytes"), static_cast<qint64>(r.dirtyBytes));
    m.insert(QStringLiteral("swapTotalBytes"), static_cast<qint64>(r.swapTotalBytes));
    m.insert(QStringLiteral("swapUsedBytes"), static_cast<qint64>(r.swapUsedBytes));

    m.insert(QStringLiteral("totalGiB"), static_cast<double>(r.totalBytes) / (1024.0 * 1024.0 * 1024.0));
    m.insert(QStringLiteral("usedGiB"), static_cast<double>(r.usedBytes) / (1024.0 * 1024.0 * 1024.0));
    m.insert(QStringLiteral("totalText"), HttpParser::formatBytes(r.totalBytes));
    m.insert(QStringLiteral("usedText"), HttpParser::formatBytes(r.usedBytes));
    m.insert(QStringLiteral("availableText"), HttpParser::formatBytes(r.availableBytes));
    m.insert(QStringLiteral("freeText"), HttpParser::formatBytes(r.freeBytes));
    m.insert(QStringLiteral("anonText"), HttpParser::formatBytes(r.anonBytes));
    m.insert(QStringLiteral("cacheText"), HttpParser::formatBytes(r.cacheBytes));
    m.insert(QStringLiteral("swapTotalText"), HttpParser::formatBytes(r.swapTotalBytes));
    m.insert(QStringLiteral("swapUsedText"), HttpParser::formatBytes(r.swapUsedBytes));

    m.insert(QStringLiteral("usedRatio"), usedRatio);
    m.insert(QStringLiteral("anonRatio"), anonRatio);
    m.insert(QStringLiteral("cacheRatio"), cacheRatio);
    m.insert(QStringLiteral("freeRatio"), freeRatio);
    m.insert(QStringLiteral("swapRatio"), swapRatio);
    m.insert(QStringLiteral("usedPct"), static_cast<int>(std::lround(usedRatio * 100.0)));
    m.insert(QStringLiteral("cachePct"), static_cast<int>(std::lround(cacheRatio * 100.0)));
    m.insert(QStringLiteral("swapPct"), static_cast<int>(std::lround(swapRatio * 100.0)));

    QVariantList usedH, cacheH, swapH;
    for (int v : m_ram.usedPctHistory) usedH.append(v);
    for (int v : m_ram.cachePctHistory) cacheH.append(v);
    for (int v : m_ram.swapPctHistory) swapH.append(v);
    m.insert(QStringLiteral("usedPctHistory"), usedH);
    m.insert(QStringLiteral("cachePctHistory"), cacheH);
    m.insert(QStringLiteral("swapPctHistory"), swapH);

    double peakDiskRead = 0.0;
    double curDiskRead = m_ram.diskReadBpsHistory.isEmpty() ? 0.0 : m_ram.diskReadBpsHistory.last();
    for (double v : m_ram.diskReadBpsHistory)
        peakDiskRead = qMax(peakDiskRead, v);
    const double diskScale = qMax(peakDiskRead * 1.15, 64.0 * 1024.0 * 1024.0);
    m.insert(QStringLiteral("diskLoadHistory"), normalizeBpsHistory(m_ram.diskReadBpsHistory, diskScale));
    m.insert(QStringLiteral("diskLoadRateText"), curDiskRead >= 1024.0 ? formatRate(curDiskRead) : QStringLiteral("0 B/s"));
    m.insert(QStringLiteral("diskLoadPeakText"), peakDiskRead >= 1024.0 ? (QStringLiteral("PEAK ") + formatRate(peakDiskRead)) : QStringLiteral("IDLE"));
    m.insert(QStringLiteral("diskLoadTopTick"), formatCompactRateTick(diskScale));
    m.insert(QStringLiteral("diskLoadMidTick"), formatCompactRateTick(diskScale * 0.5));
    return m;
}

QVariantList GraphModel::ramNodesToVariant(bool includeDesktop, const QString &search) const {
    QVariantList out;
    for (const auto &n : ramNodes(includeDesktop, search))
        out.append(nodeToVariant(n));
    return out;
}

QVariantList GraphModel::nodesToVariant(bool includeDesktop, const QString &search) const {
    QVariantList out;
    for (const auto &n : visibleNodes(includeDesktop, search))
        out.append(nodeToVariant(n));
    return out;
}

QVariantList GraphModel::desktopNodesToVariant() const {
    QVariantList out;
    for (const auto &n : desktopNodes())
        out.append(nodeToVariant(n));
    return out;
}

QVariantList GraphModel::edgesToVariant(const QSet<QString> &visibleNodeIds, bool includeSpawn) const {
    QVariantList out;
    for (const auto &e : visibleEdges(visibleNodeIds, includeSpawn))
        out.append(edgeToVariant(e));
    return out;
}

QVariantList GraphModel::exchangesToVariant(const QString &search) const {
    const QString q = search.trimmed().toLower();
    QVariantList out;
    for (const auto &ex : m_exchanges) {
        if (!q.isEmpty()) {
            const bool match = ex.srcName.toLower().contains(q)
                || ex.dstName.toLower().contains(q)
                || ex.model.toLower().contains(q)
                || ex.path.toLower().contains(q)
                || ex.promptText.toLower().contains(q)
                || ex.responseText.toLower().contains(q);
            if (!match)
                continue;
        }
        out.append(exchangeToVariant(ex));
    }
    return out;
}

QVariantMap GraphModel::timelineToVariant(qint64 nowMs, int windowSec) const {
    QVariantMap root;
    const qint64 windowMs = static_cast<qint64>(qBound(60, windowSec, 1800)) * 1000LL;
    const qint64 startMs = nowMs - windowMs;
    root.insert(QStringLiteral("startMs"), startMs);
    root.insert(QStringLiteral("endMs"), nowMs);

    QVariantList gpuMeta;
    for (const auto &g : m_gpus) {
        QVariantMap gm;
        gm.insert(QStringLiteral("index"), g.index);
        gm.insert(QStringLiteral("name"), g.name);
        gpuMeta.append(gm);
    }
    root.insert(QStringLiteral("gpus"), gpuMeta);

    QVariantList ticks;
    for (const auto &t : m_gpuTicks) {
        if (t.timestampMs < startMs)
            continue;
        QVariantMap tm;
        tm.insert(QStringLiteral("t"), t.timestampMs);
        QVariantList v, u;
        for (double x : t.vramRatios) v.append(x);
        for (double x : t.utilRatios) u.append(x);
        tm.insert(QStringLiteral("vram"), v);
        tm.insert(QStringLiteral("util"), u);
        tm.insert(QStringLiteral("ramUsed"), t.ramUsedRatio);
        tm.insert(QStringLiteral("ramCache"), t.ramCacheRatio);
        tm.insert(QStringLiteral("diskRead"), t.diskReadMBps);
        tm.insert(QStringLiteral("diskWrite"), t.diskWriteMBps);
        ticks.append(tm);
    }
    root.insert(QStringLiteral("ticks"), ticks);

    QVariantList spans;
    for (const auto &sp : m_spans) {
        if (sp.endMs < startMs)
            continue;
        QVariantMap sm;
        sm.insert(QStringLiteral("id"), sp.id);
        sm.insert(QStringLiteral("kind"), sp.kind);
        sm.insert(QStringLiteral("gpuIndex"), sp.gpuIndex);
        sm.insert(QStringLiteral("label"), sp.label);
        sm.insert(QStringLiteral("nodeId"), sp.nodeId);
        sm.insert(QStringLiteral("exchangeId"), sp.exchangeId);
        sm.insert(QStringLiteral("detail"), sp.detail);
        sm.insert(QStringLiteral("statusCode"), sp.statusCode);
        sm.insert(QStringLiteral("active"), sp.active);
        sm.insert(QStringLiteral("startMs"), sp.startMs);
        sm.insert(QStringLiteral("endMs"), sp.endMs);
        spans.append(sm);
    }
    root.insert(QStringLiteral("spans"), spans);
    return root;
}
