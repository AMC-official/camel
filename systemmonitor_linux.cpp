#include "systemmonitor.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStringList>
#include <algorithm>
#include <dlfcn.h>

namespace {

struct NvmlMemory {
    unsigned long long total;
    unsigned long long free;
    unsigned long long used;
};

using NvmlInit = int (*)();
using NvmlShutdown = int (*)();
using NvmlCount = int (*)(unsigned int *);
using NvmlHandle = int (*)(unsigned int, void **);
using NvmlMemoryInfo = int (*)(void *, NvmlMemory *);
using NvmlName = int (*)(void *, char *, unsigned int);

class LinuxBackend : public SystemMonitorBackend {
public:
    LinuxBackend()
    {
        m_prevCpu = readCpuTimes();
        loadNvml();
    }

    ~LinuxBackend() override
    {
        if (m_nvml && m_nvmlShutdown)
            m_nvmlShutdown();
        m_nvml = false;
        if (m_nvmlHandle)
            dlclose(m_nvmlHandle);
    }

    QString platformName() const override { return QStringLiteral("Linux"); }

    SystemSample sample() override
    {
        SystemSample s;
        s.platform = platformName();
        s.swapLabel = QStringLiteral("Swap");

        // ---- CPU: /proc/stat ----
        const QVector<QVector<quint64>> cur = readCpuTimes();
        if (!cur.isEmpty()) {
            CpuStats cpu;
            const QVector<quint64> &totalNow = cur.first();
            cpu.valid = computePercent(m_prevCpu.value(0), totalNow, &cpu.percent);
            for (int i = 1; i < cur.size(); ++i) {
                double p = -1.0;
                if (i < m_prevCpu.size() && computePercent(m_prevCpu.at(i), cur.at(i), &p))
                    cpu.cores.append(p);
                else
                    cpu.cores.append(-1.0);
            }
            s.cpu = cpu;
            m_prevCpu = cur;
        }

        // ---- RAM and swap: /proc/meminfo ----
        readMeminfo(&s);

        // ---- VRAM: NVML, nvidia-smi, then AMD sysfs ----
        s.gpus = readNvidiaNvml();
        if (s.gpus.isEmpty())
            s.gpus = readNvidiaSmi();
        if (s.gpus.isEmpty())
            s.gpus = readAmdSysfs();
        if (s.gpus.isEmpty())
            s.notes << QStringLiteral("No supported discrete GPU found");

        return s;
    }

private:
    QVector<QVector<quint64>> m_prevCpu;
    void *m_nvmlHandle = nullptr;
    bool m_nvml = false;
    NvmlShutdown m_nvmlShutdown = nullptr;
    NvmlCount m_nvmlCount = nullptr;
    NvmlHandle m_nvmlHandleForDevice = nullptr;
    NvmlMemoryInfo m_nvmlMemoryInfo = nullptr;
    NvmlName m_nvmlName = nullptr;

    static QVector<QVector<quint64>> readCpuTimes()
    {
        QVector<QVector<quint64>> out;
        QFile f(QStringLiteral("/proc/stat"));
        if (!f.open(QIODevice::ReadOnly))
            return out;
        // Read all at once: procfs reports size 0, so QFile::atEnd() can be
        // true before the first line on some Qt builds.
        const QByteArray data = f.readAll();
        for (const QByteArray &line : data.split('\n')) {
            if (!line.startsWith("cpu"))
                continue;
            const QList<QByteArray> parts = line.simplified().split(' ');
            if (parts.size() < 5)
                continue;
            // "cpu ..." = total; "cpu0 ..." = core 0.
            const QByteArray label = parts.at(0);
            const bool total = (label == "cpu");
            if (!total && (label.size() < 4 || label.at(3) < '0' || label.at(3) > '9'))
                continue;
            QVector<quint64> vals;
            for (int i = 1; i < parts.size(); ++i) {
                bool ok = false;
                const quint64 v = parts.at(i).toULongLong(&ok);
                if (ok)
                    vals.append(v);
            }
            if (vals.size() < 4)
                continue;
            if (total)
                out.prepend(vals);
            else
                out.append(vals);
        }
        return out;
    }

