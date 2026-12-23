#include "instance.h"

#include "core/hyprland.h"
#include "core/unixsocket.h"

#include <QByteArray>

#include <sys/socket.h>
#include <unistd.h>

namespace instance {

namespace {

QByteArray socketPath()
{
    // SUPERTASK_SOCKET lets the bench and the tests run beside a real one.
    const QByteArray chosen = qgetenv("SUPERTASK_SOCKET");
    if (!chosen.isEmpty())
        return chosen;
    const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
    return runtime.isEmpty() ? QByteArray() : runtime + "/supertask.sock";
}

} // namespace

int claim()
{
    const QByteArray path = socketPath();
    if (path.isEmpty())
        return -1;
    const int peer = core::connectUnix(path, 300);
    if (peer >= 0) {
        // A Wayland client cannot raise itself, and the first instance has
        // no activation token. The compositor can do it for the asking.
        const int pid = core::peerPid(peer);
        core::writeAll(peer, "raise\n");
        close(peer);
        if (pid > 0)
            core::focusWindowOf(core::hyprlandSocket(), pid);
        return AlreadyRunning;
    }
    unlink(path.constData()); // nobody listens: left behind by a crash
    return core::listenUnix(path);
}

bool accept(int listener)
{
    const int peer = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
    if (peer < 0)
        return false;
    close(peer);
    return true;
}

void release(int listener)
{
    if (listener < 0)
        return;
    close(listener);
    unlink(socketPath().constData());
}

} // namespace instance
