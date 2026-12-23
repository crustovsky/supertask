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

QString describe(SignalResult result);

} // namespace core
