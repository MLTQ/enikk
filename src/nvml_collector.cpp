#include "nvml_collector.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <dirent.h>
#include <dlfcn.h>
#include <unistd.h>

namespace {

using nvmlReturn_t = int;
using nvmlDevice_t = void *;

constexpr nvmlReturn_t kNvmlSuccess = 0;
constexpr nvmlReturn_t kNvmlErrorInsufficientSize = 7;
constexpr unsigned int kNvmlTempGpu = 0;
constexpr unsigned long long kNvmlValueNotAvailable = ~0ULL;

struct NvmlMemory {
    unsigned long long total;
    unsigned long long free;
    unsigned long long used;
};

struct NvmlUtilization {
    unsigned int gpu;
    unsigned int memory;
};

struct NvmlProcessInfoV2 {
    unsigned int pid;
    unsigned long long usedGpuMemory;
    unsigned int gpuInstanceId;
    unsigned int computeInstanceId;
};

struct NvmlProcessUtilSample {
    unsigned int pid;
    unsigned long long timeStamp;
    unsigned int smUtil;
    unsigned int memUtil;
    unsigned int encUtil;
    unsigned int decUtil;
};

using FnInit = nvmlReturn_t (*)();
using FnShutdown = nvmlReturn_t (*)();
using FnGetCount = nvmlReturn_t (*)(unsigned int *);
using FnGetHandle = nvmlReturn_t (*)(unsigned int, nvmlDevice_t *);
using FnGetString = nvmlReturn_t (*)(nvmlDevice_t, char *, unsigned int);
using FnGetMemory = nvmlReturn_t (*)(nvmlDevice_t, NvmlMemory *);
using FnGetUtil = nvmlReturn_t (*)(nvmlDevice_t, NvmlUtilization *);
using FnGetTemp = nvmlReturn_t (*)(nvmlDevice_t, unsigned int, unsigned int *);
using FnGetUint = nvmlReturn_t (*)(nvmlDevice_t, unsigned int *);
using FnGetProcs = nvmlReturn_t (*)(nvmlDevice_t, unsigned int *, NvmlProcessInfoV2 *);
using FnGetProcUtil = nvmlReturn_t (*)(nvmlDevice_t, NvmlProcessUtilSample *, unsigned int *, unsigned long long);

template <typename Fn>
Fn resolveAny(void *handle, std::initializer_list<const char *> names) {
    for (const char *name : names) {
        if (void *sym = dlsym(handle, name))
            return reinterpret_cast<Fn>(sym);
    }
    return nullptr;
}

QString readTrimmed(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.read(256)).trimmed();
}

