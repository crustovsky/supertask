#include "services.h"

#include "systemdunit.h"

#include <QHash>

namespace core {

std::vector<Service> mergeUnits(std::vector<Service> loaded, const std::vector<UnitFile>& files, bool user)
{
    QHash<QString, QString> stateOf;
    for (const UnitFile& file : files)
        stateOf.insert(file.name, file.state);
    QHash<QString, bool> present;
    for (Service& service : loaded) {
        service.user = user;
        present.insert(service.name, true);
        auto it = stateOf.constFind(service.name);
        if (it == stateOf.constEnd()) {
            const qsizetype at = service.name.indexOf(QLatin1Char('@'));
            const qsizetype dot = service.name.lastIndexOf(QLatin1Char('.'));
            if (at > 0 && dot > at)
                it = stateOf.constFind(service.name.first(at + 1) + service.name.sliced(dot));
        }
        if (it != stateOf.constEnd())
            service.enabled = *it;
    }
    for (const UnitFile& file : files) {
        if (present.contains(file.name) || file.name.contains(QLatin1String("@.")) || !file.name.endsWith(QLatin1String(".service")))
            continue;
        Service service;
        service.name = file.name;
        service.active = QStringLiteral("inactive");
        service.sub = QStringLiteral("dead");
        service.enabled = file.state;
        service.user = user;
        loaded.push_back(std::move(service));
    }
    return loaded;
}

std::optional<ServiceRef> serviceOf(QByteArrayView cgroup)
{
    const QByteArray unit = unitOf(cgroup);
    if (!unit.endsWith(".service"))
        return std::nullopt;
    // Everything a user's systemd runs sits below its own user@N.service.
    const bool user = cgroup.contains("/user@") && !unit.startsWith("user@");
    return ServiceRef{QString::fromUtf8(unit), user};
}

} // namespace core
