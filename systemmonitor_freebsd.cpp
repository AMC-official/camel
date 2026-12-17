#include "systemmonitor.h"

#include <QByteArray>
#include <QProcess>
#include <QStringList>
#include <algorithm>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <vm/swap_pager.h>

namespace {

long readSysctlLong(const char *name, long fallback = -1)
{
    long value = 0;
    size_t size = sizeof(value);
    if (sysctlbyname(name, &value, &size, nullptr, 0) != 0)
        return fallback;
    return value;
}

int readSysctlInt(const char *name, int fallback = -1)
{
    int value = 0;
    size_t size = sizeof(value);
    if (sysctlbyname(name, &value, &size, nullptr, 0) != 0)
        return fallback;
    return value;
}

class FreeBsdBackend : public SystemMonitorBackend {
public:
    FreeBsdBackend()
    {
        m_prevCpu = readCpTimes();
        m_pageSize = readSysctlLong("hw.pagesize", 4096);
    }

    QString platformName() const override { return QStringLiteral("FreeBSD"); }

    SystemSample sample() override
    {
        SystemSample s;
        s.platform = platformName();
        s.swapLabel = QStringLiteral("Swap");

        const QVector<QVector<quint64>> cur = readCpTimes();
        if (!cur.isEmpty()) {
            CpuStats cpu;
            if (computePercent(m_prevCpu.value(0), cur.value(0), &cpu.percent))
                cpu.valid = true;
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

        // RAM: hw.physmem and vm.stats.vm.* pages; no /proc dependency.
        const qint64 total = static_cast<qint64>(readSysctlLong("hw.physmem", 0));
        const qint64 page = m_pageSize > 0 ? m_pageSize : 4096;
        const qint64 freePages = readSysctlInt("vm.stats.vm.v_free_count", 0);
        const qint64 inactivePages = readSysctlInt("vm.stats.vm.v_inactive_count", 0);
        const qint64 cachePages = readSysctlInt("vm.stats.vm.v_cache_count", 0);
        if (total > 0 && freePages >= 0) {
            qint64 avail = (freePages + inactivePages + cachePages) * page;
            avail = qBound<qint64>(0, avail, total);
            s.ram.valid = true;
            s.ram.totalBytes = total;
            s.ram.usedBytes = total - avail;
            s.ram.availableBytes = avail;
            s.ram.percent = 100.0 * static_cast<double>(s.ram.usedBytes) / static_cast<double>(total);
        }

        // Swap: vm.swap_info MIB entries.
        int mib[4] = {};
        size_t mibLen = 4;
        if (sysctlnametomib("vm.swap_info", mib, &mibLen) == 0) {
            qint64 swapTotal = 0;
            qint64 swapUsed = 0;
            for (int i = 0; i < 32; ++i) {
                int idx = i;
                mib[mibLen] = idx;
                struct xswdev xsw{};
                size_t sz = sizeof(xsw);
                if (sysctl(mib, mibLen + 1, &xsw, &sz, nullptr, 0) != 0)
                    break;
                swapTotal += static_cast<qint64>(xsw.xsw_nblks) * page;
                swapUsed += static_cast<qint64>(xsw.xsw_used) * page;
            }
            if (swapTotal >= 0) {
                swapUsed = qBound<qint64>(0, swapUsed, swapTotal);
                s.swap.valid = true;
                s.swap.totalBytes = swapTotal;
                s.swap.usedBytes = swapUsed;
                s.swap.percent = swapTotal > 0
                                     ? 100.0 * static_cast<double>(swapUsed) / static_cast<double>(swapTotal)
                                     : 0.0;
            }
        }

        s.gpus = readNvidiaSmi();
        if (s.gpus.isEmpty())
            s.notes << QStringLiteral("No NVIDIA GPU reported (VRAM N/A)");
        return s;
    }

private:
    QVector<QVector<quint64>> m_prevCpu;
    long m_pageSize = 4096;

    static QVector<QVector<quint64>> readCpTimes()
    {
        QVector<QVector<quint64>> out;
        const bool perCpu = readSysctlLong("kern.smp.cpus", 1) > 0;
        QByteArray buf;
        if (perCpu) {
            size_t sz = 0;
            if (sysctlbyname("kern.cp_times", nullptr, &sz, nullptr, 0) == 0 && sz > 0) {
                buf.resize(static_cast<int>(sz));
                if (sysctlbyname("kern.cp_times", buf.data(), &sz, nullptr, 0) != 0)
                    buf.clear();
            }
        }
        if (buf.isEmpty()) {
            size_t sz = 0;
            if (sysctlbyname("kern.cp_time", nullptr, &sz, nullptr, 0) == 0 && sz > 0) {
                buf.resize(static_cast<int>(sz));
                if (sysctlbyname("kern.cp_time", buf.data(), &sz, nullptr, 0) != 0)
                    buf.clear();
            }
        }
        if (buf.isEmpty())
            return out;
        const int states = 5; // user, nice, sys, intr, idle
        const int n = buf.size() / static_cast<int>(sizeof(long)) / states;
        const long *vals = reinterpret_cast<const long *>(buf.constData());
        QVector<quint64> total(states, 0);
        for (int c = 0; c < n; ++c) {
            QVector<quint64> core;
            for (int k = 0; k < states; ++k) {
                const quint64 v = static_cast<quint64>(vals[c * states + k]);
                core.append(v);
                total[k] += v;
            }
            out.append(core);
        }
        if (!out.isEmpty())
            out.prepend(total);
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
            if (i == now.size() - 1) // idle is the last state
                dIdle += delta;
        }
        if (dTotal == 0)
            return false;
        *out = std::clamp(100.0 * static_cast<double>(dTotal - dIdle)
                              / static_cast<double>(dTotal), 0.0, 100.0);
        return true;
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
        for (const QString &line : QString::fromUtf8(p.readAllStandardOutput())
                                      .split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const QStringList cols = line.split(QLatin1Char(','));
            if (cols.size() < 3)
                continue;
            bool okU = false, okT = false;
            const double usedMiB = cols.at(1).trimmed().toDouble(&okU);
            const double totalMiB = cols.at(2).trimmed().toDouble(&okT);
            if (!okU || !okT || totalMiB <= 0)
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
};

} // namespace

SystemMonitorBackend *createSystemMonitorBackend()
{
    return new FreeBsdBackend();
}
