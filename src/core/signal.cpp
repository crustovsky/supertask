#include "signal.h"

#include "procfs.h"

#include <cerrno>

#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace core {

SignalResult sendSignal(const QByteArray& procRoot, int pid, quint64 startTime, int signal)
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
        else if (stat && syscall(SYS_pidfd_send_signal, pidfd, signal, nullptr, 0) == 0)
            result = SignalResult::Sent;
        else if (stat)
            result = errno == ESRCH ? SignalResult::Gone : errno == EPERM ? SignalResult::Denied : SignalResult::Failed;
    }
    close(pidfd);
    return result;
}

QString describe(SignalResult result)
{
    switch (result) {
    case SignalResult::Sent: return QStringLiteral("sent");
    case SignalResult::Gone: return QStringLiteral("already exited");
    case SignalResult::Reused: return QStringLiteral("already exited (its PID was reused)");
    case SignalResult::Denied: return QStringLiteral("permission denied");
    case SignalResult::Failed: break;
    }
    return QStringLiteral("failed");
}

} // namespace core
