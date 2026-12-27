#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

struct ProcessInfo {
    qint64 pid = 0;
    qint64 ppid = 0;
    QString comm;
    QString displayName;
    QString cmdline;
    QString cwd;
    QString systemdUnit;
    QString role = QStringLiteral("system"); // server, compute, agent, desktop, system
    QStringList detectedModels;
    QStringList openModelPaths; // full file paths of open/mmap'd model weights for drive attribution
    QVector<quint16> listeningPorts;
    quint64 rssBytes = 0;
    quint64 rssAnonBytes = 0;
    quint64 rssFileBytes = 0;
    quint64 swapBytes = 0;
    double ioReadBytesPerSec = 0.0;
    double ioWriteBytesPerSec = 0.0;
    quint64 ioReadTotalBytes = 0;
    quint64 ioWriteTotalBytes = 0;
    double cpuPercent = 0.0;
    qint64 startEpochMs = 0;
};

struct SocketEdgeSample {
    QString key;
    qint64 srcPid = 0;
    qint64 dstPid = 0;
    QString protocol; // tcp, unix, external
    QString srcAddr;
    QString dstAddr;
    quint16 srcPort = 0;
    quint16 dstPort = 0;
    quint64 bytesSent = 0;
    quint64 bytesReceived = 0;
    quint32 rttUs = 0;
    QString unixPath;
};

struct ProcSnapshot {
    QHash<qint64, ProcessInfo> processes;
    QVector<SocketEdgeSample> edges;
    QHash<quint16, qint64> listeningPortToPid;
    QHash<quint16, qint64> localTcpPortToPid;
};

// Reads /proc and Linux NETLINK_SOCK_DIAG without root privileges to build a
// live process, model-weight, and local IPC/TCP connection map.
class ProcCollector {
public:
    ProcCollector();

    ProcSnapshot sample(const QSet<qint64> &gpuPids, const QSet<qint64> &computeGpuPids);

    // Quick lookup used by TapProxy and enikk-tap to attribute a local client
    // ephemeral port to the owning PID even between polling ticks.
    qint64 resolveLocalTcpClientPid(quint16 localPort) const;

    // Pure parsing helpers exposed for unit testing.
    static QString parseSystemdUnit(const QString &cgroupContent);
    static QStringList extractModelsFromCmdline(const QString &cmdline);
    static QStringList extractModelsFromPaths(const QStringList &paths);
    static QString friendlyProcessName(const QString &comm, const QString &cmdline, const QString &systemdUnit);
    static QString classifyRole(const ProcessInfo &info, bool onGpu, bool isComputeGpu, bool connectedToMl);
    static bool isDesktopNoise(const QString &comm, const QString &cmdline);

private:
    struct CpuSample {
        quint64 totalTicks = 0;
        qint64 sampleMs = 0;
    };

    struct IoSample {
        quint64 readBytes = 0;
        quint64 writeBytes = 0;
        qint64 sampleMs = 0;
    };

    struct CachedStatic {
        qint64 startTicks = 0;
        QString comm;
        QString cmdline;
        QString cwd;
        QString systemdUnit;
        QStringList cmdlineModels;
        QStringList cmdlinePaths;
        QStringList mappedModels;
        QStringList mappedPaths;
        qint64 lastMapScanMs = 0;
    };

    QHash<qint64, CpuSample> m_prevCpu;
    QHash<qint64, IoSample> m_prevIo;
    QHash<qint64, CachedStatic> m_cache;
    qint64 m_bootTimeMs = 0;
    long m_clkTck = 100;
    long m_pageSize = 4096;
};
