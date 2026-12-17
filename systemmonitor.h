#ifndef SYSTEMMONITOR_H
#define SYSTEMMONITOR_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

struct CpuStats {
    bool valid = false;
    double percent = -1.0;
    QVector<double> cores;
};

struct MemoryStats {
    bool valid = false;
    qint64 usedBytes = 0;
    qint64 totalBytes = 0;
    qint64 availableBytes = 0;
    double percent = -1.0;
};

struct GpuStats {
    QString name;
    qint64 usedBytes = 0;
    qint64 totalBytes = 0;
    double percent = -1.0;
    bool usedKnown = true;
    bool shared = false;
};

struct SystemSample {
    CpuStats cpu;
    MemoryStats ram;
    MemoryStats swap;
    QString swapLabel = QStringLiteral("Swap");
    QVector<GpuStats> gpus;
    QString platform;
    QStringList notes;
};

// One small interface. Each operating system implements it in its own file,
// selected by CMake, so platform headers never leak into common code.
class SystemMonitorBackend {
public:
    virtual ~SystemMonitorBackend() = default;
    virtual QString platformName() const = 0;
    virtual SystemSample sample() = 0;
};

SystemMonitorBackend *createSystemMonitorBackend();

// Shared formatting helpers: GiB with one decimal, and percent with one decimal.
QString formatGiB(qint64 bytes);
QString formatPercent(double percent);
double bytesToGiB(qint64 bytes);
qint64 gibToBytes(double gib);

#endif // SYSTEMMONITOR_H
