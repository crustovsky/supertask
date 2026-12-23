// systemd services as the Services tab shows them. Plain data and the one
// piece of logic that needs no bus; the D-Bus side lives in app.
#pragma once

#include <QString>

#include <optional>
#include <vector>

namespace core {

struct Service {
    QString name; // "sshd.service"
    QString description;
    QString active;  // active, inactive, failed, activating, ...
    QString sub;     // running, exited, dead, ...
    QString enabled; // enabled, disabled, static, ...; empty when no unit file says
    bool user = false; // of the user's systemd, not the system's
    quint32 mainPid = 0;
    std::optional<quint64> memory; // bytes, of the whole unit
};

struct UnitFile {
    QString name;
    QString state;
};

// Loaded units get their enabled state from the unit files (an instance
// foo@x.service from its template foo@.service), and installed services
// that are not loaded join the list as inactive. Templates themselves are
// not services and are left out.
std::vector<Service> mergeUnits(std::vector<Service> loaded, const std::vector<UnitFile>& files, bool user);

// The service a process runs in, from its cgroup: the unit name and whose
// systemd it belongs to. Nothing for a scope or no unit.
struct ServiceRef {
    QString name;
    bool user = false;
};
std::optional<ServiceRef> serviceOf(QByteArrayView cgroup);

} // namespace core
