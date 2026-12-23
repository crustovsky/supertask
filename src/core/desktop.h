// Desktop entries, read only for an app's name and icon. Which processes
// form an app is decided elsewhere, from windows and units.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

namespace core {

struct DesktopEntry {
    QString name;
    QString icon;
    QString wmClass;
    QString program; // basename of the first word of Exec
};

// Nothing unless the text is an application's entry with a name.
std::optional<DesktopEntry> parseDesktopEntry(const QByteArray& text);

class DesktopIndex {
public:
    // The applications folders of XDG_DATA_HOME and XDG_DATA_DIRS.
    static QStringList defaultDirs();
    // Earlier folders win, as the user's entry overrides the system's.
    static DesktopIndex load(const QStringList& dirs);

    void add(const QString& id, const DesktopEntry& entry);

    // By window class, application id or program name, whichever is asked.
    // An entry answers to its id and its StartupWMClass, and after those to
    // the last part of a reverse-DNS id and to its program: a weaker claim,
    // since env, sh and flatpak start many entries. Case is ignored.
    const DesktopEntry* find(const QString& key) const;

private:
    std::vector<DesktopEntry> m_entries;
    QHash<QString, int> m_strong;
    QHash<QString, int> m_weak;
};

} // namespace core