    static bool computePercent(const QVector<quint64> &prev, const QVector<quint64> &now,
                               double *out)
    {
        if (prev.isEmpty() || prev.size() != now.size())
            return false;
        quint64 dTotal = 0;
        quint64 dIdle = 0;
        for (int i = 0; i < now.size(); ++i) {
            const quint64 delta = now.at(i) >= prev.at(i) ? now.at(i) - prev.at(i) : 0;
            dTotal += delta;
            // fields: user nice system idle iowait irq softirq steal ...
            if (i == 3 || i == 4)
                dIdle += delta;
        }
        if (dTotal == 0)
            return false;
        const double pct = 100.0 * static_cast<double>(dTotal - dIdle) / static_cast<double>(dTotal);
        *out = std::clamp(pct, 0.0, 100.0);
        return true;
    }

    static void readMeminfo(SystemSample *s)
    {
        QFile f(QStringLiteral("/proc/meminfo"));
        if (!f.open(QIODevice::ReadOnly))
            return;
        qint64 memTotal = -1, memAvail = -1, memFree = -1, buffers = 0, cached = 0;
        qint64 swapTotal = -1, swapFree = -1;
        const QByteArray data = f.readAll();
        for (const QByteArray &line : data.split('\n')) {
            const int colon = line.indexOf(':');
            if (colon < 0)
                continue;
            const QByteArray key = line.left(colon);
            const QList<QByteArray> parts = line.mid(colon + 1).simplified().split(' ');
            if (parts.isEmpty())
                continue;
            bool ok = false;
            const qint64 kb = parts.first().toLongLong(&ok);
            if (!ok)
                continue;
            const qint64 bytes = kb * 1024;
            if (key == "MemTotal") memTotal = bytes;
            else if (key == "MemAvailable") memAvail = bytes;
            else if (key == "MemFree") memFree = bytes;
            else if (key == "Buffers") buffers = bytes;
            else if (key == "Cached") cached = bytes;
            else if (key == "SwapTotal") swapTotal = bytes;
            else if (key == "SwapFree") swapFree = bytes;
        }
        if (memTotal > 0) {
            if (memAvail < 0 && memFree >= 0)
                memAvail = memFree + buffers + cached;
            if (memAvail >= 0) {
                const qint64 used = qBound<qint64>(0, memTotal - memAvail, memTotal);
                s->ram.valid = true;
                s->ram.totalBytes = memTotal;
                s->ram.usedBytes = used;
                s->ram.availableBytes = memAvail;
                s->ram.percent = 100.0 * static_cast<double>(used) / static_cast<double>(memTotal);
            }
        }
        if (swapTotal >= 0 && swapFree >= 0) {
            const qint64 used = qBound<qint64>(0, swapTotal - swapFree, swapTotal);
            s->swap.valid = true;
            s->swap.totalBytes = swapTotal;
            s->swap.usedBytes = used;
            s->swap.percent = swapTotal > 0
                                  ? 100.0 * static_cast<double>(used) / static_cast<double>(swapTotal)
                                  : 0.0;
        }
    }

    void loadNvml()
    {
        for (const char *lib : {"libnvidia-ml.so.1", "libnvidia-ml.so"}) {
            m_nvmlHandle = dlopen(lib, RTLD_LAZY | RTLD_LOCAL);
            if (m_nvmlHandle)
                break;
        }
        if (!m_nvmlHandle)
            return;
        auto init = reinterpret_cast<NvmlInit>(dlsym(m_nvmlHandle, "nvmlInit_v2"));
        m_nvmlShutdown = reinterpret_cast<NvmlShutdown>(dlsym(m_nvmlHandle, "nvmlShutdown"));
        m_nvmlCount = reinterpret_cast<NvmlCount>(dlsym(m_nvmlHandle, "nvmlDeviceGetCount_v2"));
        m_nvmlHandleForDevice = reinterpret_cast<NvmlHandle>(dlsym(m_nvmlHandle, "nvmlDeviceGetHandleByIndex_v2"));
        m_nvmlMemoryInfo = reinterpret_cast<NvmlMemoryInfo>(dlsym(m_nvmlHandle, "nvmlDeviceGetMemoryInfo"));
        m_nvmlName = reinterpret_cast<NvmlName>(dlsym(m_nvmlHandle, "nvmlDeviceGetName"));
        if (!init || !m_nvmlCount || !m_nvmlHandleForDevice || !m_nvmlMemoryInfo) {
            dlclose(m_nvmlHandle);
            m_nvmlHandle = nullptr;
            return;
        }
        m_nvml = (init() == 0);
    }

