#include "config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

QString Config::path()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/supertask/supertask.ini");
}

QString Config::statePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)
        + QStringLiteral("/supertask/state.ini");
}

Config Config::load(const QString& path)
{
    Config config;
    if (!QFileInfo::exists(path))
        return config;
    QSettings ini(path, QSettings::IniFormat);
    bool ok = false;
    const int refresh = ini.value(QStringLiteral("general/refresh")).toInt(&ok);
    if (ok)
        config.refreshMs = qBound(250, refresh, 60000);
    const QString theme = ini.value(QStringLiteral("theme/name")).toString().trimmed();
    if (!theme.isEmpty())
        config.theme = theme;
    config.fontFamily = ini.value(QStringLiteral("font/family")).toString().trimmed();
    const double size = ini.value(QStringLiteral("font/size")).toDouble(&ok);
    if (ok && size > 0)
        config.fontSize = qBound(6.0, size, 32.0);
    ini.beginGroup(QStringLiteral("colors"));
    // QSettings knows ";" as the comment sign. A line commented out with "#"
    // reaches it as a key, and is skipped here.
    for (const QString& key : ini.childKeys())
        if (!key.startsWith(QLatin1Char('#')))
            config.colors.insert(key, ini.value(key).toString().trimmed());
    return config;
}

void Config::writeDefaults(const QString& path)
{
    if (QFileInfo::exists(path))
        return;
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return;
    file.write("; supertask. Written once with the defaults; from here on it is yours.\n"
               "\n"
               "[general]\n"
               "; Time between two refreshes, in milliseconds.\n"
               "refresh=1000\n"
               "\n"
               "[theme]\n"
               "; catppuccin-mocha, or system for the platform theme.\n"
               "name=catppuccin-mocha\n"
               "\n"
               "[font]\n"
               "; The font of the whole window. Without them, the platform's.\n"
               ";family=\"Iosevka\"\n"
               "; In points. A smaller font makes a tighter window.\n"
               ";size=10\n"
               "\n"
               "[colors]\n"
               "; Single colours of the theme, as \"#rrggbb\" in quotes. The names:\n"
               "; window base alternate text dim button highlight highlighted-text border\n"
               "; bar bar-text danger graph-cpu graph-memory graph-disk graph-network graph-gpu\n"
               "; graph-temperature\n"
               ";highlight=\"#f5c2e7\"\n");
}
