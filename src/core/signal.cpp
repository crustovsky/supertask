#include "signal.h"

#include "procfs.h"

#include <cerrno>

#include <fcntl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace core {

namespace {

// Runs act on the process once a pidfd is open and the start time under
// procRoot matches. act returns 0 or -1 with errno, as a system call.
template <typename F>
SignalResult onProcess(const QByteArray& procRoot, int pid, quint64 startTime, F act)
{
    const int pidfd = int(syscall(SYS_pidfd_open, pid, 0));
    if (pidfd < 0)
        return errno == ESRCH ? SignalResult::Gone : SignalResult::Failed;

    SignalResult result = SignalResult::Gone;
    const QByteArray path = procRoot + '/' + QByteArray::number(pid) + "/stat";
    const int fd = open(path.constData(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char buffer[1024];
        const ssize_t n = read(fd, buffer, sizeof buffer);
        close(fd);
        const auto stat = n > 0 ? parseStat(QByteArrayView(buffer, n)) : std::nullopt;
        if (stat && stat->startTime != startTime)
            result = SignalResult::Reused;
        else if (stat && act(pidfd) == 0)
            result = SignalResult::Sent;
        else if (stat)
            result = errno == ESRCH ? SignalResult::Gone
                : errno == EPERM || errno == EACCES ? SignalResult::Denied : SignalResult::Failed;
    }
    close(pidfd);
    return result;
}

} // namespace

SignalResult sendSignal(const QByteArray& procRoot, int pid, quint64 startTime, int signal)
{
    return onProcess(procRoot, pid, startTime,
                     [signal](int pidfd) { return int(syscall(SYS_pidfd_send_signal, pidfd, signal, nullptr, 0)); });
}

SignalResult setNice(const QByteArray& procRoot, int pid, quint64 startTime, int nice)
{
    return onProcess(procRoot, pid, startTime, [pid, nice](int pidfd) {
        if (setpriority(PRIO_PROCESS, id_t(pid), nice) != 0)
            return -1;
        if (syscall(SYS_pidfd_send_signal, pidfd, 0, nullptr, 0) != 0 && errno == ESRCH)
            return -1; // it exited meanwhile; whoever has the PID now is not it
        return 0;
    });
}

QString describe(SignalResult result)
{
    switch (result) {
    case SignalResult::Sent: return QStringLiteral("done");
    case SignalResult::Gone: return QStringLiteral("already exited");
    case SignalResult::Reused: return QStringLiteral("already exited (its PID was reused)");
    case SignalResult::Denied: return QStringLiteral("permission denied");
    case SignalResult::Failed: break;
    }
    return QStringLiteral("failed");
}

} // namespace core
