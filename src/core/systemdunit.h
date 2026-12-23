// What a cgroup path says about a process under systemd. Everything that
// knows systemd's naming lives here, so a system without it only loses
// these answers.
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

namespace core {

// The last component when it is a unit ("foo.service", "app-x-1.scope").
QByteArray unitOf(QByteArrayView cgroup);

// A unit of the user's app.slice: what a launcher starts an application in.
bool inAppSlice(QByteArrayView cgroup);

// A unit named after the XDG convention app[-launcher]-<id>-<random>.scope
// or app[-launcher]-<id>[@<random>].service, which is what "uwsm app" makes.
bool isAppUnit(QByteArrayView cgroup);

// The application id inside such a unit name ("firefox"), empty otherwise.
QString appIdOf(QByteArrayView cgroup);

// A unit name as a person would write it: systemd's \xNN escapes undone.
QString unitLabel(QByteArrayView unit);

// The scope a systemd instance itself runs in: PID 1 and "systemd --user".
bool isManager(QByteArrayView cgroup);

} // namespace core
