#include "format.h"

#include <QLocale>

#include <cmath>

namespace format {

QString percent(double value)
{
    return QLocale().toString(value, 'f', 1) + QLatin1Char('%');
}

QString degrees(const std::optional<double>& celsius)
{
    return celsius ? QStringLiteral("%1 °C").arg(std::lround(*celsius)) : QString();
}

QString megabytes(quint64 bytes)
{
    return QLocale().toString(double(bytes) / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB");
}

QString megabytesPerSecond(double bytes)
{
    return QLocale().toString(bytes / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB/s");
}

QString megabits(double bytesPerSecond)
{
    return QLocale().toString(bytesPerSecond * 8.0 / 1e6, 'f', 1) + QStringLiteral(" Mbps");
}

QString gigabytes(quint64 bytes)
{
    return QLocale().toString(double(bytes) / (1024.0 * 1024.0 * 1024.0), 'f', 1) + QStringLiteral(" GB");
}

namespace {

QString scaled(double value, double base, const char* const units[4])
{
    int unit = 0;
    while (value >= base && unit < 3) {
        value /= base;
        ++unit;
    }
    return QLocale().toString(value, 'f', unit == 0 || value >= 100 ? 0 : 1) + QLatin1Char(' ') + QLatin1String(units[unit]);
}

} // namespace

QString bytes(quint64 bytes)
{
    static const char* const units[4] = {"KB", "MB", "GB", "TB"};
    return scaled(double(bytes) / 1024.0, 1024.0, units);
}

QString byteRate(double bytes)
{
    static const char* const units[4] = {"KB/s", "MB/s", "GB/s", "TB/s"};
    return scaled(bytes / 1024.0, 1024.0, units);
}

QString bitRate(double bytes)
{
    static const char* const units[4] = {"Kbps", "Mbps", "Gbps", "Tbps"};
    return scaled(bytes * 8.0 / 1000.0, 1000.0, units);
}

QString duration(quint64 seconds)
{
    return QStringLiteral("%1:%2:%3:%4")
        .arg(seconds / 86400)
        .arg(seconds / 3600 % 24, 2, 10, QLatin1Char('0'))
        .arg(seconds / 60 % 60, 2, 10, QLatin1Char('0'))
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QString state(char code)
{
    switch (code) {
    case 'R': return QStringLiteral("Running");
    case 'S': return QStringLiteral("Sleeping");
    case 'I': return QStringLiteral("Idle");
    case 'D': return QStringLiteral("Waiting for disk");
    case 'T': return QStringLiteral("Suspended");
    case 't': return QStringLiteral("Traced");
    case 'Z': return QStringLiteral("Zombie");
    case 'X': return QStringLiteral("Dead");
    default: break;
    }
    return QString(QLatin1Char(code));
}

} // namespace format
