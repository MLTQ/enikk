#pragma once

#include "event_server.h"
#include "http_parser.h"
#include "nvml_collector.h"
#include "proc_collector.h"
#include "system_collector.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

struct SubModelState {
    QString name;
    int gpuIndex = -1;
    quint64 vramBytes = 0;
    QString tag;
    bool loaded = true;
    qint64 lastChangedMs = 0;
};

struct NodeGpuAllocation {
    int gpuIndex = -1;
    quint64 vramBytes = 0;
    int smUtil = 0;
    int gpuMemUtil = 0;
    bool isCompute = false;
    bool isGraphics = false;
    QVector<int> smHistory;
    QVector<int> memUtilHistory;
};

struct NodeState {
    QString id;
    qint64 pid = 0;
    qint64 ppid = 0;
    QString name;
    QString comm;
    QString role; // server, compute, agent, desktop
    QString systemdUnit;
    QString cmdline;
    QString cwd;
    int gpuIndex = -1;
    QVector<int> gpuIndices;
    QVector<NodeGpuAllocation> gpuAllocations;
    quint64 vramBytes = 0;
    int smUtil = 0;
    int gpuMemUtil = 0;
    quint64 rssBytes = 0;
    quint64 rssAnonBytes = 0;
    quint64 rssFileBytes = 0;
    quint64 swapBytes = 0;
    double ioReadBytesPerSec = 0.0;
    double ioWriteBytesPerSec = 0.0;
    quint64 ioReadTotalBytes = 0;
    quint64 ioWriteTotalBytes = 0;
    QStringList driveNames;
    double cpuPercent = 0.0;
    QStringList models;
    QVector<SubModelState> subModels;
    QString stage;
    QString stageDetail;
    QVector<quint16> listeningPorts;
    QVector<int> smHistory;
    QVector<int> memUtilHistory;
    QVector<int> cpuHistory;
    QVector<int> rssHistory;
    QVector<double> ioReadBpsHistory;
    double throughputBytesPerSec = 0.0;
    bool activeTraffic = false;
    bool alive = true;
    qint64 startEpochMs = 0;
    qint64 firstSeenMs = 0;
    qint64 lastSeenMs = 0;
};

struct EdgeState {
    QString id;
    QString srcNodeId;
    QString dstNodeId;
    QString kind; // tcp, unix, spawn, http
    quint16 port = 0;
    QString label;
    double bytesPerSec = 0.0;
    quint64 totalBytes = 0;
    bool activeNow = false;
    double intensity = 0.0;
    qint64 firstSeenMs = 0;
    qint64 lastActiveMs = 0;
    int exchangeCount = 0;
    QString lastExchangeId;
    QString lastModel;
    QString lastPath;
};

struct DriveState {
    DriveSample sample;
    QVector<double> readBpsHistory;
    QVector<double> writeBpsHistory;
    QVector<int> busyHistory;
};

struct RamState {
    RamSnapshot sample;
    QVector<int> usedPctHistory;
    QVector<int> cachePctHistory;
    QVector<int> swapPctHistory;
    QVector<double> diskReadBpsHistory;
};

struct TimelineGpuTick {
    qint64 timestampMs = 0;
    QVector<double> vramRatios;
    QVector<double> utilRatios;
    double ramUsedRatio = 0.0;
    double ramCacheRatio = 0.0;
    double diskReadMBps = 0.0;
    double diskWriteMBps = 0.0;
};

struct TimelineSpan {
    QString id;
    QString kind; // model, exchange
    int gpuIndex = -1;
    QString label;
    QString nodeId;
    QString exchangeId;
    QString detail;
    quint64 vramBytes = 0;
    int statusCode = 0;
    bool active = true;
    qint64 startMs = 0;
    qint64 endMs = 0;
};

// Fuses NVML, /proc + NETLINK_SOCK_DIAG, TapProxy, enikk-tap, and SDK events
// into a coherent topology graph, 30-minute rolling timeline, and exchange log.
class GraphModel {
public:
    static constexpr qint64 kTimelineHorizonMs = 30 * 60 * 1000; // 30 minutes
    static constexpr qint64 kEdgeDecayMs = 60 * 1000;          // 60 seconds visible decay
    static constexpr qint64 kNodeGhostMs = 8 * 1000;           // 8 seconds fade after exit
    static constexpr int kMaxExchanges = 300;

    void updateSnapshot(qint64 nowMs, const QVector<GpuSnapshot> &gpus, const ProcSnapshot &proc,
                        const SystemSnapshot &sys = {});
    void applyCustomModelEvent(const CustomModelEvent &ev);
    void applyCustomStageEvent(const CustomStageEvent &ev);
    void upsertExchange(const ParsedExchange &exchange);
    void clearExchanges();
    void loadDemoScenario(qint64 nowMs);

    const QVector<GpuSnapshot> &gpus() const { return m_gpus; }
    const QVector<DriveState> &drives() const { return m_drives; }
    const RamState &ram() const { return m_ram; }
    QVector<NodeState> visibleNodes(bool includeDesktop, const QString &search) const;
    QVector<NodeState> ramNodes(bool includeDesktop, const QString &search) const;
    QVector<NodeState> desktopNodes() const;
    QVector<EdgeState> visibleEdges(const QSet<QString> &nodeIds, bool includeSpawn) const;
    const QVector<ParsedExchange> &exchanges() const { return m_exchanges; }

    const NodeState *findNode(const QString &id) const;
    const EdgeState *findEdge(const QString &id) const;
    const ParsedExchange *findExchange(const QString &id) const;

    QVariantList gpusToVariant() const;
    QVariantList drivesToVariant(bool includeDesktop = false, const QString &search = {}) const;
    QVariantMap ramToVariant() const;
    QVariantList ramNodesToVariant(bool includeDesktop, const QString &search) const;
    QVariantList nodesToVariant(bool includeDesktop, const QString &search) const;
    QVariantList desktopNodesToVariant() const;
    QVariantList edgesToVariant(const QSet<QString> &visibleNodeIds, bool includeSpawn) const;
    QVariantList exchangesToVariant(const QString &search) const;
    QVariantMap timelineToVariant(qint64 nowMs, int windowSec) const;
    QVariantMap nodeToVariant(const NodeState &n) const;
    QVariantMap edgeToVariant(const EdgeState &e) const;
    QVariantMap exchangeToVariant(const ParsedExchange &ex) const;

private:
    struct ByteCounter {
        quint64 totalBytes = 0;
        qint64 timestampMs = 0;
    };

    void updateTimeline(qint64 nowMs);
    QString resolveNodeName(qint64 pid, quint16 port, const QString &fallback) const;
    QString nodeIdForPid(qint64 pid) const { return QStringLiteral("pid:%1").arg(pid); }

    QVector<GpuSnapshot> m_gpus;
    QVector<DriveState> m_drives;
    RamState m_ram;
    QHash<QString, NodeState> m_nodes;
    QHash<QString, EdgeState> m_edges;
    QHash<QString, ByteCounter> m_prevEdgeBytes;
    QHash<quint16, qint64> m_portToPid;
    QHash<qint64, QVector<SubModelState>> m_sdkModelsByPid;
    QHash<qint64, CustomStageEvent> m_sdkStageByPid;

    QVector<ParsedExchange> m_exchanges;
    QVector<TimelineGpuTick> m_gpuTicks;
    QHash<QString, TimelineSpan> m_spans;
    qint64 m_lastTimelineTickMs = 0;
};
