// supertask.ini is the user's: written once with defaults, then only read.
// state.ini is the app's own memory.
#pragma once

#include <QHash>
#include <QString>

struct Config {
    int refreshMs = 1000;
    QString theme = QStringLiteral("catppuccin-mocha");
    QHash<QString, QString> colors; // [colors] overrides, by colour name

    static QString path();
    static QString statePath();
    static Config load(const QString& path);
    // Does nothing when the file exists.
    static void writeDefaults(const QString& path);
};
