#pragma once

#include <QHash>
#include <QString>
#include <QVector>
#include <QtGlobal>

struct GpuProcessSample {
    qint64 pid = 0;
    quint64 vramBytes = 0;
    int smUtil = 0;
    int memUtil = 0;
    int encUtil = 0;
    int decUtil = 0;
    bool isCompute = false;
    bool isGraphics = false;
};

struct GpuSnapshot {
    int index = 0;
    QString name;
    QString uuid;
    quint64 memUsedBytes = 0;
    quint64 memTotalBytes = 0;
    int gpuUtil = 0;
    int memUtil = 0;
    int tempC = 0;
    double powerW = 0.0;
    double powerLimitW = 0.0;
    QVector<GpuProcessSample> processes;
};

// Dynamically loads libnvidia-ml.so.1 so Enikk builds without CUDA headers and
// degrades cleanly on machines or test environments without NVIDIA GPUs.
class NvmlCollector {
public:
    NvmlCollector();
    ~NvmlCollector();

    NvmlCollector(const NvmlCollector &) = delete;
    NvmlCollector &operator=(const NvmlCollector &) = delete;

    bool isAvailable() const { return m_initialized; }
    QString statusMessage() const { return m_statusMessage; }

    QVector<GpuSnapshot> sample();

private:
    struct Impl;
    Impl *m_impl = nullptr;
    bool m_initialized = false;
    QString m_statusMessage;
};
