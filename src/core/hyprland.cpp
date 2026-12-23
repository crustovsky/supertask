#include "hyprland.h"

#include "unixsocket.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <unistd.h>

namespace core {

QByteArray hyprlandSocket()
{
    const QByteArray signature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
    const QByteArray runtime = qgetenv("XDG_RUNTIME_DIR");
    if (signature.isEmpty() || runtime.isEmpty())
        return {};
    return runtime + "/hypr/" + signature + "/.socket.sock";
}

std::optional<std::vector<Window>> parseClients(const QByteArray& json)
{
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isArray())
        return std::nullopt;
    std::vector<Window> windows;
    for (const QJsonValue value : document.array()) {
        const QJsonObject client = value.toObject();
        const int pid = client.value(QLatin1String("pid")).toInt();
        if (pid <= 0 || !client.value(QLatin1String("mapped")).toBool(true))
            continue;
        windows.push_back({pid, client.value(QLatin1String("class")).toString()});
    }
    return windows;
}

Windows queryWindows(const QByteArray& socket)
{
    Windows windows;
    const int fd = connectUnix(socket, 300);
    if (fd < 0)
        return windows;
    windows.compositorPid = peerPid(fd);
    if (writeAll(fd, "j/clients")) {
        if (auto list = parseClients(readAll(fd))) {
            windows.list = std::move(*list);
            windows.known = true;
        }
    }
    close(fd);
    return windows;
}

bool focusWindowOf(const QByteArray& socket, int pid)
{
    // Hyprland 0.5x with a Lua config takes dispatchers as Lua and answers
    // the older wording with a syntax error; before that it is the other
    // way round. Neither does harm when it is not understood.
    const QByteArray window = "pid:" + QByteArray::number(pid);
    for (const QByteArray& request : {"dispatch hl.dsp.focus({ window = \"" + window + "\" })", "dispatch focuswindow " + window}) {
        const auto reply = unixRequest(socket, request);
        if (reply && reply->startsWith("ok"))
            return true;
    }
    return false;
}

} // namespace core
