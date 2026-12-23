// The windows Hyprland knows, from its IPC socket. A process that owns one
// is an app.
#pragma once

#include <QByteArray>
#include <QString>

#include <optional>
#include <vector>

namespace core {

struct Window {
    int pid = 0;
    QString windowClass;
};

struct Windows {
    bool known = false; // false without Hyprland, or when it did not answer
    std::vector<Window> list;
    int compositorPid = 0;
};

// Hyprland's request socket from the environment; empty outside Hyprland.
QByteArray hyprlandSocket();

// The reply to "j/clients". Nothing when it is not the expected JSON.
std::optional<std::vector<Window>> parseClients(const QByteArray& json);

Windows queryWindows(const QByteArray& socket);

// Asks the compositor to focus the window of a process.
bool focusWindowOf(const QByteArray& socket, int pid);

} // namespace core
