#include "system_collector.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <sys/statvfs.h>
#include <unistd.h>

namespace {

constexpr quint64 kSectorSize = 512ULL;
constexpr quint64 kMinDriveBytes = 64ULL * 1024 * 1024; // Ignore tiny <64 MiB USB MCU flash sticks

QString readSmallText(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.read(512)).trimmed();
}

bool isPhysicalBlockCandidate(const QString &name) {
    if (name.startsWith(QLatin1String("loop")) || name.startsWith(QLatin1String("ram"))
        || name.startsWith(QLatin1String("zram")) || name.startsWith(QLatin1String("dm-"))
        || name.startsWith(QLatin1String("sr")) || name.startsWith(QLatin1String("fd"))
        || name.startsWith(QLatin1String("md")) || name.startsWith(QLatin1String("nbd"))) {
        return false;
    }
    return name.startsWith(QLatin1String("nvme"))
        || name.startsWith(QLatin1String("sd"))
        || name.startsWith(QLatin1String("vd"))
        || name.startsWith(QLatin1String("xvd"))
        || name.startsWith(QLatin1String("hd"))
        || name.startsWith(QLatin1String("mmcblk"));
}

QString unescapeMountPath(const QString &raw) {
    QString s = raw;
    s.replace(QLatin1String("\\040"), QLatin1String(" "));
    s.replace(QLatin1String("\\011"), QLatin1String("\t"));
    s.replace(QLatin1String("\\012"), QLatin1String("\n"));
    s.replace(QLatin1String("\\134"), QLatin1String("\\"));
    return s;
}

QString findHwmonTempPath(const QString &sysBlockDir) {
    const QStringList candidates = {
        sysBlockDir + QStringLiteral("/device"),
        sysBlockDir + QStringLiteral("/device/hwmon")
    };
    for (const QString &base : candidates) {
        QDir dir(base);
        if (!dir.exists())
            continue;
        const QStringList hwmons = dir.entryList({QStringLiteral("hwmon*")}, QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &hw : hwmons) {
            const QString tPath = dir.filePath(hw + QStringLiteral("/temp1_input"));
            if (QFileInfo::exists(tPath))
                return tPath;
        }
    }
    return {};
}

QString detectTransport(const QString &name, const QString &sysBlockDir, bool rotational) {
    if (name.startsWith(QLatin1String("nvme")))
        return QStringLiteral("NVMe");
    if (name.startsWith(QLatin1String("vd")) || name.startsWith(QLatin1String("xvd")))
        return rotational ? QStringLiteral("VirtIO HDD") : QStringLiteral("VirtIO SSD");
    if (name.startsWith(QLatin1String("mmcblk")))
        return QStringLiteral("MMC/SD");

    const QString devReal = QFileInfo(sysBlockDir + QStringLiteral("/device")).canonicalFilePath();
    if (devReal.contains(QLatin1String("/usb")))
        return rotational ? QStringLiteral("USB HDD") : QStringLiteral("USB SSD");
    if (devReal.contains(QLatin1String("/ata")))
        return rotational ? QStringLiteral("SATA HDD") : QStringLiteral("SATA SSD");
    if (devReal.contains(QLatin1String("/nvme")))
        return QStringLiteral("NVMe");
    return rotational ? QStringLiteral("HDD") : QStringLiteral("SSD");
}

int driveSortRank(const DriveSample &d) {
    if (d.isNvme)
        return 0;
    if (!d.rotational)
        return 1;
    return 2;
}

} // namespace

QString SystemCollector::stripPartitionSuffix(const QString &devName) {
    QString name = devName.trimmed();
    if (name.startsWith(QLatin1String("/dev/")))
        name = name.mid(5);

    // nvme0n1p2 -> nvme0n1, mmcblk0p1 -> mmcblk0
    static const QRegularExpression nvmePartRe(QStringLiteral(R"(^((?:nvme\d+n\d+|mmcblk\d+))p\d+$)"));
    const auto nm = nvmePartRe.match(name);
    if (nm.hasMatch())
        return nm.captured(1);

    // sda1 -> sda, vda2 -> vda, xvda1 -> xvda
    static const QRegularExpression sdPartRe(QStringLiteral(R"(^((?:sd|vd|xvd|hd)[a-z]+)\d+$)"));
    const auto sm = sdPartRe.match(name);
    if (sm.hasMatch())
        return sm.captured(1);

    return name;
}

QString SystemCollector::conciseMountLabel(const QString &mountPoint) {
    if (mountPoint == QLatin1String("/") || mountPoint == QLatin1String("/home") || mountPoint == QLatin1String("/boot"))
        return mountPoint;
    const QString base = mountPoint.section('/', -1);
    return base.isEmpty() ? mountPoint : base;
}