    QVector<GpuStats> readNvidiaNvml()
    {
        QVector<GpuStats> out;
        if (!m_nvml || !m_nvmlCount || !m_nvmlHandleForDevice || !m_nvmlMemoryInfo)
            return out;
        unsigned int count = 0;
        if (m_nvmlCount(&count) != 0)
            return out;
        for (unsigned int i = 0; i < count; ++i) {
            void *dev = nullptr;
            if (m_nvmlHandleForDevice(i, &dev) != 0 || !dev)
                continue;
            NvmlMemory mem{};
            if (m_nvmlMemoryInfo(dev, &mem) != 0 || mem.total == 0)
                continue;
            GpuStats g;
            g.usedBytes = static_cast<qint64>(mem.used);
            g.totalBytes = static_cast<qint64>(mem.total);
            g.percent = 100.0 * static_cast<double>(g.usedBytes) / static_cast<double>(g.totalBytes);
            char name[128] = {};
            if (m_nvmlName && m_nvmlName(dev, name, sizeof(name)) == 0 && name[0])
                g.name = QString::fromLocal8Bit(name);
            else
                g.name = QStringLiteral("NVIDIA GPU %1").arg(i);
            out.append(g);
        }
        return out;
    }

    static QVector<GpuStats> readNvidiaSmi()
    {
        QVector<GpuStats> out;
        QProcess p;
        p.start(QStringLiteral("nvidia-smi"),
                {QStringLiteral("--query-gpu=name,memory.used,memory.total"),
                 QStringLiteral("--format=csv,noheader,nounits")});
        if (!p.waitForStarted(300))
            return out;
        if (!p.waitForFinished(1200)) {
            p.kill();
            p.waitForFinished(200);
            return out;
        }
        if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
            return out;
        const QString text = QString::fromUtf8(p.readAllStandardOutput());
        for (const QString &line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const QStringList cols = line.split(QLatin1Char(','));
            if (cols.size() < 3)
                continue;
            bool okUsed = false, okTotal = false;
            const double usedMiB = cols.at(1).trimmed().toDouble(&okUsed);
            const double totalMiB = cols.at(2).trimmed().toDouble(&okTotal);
            if (!okUsed || !okTotal || totalMiB <= 0)
                continue;
            GpuStats g;
            g.name = cols.at(0).trimmed();
            g.usedBytes = static_cast<qint64>(usedMiB * 1024.0 * 1024.0);
            g.totalBytes = static_cast<qint64>(totalMiB * 1024.0 * 1024.0);
            g.percent = 100.0 * static_cast<double>(g.usedBytes) / static_cast<double>(g.totalBytes);
            out.append(g);
        }
        return out;
    }

    static QVector<GpuStats> readAmdSysfs()
    {
        QVector<GpuStats> out;
        QDir drm(QStringLiteral("/sys/class/drm"));
        const QStringList cards = drm.entryList({QStringLiteral("card[0-9]*")},
                                                QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &card : cards) {
            const QString base = drm.filePath(card) + QStringLiteral("/device/");
            QFile usedF(base + QStringLiteral("mem_info_vram_used"));
            QFile totalF(base + QStringLiteral("mem_info_vram_total"));
            if (!usedF.open(QIODevice::ReadOnly) || !totalF.open(QIODevice::ReadOnly))
                continue;
            bool okU = false, okT = false;
            const qint64 used = usedF.readAll().trimmed().toLongLong(&okU);
            const qint64 total = totalF.readAll().trimmed().toLongLong(&okT);
            if (!okU || !okT || total <= 0)
                continue;
            GpuStats g;
            g.name = QStringLiteral("AMD GPU (%1)").arg(card);
            g.usedBytes = qBound<qint64>(0, used, total);
            g.totalBytes = total;
            g.percent = 100.0 * static_cast<double>(g.usedBytes) / static_cast<double>(g.totalBytes);
            out.append(g);
        }
        return out;
    }
};

} // namespace

SystemMonitorBackend *createSystemMonitorBackend()
{
    return new LinuxBackend();
}
