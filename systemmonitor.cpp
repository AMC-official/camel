#include "systemmonitor.h"

#include <QString>

QString formatGiB(qint64 bytes)
{
    if (bytes < 0)
        return QStringLiteral("N/A");
    return QString::number(bytesToGiB(bytes), 'f', 1) + QStringLiteral(" GiB");
}

QString formatPercent(double percent)
{
    if (percent < 0.0)
        return QStringLiteral("N/A");
    return QString::number(percent, 'f', 1) + QStringLiteral(" %");
}

double bytesToGiB(qint64 bytes)
{
    return static_cast<double>(bytes) / 1073741824.0;
}

qint64 gibToBytes(double gib)
{
    return static_cast<qint64>(gib * 1073741824.0);
}