QString SystemCollector::resolveDriveForPath(const QString &filePath, const QVector<MountEntry> &mounts) {
    if (filePath.isEmpty() || !filePath.startsWith('/'))
        return {};
    for (const auto &m : mounts) {
        if (m.mountPoint == QLatin1String("/"))
            return m.baseDrive;
        if (filePath == m.mountPoint
            || (filePath.startsWith(m.mountPoint)
                && filePath.size() > m.mountPoint.size()
                && filePath[m.mountPoint.size()] == QLatin1Char('/'))) {
            return m.baseDrive;
        }
    }
    return {};
}

RamSnapshot SystemCollector::parseMemInfo(const QByteArray &content) {
    QHash<QByteArray, quint64> kv;
    const QList<QByteArray> lines = content.split('\n');
    for (const QByteArray &line : lines) {
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        const QByteArray key = line.left(colon).trimmed();
        const QList<QByteArray> parts = line.mid(colon + 1).trimmed().split(' ');
        if (parts.isEmpty())
            continue;
        bool ok = false;
        quint64 val = parts.first().toULongLong(&ok);
        if (!ok)
            continue;
        if (line.contains("kB"))
            val *= 1024ULL;
        kv.insert(key, val);
    }

    RamSnapshot ram;
    ram.totalBytes = kv.value("MemTotal", 0ULL);
    ram.freeBytes = kv.value("MemFree", 0ULL);
    ram.availableBytes = kv.contains("MemAvailable")
        ? kv.value("MemAvailable")
        : (ram.freeBytes + kv.value("Buffers", 0ULL) + kv.value("Cached", 0ULL));
    ram.usedBytes = (ram.totalBytes > ram.availableBytes) ? (ram.totalBytes - ram.availableBytes) : 0ULL;
    ram.anonBytes = kv.value("Active(anon)", 0ULL) + kv.value("Inactive(anon)", 0ULL);
    if (ram.anonBytes == 0 && kv.contains("AnonPages"))
        ram.anonBytes = kv.value("AnonPages", 0ULL);
    ram.cacheBytes = kv.value("Cached", 0ULL) + kv.value("Buffers", 0ULL) + kv.value("SReclaimable", 0ULL);
    ram.dirtyBytes = kv.value("Dirty", 0ULL) + kv.value("Writeback", 0ULL);
    ram.swapTotalBytes = kv.value("SwapTotal", 0ULL);
    const quint64 swapFree = kv.value("SwapFree", 0ULL);
    ram.swapUsedBytes = (ram.swapTotalBytes > swapFree) ? (ram.swapTotalBytes - swapFree) : 0ULL;
    ram.swapCachedBytes = kv.value("SwapCached", 0ULL);
    return ram;
}

QString SystemCollector::resolveDeviceToBaseDrive(const QString &sourceDev) const {
    if (!sourceDev.startsWith(QLatin1String("/dev/")))
        return {};
    if (sourceDev.startsWith(QLatin1String("/dev/mapper/"))) {
        const QString dmName = sourceDev.mid(12);
        if (m_dmNameToBaseDrive.contains(dmName))
            return m_dmNameToBaseDrive.value(dmName);
    }
    const QString canonical = QFileInfo(sourceDev).canonicalFilePath();
    const QString leaf = canonical.isEmpty() ? sourceDev.section('/', -1) : canonical.section('/', -1);
    if (leaf.startsWith(QLatin1String("dm-")) && m_dmNameToBaseDrive.contains(leaf))
        return m_dmNameToBaseDrive.value(leaf);
    const QString stripped = stripPartitionSuffix(leaf);
    if (m_staticDrives.contains(stripped))
        return stripped;
    return {};
}

