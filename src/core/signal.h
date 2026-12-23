// Signals that cannot land on the wrong process.
#pragma once

#include <QByteArray>
#include <QString>

namespace core {

enum class SignalResult {
    Sent,
    Gone,   // the process had already exited
    Reused, // the PID now belongs to another process; nothing was sent
    Denied,
    Failed,
};

// Opens a pidfd, then checks under procRoot that the process behind it
// still has this start time, then signals through the pidfd. In that
// order: the pidfd pins the process, so what was checked is what is hit.
SignalResult sendSignal(const QByteArray& procRoot, int pid, quint64 startTime, int signal);

// The same care for a nice value. setpriority takes a PID, not a pidfd, so
// the pidfd is asked once more afterwards: a process still alive then was
// alive throughout, and its PID was never anyone else's. If it exited in
// between, that is reported; the kernel offers no way to rule it out.
SignalResult setNice(const QByteArray& procRoot, int pid, quint64 startTime, int nice);

QString describe(SignalResult result);

} // namespace core
