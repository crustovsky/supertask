#include "systemdunit.h"

namespace core {

namespace {

// systemd writes a byte it cannot keep in a unit name as \xNN.
QByteArray unescape(QByteArrayView name)
{
    QByteArray out;
    out.reserve(name.size());
    for (qsizetype i = 0; i < name.size(); ++i) {
        if (name[i] == '\\' && i + 3 < name.size() && name[i + 1] == 'x') {
            bool ok = false;
            const int byte = name.sliced(i + 2, 2).toInt(&ok, 16);
            if (ok) {
                out.append(char(byte));
                i += 3;
                continue;
            }
        }
        out.append(name[i]);
    }
    return out;
}

} // namespace

QByteArray unitOf(QByteArrayView cgroup)
{
    const QByteArrayView last = cgroup.sliced(cgroup.lastIndexOf('/') + 1);
    if (last.endsWith(".service") || last.endsWith(".scope"))
        return last.toByteArray();
    return {};
}

bool inAppSlice(QByteArrayView cgroup)
{
    return cgroup.contains("/app.slice/") && !unitOf(cgroup).isEmpty();
}

bool isAppUnit(QByteArrayView cgroup)
{
    return inAppSlice(cgroup) && unitOf(cgroup).startsWith("app-");
}

QString appIdOf(QByteArrayView cgroup)
{
    if (!isAppUnit(cgroup))
        return {};
    QByteArray unit = unitOf(cgroup);
    if (unit.endsWith(".scope")) {
        unit.chop(6);
        unit.truncate(unit.lastIndexOf('-')); // the random suffix
    } else {
        unit.chop(8);
        const qsizetype at = unit.indexOf('@');
        if (at >= 0)
            unit.truncate(at);
    }
    // A dash inside the id is escaped, so the last plain dash ends the
    // "app" or "app-launcher" prefix.
    const QByteArray id = unescape(unit.sliced(unit.lastIndexOf('-') + 1));
    return QString::fromUtf8(id);
}

QString unitLabel(QByteArrayView unit)
{
    return QString::fromUtf8(unescape(unit));
}

bool isManager(QByteArrayView cgroup)
{
    return cgroup.endsWith("/init.scope");
}

} // namespace core