void SystemCollector::refreshStaticMetadata(qint64 nowMs) {
    if (nowMs - m_lastStaticScanMs < 4000 && !m_staticDrives.isEmpty())
        return;
    m_lastStaticScanMs = nowMs;

    m_staticDrives.clear();
    m_dmNameToBaseDrive.clear();
    m_mounts.clear();

    // Step 1: Discover physical block devices under /sys/block.
    QDir blockDir(QStringLiteral("/sys/block"));
    const QStringList entries = blockDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : entries) {
        if (!isPhysicalBlockCandidate(name))
            continue;
        const QString dPath = blockDir.filePath(name);
        const quint64 sectors = readSmallText(dPath + QStringLiteral("/size")).toULongLong();
        const quint64 sizeBytes = sectors * kSectorSize;
        if (sizeBytes < kMinDriveBytes)
            continue;

        StaticDriveInfo info;
        info.sizeBytes = sizeBytes;
        info.rotational = (readSmallText(dPath + QStringLiteral("/queue/rotational")) == QLatin1String("1"));
        info.isNvme = name.startsWith(QLatin1String("nvme"));
        info.model = readSmallText(dPath + QStringLiteral("/device/model")).simplified();
        info.transport = detectTransport(name, dPath, info.rotational);
        info.hwmonTempPath = findHwmonTempPath(dPath);
        if (info.model.isEmpty())
            info.model = info.transport;
        m_staticDrives.insert(name, info);
    }

    // Step 2: Resolve dm-* (LUKS / LVM) devices recursively back to physical block devices.
    auto resolveDm = [&](const QString &dmLeaf) -> QString {
        QString cur = dmLeaf;
        for (int depth = 0; depth < 6; ++depth) {
            QDir slavesDir(QStringLiteral("/sys/block/%1/slaves").arg(cur));
            const QStringList slaves = slavesDir.entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
            if (slaves.isEmpty())
                break;
            const QString first = slaves.first();
            if (first.startsWith(QLatin1String("dm-"))) {
                cur = first;
                continue;
            }
            const QString base = stripPartitionSuffix(first);
            if (m_staticDrives.contains(base))
                return base;
            break;
        }
        return {};
    };
    for (const QString &name : entries) {
        if (!name.startsWith(QLatin1String("dm-")))
            continue;
        const QString base = resolveDm(name);
        if (base.isEmpty())
            continue;
        m_dmNameToBaseDrive.insert(name, base);
        const QString dmName = readSmallText(QStringLiteral("/sys/block/%1/dm/name").arg(name));
        if (!dmName.isEmpty())
            m_dmNameToBaseDrive.insert(dmName, base);
    }

    // Step 3: Parse /proc/self/mountinfo to map mountpoints -> physical drives.
    QFile mi(QStringLiteral("/proc/self/mountinfo"));
    if (mi.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> lines = mi.readAll().split('\n');
        QSet<QString> seenMounts;
        for (const QByteArray &line : lines) {
            if (line.trimmed().isEmpty())
                continue;
            const int sepIdx = line.indexOf(" - ");
            if (sepIdx <= 0)
                continue;
            const QList<QByteArray> left = line.left(sepIdx).split(' ');
            const QList<QByteArray> right = line.mid(sepIdx + 3).split(' ');
            if (left.size() < 5 || right.size() < 2)
                continue;
            const QString mountPt = unescapeMountPath(QString::fromUtf8(left[4]));
            const QString fsType = QString::fromUtf8(right[0]);
            const QString srcDev = QString::fromUtf8(right[1]);
            if (seenMounts.contains(mountPt))
                continue;
            const QString baseDrive = resolveDeviceToBaseDrive(srcDev);
            if (baseDrive.isEmpty())
                continue;
            seenMounts.insert(mountPt);
            m_mounts.append(MountEntry{mountPt, baseDrive, srcDev, fsType});
        }
    }

    // Sort longest mountPoint first for longest-prefix path resolution.
    std::sort(m_mounts.begin(), m_mounts.end(), [](const MountEntry &a, const MountEntry &b) {
        if (a.mountPoint.size() != b.mountPoint.size())
            return a.mountPoint.size() > b.mountPoint.size();
        return a.mountPoint < b.mountPoint;
    });
}

