#include "format.h"

#include <QLocale>

namespace format {

QString percent(double value)
{
    return QLocale().toString(value, 'f', 1) + QLatin1Char('%');
}

QString megabytes(quint64 bytes)
{
    return QLocale().toString(double(bytes) / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB");
}

QString megabytesPerSecond(double bytes)
{
    return QLocale().toString(bytes / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB/s");
}

QString gigabytes(quint64 bytes)
{
    return QLocale().toString(double(bytes) / (1024.0 * 1024.0 * 1024.0), 'f', 1) + QStringLiteral(" GB");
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
    }
    return QString(QLatin1Char(code));
}

} // namespace format
