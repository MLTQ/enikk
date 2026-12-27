#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

struct DriveSample {
    QString name;            // e.g. nvme0n1, nvme1n1, sda, sdd
    QString model;           // e.g. Samsung SSD 970 EVO Plus 2TB
    QString transport;       // NVMe, SATA SSD, SATA HDD, USB SSD, USB HDD, VirtIO, MMC
    bool rotational = false;
    bool isNvme = false;
    quint64 sizeBytes = 0;
    quint64 fsTotalBytes = 0;
    quint64 fsUsedBytes = 0;
    QStringList mountPoints; // e.g. /home, /run/media/user/Gold
    QStringList mountLabels; // concise labels e.g. /home, Gold
    int tempC = 0;
    double readBytesPerSec = 0.0;
    double writeBytesPerSec = 0.0;
    double readIops = 0.0;
    double writeIops = 0.0;
    int busyPct = 0;         // 0..100 from /proc/diskstats io_ticks
    int queueDepth = 0;      // in-flight I/Os
    quint64 totalBytesRead = 0;
    quint64 totalBytesWritten = 0;
};

struct RamSnapshot {
    quint64 totalBytes = 0;
    quint64 availableBytes = 0;
    quint64 freeBytes = 0;
    quint64 usedBytes = 0;      // total - available
    quint64 anonBytes = 0;      // Active(anon) + Inactive(anon)
    quint64 cacheBytes = 0;     // Cached + Buffers (includes mmap'd model weights)
    quint64 dirtyBytes = 0;     // Dirty + Writeback
    quint64 swapTotalBytes = 0;
    quint64 swapUsedBytes = 0;
    quint64 swapCachedBytes = 0;
};

struct MountEntry {
    QString mountPoint;
    QString baseDrive; // resolved physical block device name (e.g. nvme1n1)
    QString sourceDev; // block source device (e.g. /dev/mapper/root) for btrfs subvolume dedup
    QString fsType;
};

struct SystemSnapshot {
    QVector<DriveSample> drives;
    RamSnapshot ram;
    QVector<MountEntry> mounts; // sorted longest mountPoint first for O(N) prefix lookup
};

// Zero-root Linux storage (NVMe/SATA/USB/VirtIO via /sys/block + /proc/diskstats +
// /proc/self/mountinfo + statvfs) and RAM/Page-Cache/Swap collector (/proc/meminfo).
class SystemCollector {
public:
    SystemCollector() = default;

    SystemSnapshot sample(qint64 nowMs);

    // Resolve any file path to its underlying physical block device name (or empty).
    static QString resolveDriveForPath(const QString &filePath, const QVector<MountEntry> &mounts);

    // Pure parsers exposed for unit testing.
    static RamSnapshot parseMemInfo(const QByteArray &content);
    static QString stripPartitionSuffix(const QString &devName);
    static QString conciseMountLabel(const QString &mountPoint);

private:
    struct DiskPrev {
        quint64 readsCompleted = 0;
        quint64 sectorsRead = 0;
        quint64 writesCompleted = 0;
        quint64 sectorsWritten = 0;
        quint64 ioTicksMs = 0;
        qint64 timestampMs = 0;
    };

    struct StaticDriveInfo {
        QString model;
        QString transport;
        bool rotational = false;
        bool isNvme = false;
        quint64 sizeBytes = 0;
        QString hwmonTempPath;
    };

    void refreshStaticMetadata(qint64 nowMs);
    QString resolveDeviceToBaseDrive(const QString &sourceDev) const;

    QHash<QString, DiskPrev> m_prevDisk;
    QHash<QString, StaticDriveInfo> m_staticDrives;
    QHash<QString, QString> m_dmNameToBaseDrive;
    QVector<MountEntry> m_mounts;
    qint64 m_lastStaticScanMs = 0;
};