SystemSnapshot SystemCollector::sample(qint64 nowMs) {
    SystemSnapshot snap;

    // 1. Read /proc/meminfo for live RAM, page cache, and swap breakdown.
    {
        QFile mf(QStringLiteral("/proc/meminfo"));
        if (mf.open(QIODevice::ReadOnly))
            snap.ram = parseMemInfo(mf.readAll());
    }

    // 2. Refresh static drive topology and mount map every ~4s.
    refreshStaticMetadata(nowMs);
    snap.mounts = m_mounts;

    // Group mountpoints and compute filesystem usage per physical drive (deduplicating btrfs subvolumes on the same source device).
    QHash<QString, QStringList> driveMounts;
    QHash<QString, quint64> driveFsTotal;
    QHash<QString, quint64> driveFsUsed;
    QHash<QString, QSet<QString>> driveSeenSources;
    for (const auto &m : m_mounts) {
        // Skip internal sub-mounts like /var/log, /var/cache/pacman/pkg when / is already on the same drive.
        if (m.mountPoint.startsWith(QLatin1String("/var/")) || m.mountPoint == QLatin1String("/boot"))
            continue;
        driveMounts[m.baseDrive].append(m.mountPoint);

        const QString srcKey = !m.sourceDev.isEmpty() ? m.sourceDev : m.mountPoint;
        if (driveSeenSources[m.baseDrive].contains(srcKey))
            continue;
        struct statvfs sv{};
        if (statvfs(m.mountPoint.toUtf8().constData(), &sv) == 0 && sv.f_blocks > 0) {
            driveSeenSources[m.baseDrive].insert(srcKey);
            const quint64 frsize = sv.f_frsize > 0 ? static_cast<quint64>(sv.f_frsize) : static_cast<quint64>(sv.f_bsize);
            const quint64 total = static_cast<quint64>(sv.f_blocks) * frsize;
            const quint64 avail = static_cast<quint64>(sv.f_bfree) * frsize;
            driveFsTotal[m.baseDrive] += total;
            driveFsUsed[m.baseDrive] += (total > avail) ? (total - avail) : 0ULL;
        }
    }

    // 3. Parse /proc/diskstats for real-time read/write throughput, IOPS, queue depth, and %busy.
    QHash<QString, DriveSample> byName;
    for (auto it = m_staticDrives.constBegin(); it != m_staticDrives.constEnd(); ++it) {
        DriveSample ds;
        ds.name = it.key();
        ds.model = it.value().model;
        ds.transport = it.value().transport;
        ds.rotational = it.value().rotational;
        ds.isNvme = it.value().isNvme;
        ds.sizeBytes = it.value().sizeBytes;
        ds.fsTotalBytes = driveFsTotal.value(ds.name, 0ULL);
        ds.fsUsedBytes = driveFsUsed.value(ds.name, 0ULL);
        ds.mountPoints = driveMounts.value(ds.name);
        for (const QString &mp : ds.mountPoints) {
            const QString lbl = conciseMountLabel(mp);
            if (!ds.mountLabels.contains(lbl))
                ds.mountLabels.append(lbl);
        }
        if (!it.value().hwmonTempPath.isEmpty()) {
            const int mC = readSmallText(it.value().hwmonTempPath).toInt();
            if (mC > 1000 && mC < 150000)
                ds.tempC = mC / 1000;
        }
        byName.insert(ds.name, ds);
    }

    QFile df(QStringLiteral("/proc/diskstats"));
    if (df.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> lines = df.readAll().split('\n');
        for (const QByteArray &raw : lines) {
            const QList<QByteArray> parts = raw.trimmed().simplified().split(' ');
            if (parts.size() < 14)
                continue;
            const QString devName = QString::fromLatin1(parts[2]);
            if (!byName.contains(devName))
                continue;

            const quint64 readsDone = parts[3].toULongLong();
            const quint64 sectorsRead = parts[5].toULongLong();
            const quint64 writesDone = parts[7].toULongLong();
            const quint64 sectorsWritten = parts[9].toULongLong();
            const int inFlight = parts[11].toInt();
            const quint64 ioTicksMs = parts[12].toULongLong();

            auto &ds = byName[devName];
            ds.queueDepth = qMax(0, inFlight);
            ds.totalBytesRead = sectorsRead * kSectorSize;
            ds.totalBytesWritten = sectorsWritten * kSectorSize;

            if (m_prevDisk.contains(devName)) {
                const auto &prev = m_prevDisk[devName];
                const qint64 dtMs = nowMs - prev.timestampMs;
                if (dtMs > 50) {
                    const double dtSec = static_cast<double>(dtMs) / 1000.0;
                    if (sectorsRead >= prev.sectorsRead)
                        ds.readBytesPerSec = static_cast<double>(sectorsRead - prev.sectorsRead) * kSectorSize / dtSec;
                    if (sectorsWritten >= prev.sectorsWritten)
                        ds.writeBytesPerSec = static_cast<double>(sectorsWritten - prev.sectorsWritten) * kSectorSize / dtSec;
                    if (readsDone >= prev.readsCompleted)
                        ds.readIops = static_cast<double>(readsDone - prev.readsCompleted) / dtSec;
                    if (writesDone >= prev.writesCompleted)
                        ds.writeIops = static_cast<double>(writesDone - prev.writesCompleted) / dtSec;
                    if (ioTicksMs >= prev.ioTicksMs) {
                        const double busy = (static_cast<double>(ioTicksMs - prev.ioTicksMs) / static_cast<double>(dtMs)) * 100.0;
                        ds.busyPct = qBound(0, static_cast<int>(busy + 0.5), 100);
                    }
                }
            }
            m_prevDisk[devName] = DiskPrev{readsDone, sectorsRead, writesDone, sectorsWritten, ioTicksMs, nowMs};
        }
    }

    snap.drives = byName.values().toVector();
    std::sort(snap.drives.begin(), snap.drives.end(), [](const DriveSample &a, const DriveSample &b) {
        const int ra = driveSortRank(a);
        const int rb = driveSortRank(b);
        if (ra != rb)
            return ra < rb;
        return a.name < b.name;
    });

    return snap;
}
