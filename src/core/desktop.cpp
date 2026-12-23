#include "desktop.h"

#include <QDir>
#include <QFile>
#include <QSet>

namespace core {

std::optional<DesktopEntry> parseDesktopEntry(const QByteArray& text)
{
    DesktopEntry entry;
    bool inEntry = false;
    bool application = false;
    for (const QByteArray& raw : text.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        if (line.startsWith('[')) {
            if (inEntry)
                break; // the actions that follow have names of their own
            inEntry = line == "[Desktop Entry]";
            continue;
        }
        const qsizetype equals = line.indexOf('=');
        if (!inEntry || equals < 1)
            continue;
        const QByteArray key = line.first(equals).trimmed();
        const QString value = QString::fromUtf8(line.sliced(equals + 1).trimmed());
        if (key == "Type")
            application = value == QLatin1String("Application");
        else if (key == "Name")
            entry.name = value;
        else if (key == "Icon")
            entry.icon = value;
        else if (key == "StartupWMClass")
            entry.wmClass = value;
        else if (key == "Exec") {
            const QString first = value.section(QLatin1Char(' '), 0, 0);
            entry.program = first.sliced(first.lastIndexOf(QLatin1Char('/')) + 1);
        }
    }
    if (!application || entry.name.isEmpty())
        return std::nullopt;
    return entry;
}

QStringList DesktopIndex::defaultDirs()
{
    QStringList dirs;
    QString home = qEnvironmentVariable("XDG_DATA_HOME");
    if (home.isEmpty())
        home = QDir::homePath() + QStringLiteral("/.local/share");
    dirs << home + QStringLiteral("/applications");
    QString system = qEnvironmentVariable("XDG_DATA_DIRS");
    if (system.isEmpty())
        system = QStringLiteral("/usr/local/share:/usr/share");
    for (const QString& dir : system.split(QLatin1Char(':'), Qt::SkipEmptyParts))
        dirs << dir + QStringLiteral("/applications");
    return dirs;
}

void DesktopIndex::add(const QString& id, const DesktopEntry& entry)
{
    const int index = int(m_entries.size());
    m_entries.push_back(entry);
    auto claim = [index](QHash<QString, int>& keys, const QString& key) {
        if (!key.isEmpty() && !keys.contains(key.toLower()))
            keys.insert(key.toLower(), index);
    };
    claim(m_strong, id);
    claim(m_strong, entry.wmClass);
    claim(m_weak, id.section(QLatin1Char('.'), -1));
    claim(m_weak, entry.program);
}

DesktopIndex DesktopIndex::load(const QStringList& dirs)
{
    DesktopIndex index;
    QSet<QString> seen;
    for (const QString& dir : dirs) {
        const QStringList files = QDir(dir).entryList({QStringLiteral("*.desktop")}, QDir::Files);
        for (const QString& file : files) {
            if (seen.contains(file))
                continue;
            seen.insert(file);
            QFile f(dir + QLatin1Char('/') + file);
            if (!f.open(QIODevice::ReadOnly))
                continue;
            if (const auto entry = parseDesktopEntry(f.read(64 * 1024)))
                index.add(file.chopped(8), *entry);
        }
    }
    return index;
}

const DesktopEntry* DesktopIndex::find(const QString& key) const
{
    if (key.isEmpty())
        return nullptr;
    const QString lower = key.toLower();
    auto it = m_strong.constFind(lower);
    if (it == m_strong.constEnd()) {
        it = m_weak.constFind(lower);
        if (it == m_weak.constEnd())
            return nullptr;
    }
    return &m_entries[size_t(*it)];
}

} // namespace core