// Linux amdgpu DRM sysfs collector so AMD/ROCm and hybrid NVIDIA+AMD rigs work
// automatically with zero extra libraries.
void appendAmdSysfsGpus(QVector<GpuSnapshot> &out) {
    QDir drmDir(QStringLiteral("/sys/class/drm"));
    const QStringList cards = drmDir.entryList({QStringLiteral("card[0-9]*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    QHash<QString, int> pciToOutIdx;
    for (const QString &card : cards) {
        if (card.contains('-'))
            continue;
        const QString devPath = drmDir.filePath(card + QStringLiteral("/device"));
        if (readTrimmed(devPath + QStringLiteral("/vendor")).toLower() != QLatin1String("0x1002"))
            continue;
        const quint64 total = readTrimmed(devPath + QStringLiteral("/mem_info_vram_total")).toULongLong();
        if (total == 0)
            continue;

        GpuSnapshot gpu;
        gpu.index = out.size();
        const QString pciSlot = QFileInfo(devPath).canonicalFilePath().section('/', -1);
        gpu.uuid = QStringLiteral("AMD-%1").arg(pciSlot);
        QString prod = readTrimmed(devPath + QStringLiteral("/product_name"));
        if (prod.isEmpty())
            prod = QStringLiteral("AMD Radeon (%1)").arg(card);
        gpu.name = prod;
        gpu.memTotalBytes = total;
        gpu.memUsedBytes = readTrimmed(devPath + QStringLiteral("/mem_info_vram_used")).toULongLong();
        gpu.gpuUtil = readTrimmed(devPath + QStringLiteral("/gpu_busy_percent")).toInt();

        QDir hwmonDir(devPath + QStringLiteral("/hwmon"));
        const QStringList hwmons = hwmonDir.entryList({QStringLiteral("hwmon*")}, QDir::Dirs | QDir::NoDotAndDotDot);
        if (!hwmons.isEmpty()) {
            const QString hPath = hwmonDir.filePath(hwmons.first());
            const int tempMilli = readTrimmed(hPath + QStringLiteral("/temp1_input")).toInt();
            if (tempMilli > 0)
                gpu.tempC = tempMilli / 1000;
            const quint64 powerMicro = readTrimmed(hPath + QStringLiteral("/power1_average")).toULongLong();
            if (powerMicro > 0)
                gpu.powerW = static_cast<double>(powerMicro) / 1000000.0;
            const quint64 capMicro = readTrimmed(hPath + QStringLiteral("/power1_cap")).toULongLong();
            if (capMicro > 0)
                gpu.powerLimitW = static_cast<double>(capMicro) / 1000000.0;
        }

        pciToOutIdx.insert(pciSlot, out.size());
        out.append(gpu);
    }

    if (pciToOutIdx.isEmpty())
        return;

    // Resolve per-PID AMD VRAM allocations from /proc/<pid>/fdinfo/* (drm-memory-vram).
    QHash<int, QHash<qint64, quint64>> gpuPidVram;
    DIR *procDir = opendir("/proc");
    if (!procDir)
        return;
    while (dirent *ent = readdir(procDir)) {
        if (ent->d_name[0] < '0' || ent->d_name[0] > '9')
            continue;
        const qint64 pid = QByteArray(ent->d_name).toLongLong();
        const QString fdInfoPath = QStringLiteral("/proc/%1/fdinfo").arg(pid);
        DIR *fdir = opendir(fdInfoPath.toUtf8().constData());
        if (!fdir)
            continue;
        while (dirent *fent = readdir(fdir)) {
            if (fent->d_name[0] == '.')
                continue;
            QFile f(fdInfoPath + QLatin1Char('/') + QString::fromLatin1(fent->d_name));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QByteArray txt = f.read(2048);
            if (!txt.contains("drm-memory-vram:"))
                continue;
            QString pdev;
            quint64 vramBytes = 0;
            for (const QByteArray &line : txt.split('\n')) {
                if (line.startsWith("drm-pdev:")) {
                    pdev = QString::fromLatin1(line.mid(9)).trimmed();
                } else if (line.startsWith("drm-memory-vram:")) {
                    const QString val = QString::fromLatin1(line.mid(16)).trimmed();
                    const quint64 num = val.section(' ', 0, 0).toULongLong();
                    if (val.contains(QLatin1String("MiB")))
                        vramBytes = num * 1024ULL * 1024ULL;
                    else if (val.contains(QLatin1String("KiB")))
                        vramBytes = num * 1024ULL;
                    else
                        vramBytes = num;
                }
            }
            if (vramBytes > 0 && pciToOutIdx.contains(pdev)) {
                const int outIdx = pciToOutIdx.value(pdev);
                gpuPidVram[outIdx][pid] = qMax(gpuPidVram[outIdx].value(pid, 0ULL), vramBytes);
            }
        }
        closedir(fdir);
    }
    closedir(procDir);

    for (auto it = gpuPidVram.begin(); it != gpuPidVram.end(); ++it) {
        auto &gpu = out[it.key()];
        for (auto pit = it.value().begin(); pit != it.value().end(); ++pit) {
            GpuProcessSample ps;
            ps.pid = pit.key();
            ps.vramBytes = pit.value();
            ps.isCompute = true;
            gpu.processes.append(ps);
        }
    }
}

} // namespace

struct NvmlCollector::Impl {
    void *handle = nullptr;
    FnInit init = nullptr;
    FnShutdown shutdown = nullptr;
    FnGetCount getCount = nullptr;
    FnGetHandle getHandle = nullptr;
    FnGetString getName = nullptr;
    FnGetString getUuid = nullptr;
    FnGetMemory getMemory = nullptr;
    FnGetUtil getUtil = nullptr;
    FnGetTemp getTemp = nullptr;
    FnGetUint getPowerUsage = nullptr;
    FnGetUint getPowerLimit = nullptr;
    FnGetProcs getComputeProcs = nullptr;
    FnGetProcs getGraphicsProcs = nullptr;
    FnGetProcUtil getProcUtil = nullptr;

    QHash<int, unsigned long long> lastUtilTimestamp;
    QHash<int, qint64> lastUtilWallMs;
    QHash<int, QHash<qint64, NvmlProcessUtilSample>> cachedProcUtil;
};

NvmlCollector::NvmlCollector() : m_impl(new Impl) {
    m_impl->handle = dlopen("libnvidia-ml.so.1", RTLD_LAZY);
    if (!m_impl->handle)
        m_impl->handle = dlopen("libnvidia-ml.so", RTLD_LAZY);
    if (!m_impl->handle) {
        m_statusMessage = QStringLiteral("NVIDIA NVML library (libnvidia-ml.so.1) not found");
        return;
    }

    m_impl->init = resolveAny<FnInit>(m_impl->handle, {"nvmlInit_v2", "nvmlInit"});
    m_impl->shutdown = resolveAny<FnShutdown>(m_impl->handle, {"nvmlShutdown"});
    m_impl->getCount = resolveAny<FnGetCount>(m_impl->handle, {"nvmlDeviceGetCount_v2", "nvmlDeviceGetCount"});
    m_impl->getHandle = resolveAny<FnGetHandle>(m_impl->handle, {"nvmlDeviceGetHandleByIndex_v2", "nvmlDeviceGetHandleByIndex"});
    m_impl->getName = resolveAny<FnGetString>(m_impl->handle, {"nvmlDeviceGetName"});
    m_impl->getUuid = resolveAny<FnGetString>(m_impl->handle, {"nvmlDeviceGetUUID"});
    m_impl->getMemory = resolveAny<FnGetMemory>(m_impl->handle, {"nvmlDeviceGetMemoryInfo"});
    m_impl->getUtil = resolveAny<FnGetUtil>(m_impl->handle, {"nvmlDeviceGetUtilizationRates"});
    m_impl->getTemp = resolveAny<FnGetTemp>(m_impl->handle, {"nvmlDeviceGetTemperature"});
    m_impl->getPowerUsage = resolveAny<FnGetUint>(m_impl->handle, {"nvmlDeviceGetPowerUsage"});
    m_impl->getPowerLimit = resolveAny<FnGetUint>(m_impl->handle, {"nvmlDeviceGetPowerManagementLimit"});
    m_impl->getComputeProcs = resolveAny<FnGetProcs>(m_impl->handle, {
        "nvmlDeviceGetComputeRunningProcesses_v3",
        "nvmlDeviceGetComputeRunningProcesses_v2"
    });
    m_impl->getGraphicsProcs = resolveAny<FnGetProcs>(m_impl->handle, {
        "nvmlDeviceGetGraphicsRunningProcesses_v3",
        "nvmlDeviceGetGraphicsRunningProcesses_v2"
    });
    m_impl->getProcUtil = resolveAny<FnGetProcUtil>(m_impl->handle, {"nvmlDeviceGetProcessUtilization"});

    if (!m_impl->init || !m_impl->getCount || !m_impl->getHandle) {
        m_statusMessage = QStringLiteral("NVML symbols incomplete in libnvidia-ml.so.1");
        return;
    }

    const nvmlReturn_t rc = m_impl->init();
    if (rc != kNvmlSuccess) {
        m_statusMessage = QStringLiteral("nvmlInit failed (code %1)").arg(rc);
        return;
    }

    m_initialized = true;
    m_statusMessage = QStringLiteral("NVML active");
}

NvmlCollector::~NvmlCollector() {
    if (m_initialized && m_impl->shutdown)
        m_impl->shutdown();
    if (m_impl->handle)
        dlclose(m_impl->handle);
    delete m_impl;
}

QVector<GpuSnapshot> NvmlCollector::sample() {
    QVector<GpuSnapshot> out;
    unsigned int count = 0;
    if (m_initialized && m_impl->getCount(&count) == kNvmlSuccess && count > 0) {
        out.reserve(static_cast<int>(count));
        for (unsigned int i = 0; i < count; ++i) {
        nvmlDevice_t dev = nullptr;
        if (m_impl->getHandle(i, &dev) != kNvmlSuccess || !dev)
            continue;

        GpuSnapshot gpu;
        gpu.index = static_cast<int>(i);

        char buf[128] = {};
        if (m_impl->getName && m_impl->getName(dev, buf, sizeof(buf)) == kNvmlSuccess)
            gpu.name = QString::fromUtf8(buf);
        else
            gpu.name = QStringLiteral("GPU %1").arg(i);

        char uuidBuf[128] = {};
        if (m_impl->getUuid && m_impl->getUuid(dev, uuidBuf, sizeof(uuidBuf)) == kNvmlSuccess)
            gpu.uuid = QString::fromUtf8(uuidBuf);

        NvmlMemory mem{};
        if (m_impl->getMemory && m_impl->getMemory(dev, &mem) == kNvmlSuccess) {
            gpu.memTotalBytes = mem.total;
            gpu.memUsedBytes = mem.used;
        }

        NvmlUtilization util{};
        if (m_impl->getUtil && m_impl->getUtil(dev, &util) == kNvmlSuccess) {
            gpu.gpuUtil = static_cast<int>(util.gpu);
            gpu.memUtil = static_cast<int>(util.memory);
        }

        unsigned int temp = 0;
        if (m_impl->getTemp && m_impl->getTemp(dev, kNvmlTempGpu, &temp) == kNvmlSuccess)
            gpu.tempC = static_cast<int>(temp);

        unsigned int powerMw = 0;
        if (m_impl->getPowerUsage && m_impl->getPowerUsage(dev, &powerMw) == kNvmlSuccess)
            gpu.powerW = static_cast<double>(powerMw) / 1000.0;

        unsigned int limitMw = 0;
        if (m_impl->getPowerLimit && m_impl->getPowerLimit(dev, &limitMw) == kNvmlSuccess)
            gpu.powerLimitW = static_cast<double>(limitMw) / 1000.0;

        // Collect recent per-PID utilization samples before merging into process entries.
        // NVML updates its internal buffer roughly once per second, while Enikk polls at
        // 500ms; hold fresh readings for ~1.4s before decaying so steady loads never sawtooth.
        auto &procUtilMap = m_impl->cachedProcUtil[gpu.index];
        const qint64 nowWallMs = QDateTime::currentMSecsSinceEpoch();
        if (m_impl->getProcUtil) {
            unsigned int sampleCount = 64;
            QVector<NvmlProcessUtilSample> samples(static_cast<int>(sampleCount));
            const unsigned long long since = m_impl->lastUtilTimestamp.value(gpu.index, 0ULL);
            nvmlReturn_t rc = m_impl->getProcUtil(dev, samples.data(), &sampleCount, since);
            if (rc == kNvmlErrorInsufficientSize && sampleCount > 0 && sampleCount < 4096) {
                samples.resize(static_cast<int>(sampleCount));
                rc = m_impl->getProcUtil(dev, samples.data(), &sampleCount, since);
            }
            bool gotFresh = false;
            if (rc == kNvmlSuccess) {
                unsigned long long newest = since;
                QHash<qint64, NvmlProcessUtilSample> fresh;
                for (unsigned int s = 0; s < sampleCount; ++s) {
                    const auto &entry = samples[static_cast<int>(s)];
                    if (entry.timeStamp > newest)
                        newest = entry.timeStamp;
                    const qint64 pid = static_cast<qint64>(entry.pid);
                    if (!fresh.contains(pid) || entry.timeStamp >= fresh[pid].timeStamp)
                        fresh[pid] = entry;
                }
                if (newest > since) {
                    m_impl->lastUtilTimestamp[gpu.index] = newest;
                    m_impl->lastUtilWallMs[gpu.index] = nowWallMs;
                    procUtilMap = fresh;
                    gotFresh = true;
                }
            }
            if (!gotFresh) {
                const qint64 staleMs = nowWallMs - m_impl->lastUtilWallMs.value(gpu.index, 0);
                if (staleMs > 2600) {
                    procUtilMap.clear();
                } else if (staleMs > 1400) {
                    for (auto it = procUtilMap.begin(); it != procUtilMap.end(); ++it) {
                        it->smUtil = it->smUtil / 2;
                        it->memUtil = it->memUtil / 2;
                    }
                }
            }
        }

        QHash<qint64, GpuProcessSample> merged;
        auto collectProcs = [&](FnGetProcs fn, bool isCompute) {
            if (!fn)
                return;
            unsigned int n = 64;
            QVector<NvmlProcessInfoV2> list(static_cast<int>(n));
            nvmlReturn_t rc = fn(dev, &n, list.data());
            if (rc == kNvmlErrorInsufficientSize && n > 0 && n < 4096) {
                list.resize(static_cast<int>(n));
                rc = fn(dev, &n, list.data());
            }
            if (rc != kNvmlSuccess)
                return;
            for (unsigned int k = 0; k < n; ++k) {
                const auto &p = list[static_cast<int>(k)];
                const qint64 pid = static_cast<qint64>(p.pid);
                if (pid <= 0)
                    continue;
                auto &dst = merged[pid];
                dst.pid = pid;
                if (p.usedGpuMemory != kNvmlValueNotAvailable && p.usedGpuMemory > dst.vramBytes)
                    dst.vramBytes = p.usedGpuMemory;
                if (isCompute)
                    dst.isCompute = true;
                else
                    dst.isGraphics = true;
            }
        };

        collectProcs(m_impl->getComputeProcs, true);
        collectProcs(m_impl->getGraphicsProcs, false);

        for (auto it = merged.begin(); it != merged.end(); ++it) {
            GpuProcessSample sample = it.value();
            if (procUtilMap.contains(sample.pid)) {
                const auto &u = procUtilMap.value(sample.pid);
                sample.smUtil = static_cast<int>(u.smUtil);
                sample.memUtil = static_cast<int>(u.memUtil);
                sample.encUtil = static_cast<int>(u.encUtil);
                sample.decUtil = static_cast<int>(u.decUtil);
            }
            gpu.processes.append(sample);
        }

        out.append(gpu);
        }
    }

    // Append any AMD GPUs via Linux amdgpu DRM sysfs (supports AMD-only and hybrid NVIDIA+AMD rigs).
    appendAmdSysfsGpus(out);
    if (!m_initialized && !out.isEmpty())
        m_statusMessage = QStringLiteral("AMD DRM sysfs active");
    return out;
}
