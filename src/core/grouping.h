// Decides where each process sits in the tree: which group, and under
// which other process.
#pragma once

#include "hyprland.h"
#include "sampler.h"

#include <vector>

namespace core {

enum class Group : quint8 { Apps, Background, System };

struct Placement {
    Group group = Group::System;
    int parent = -1;      // index of the row above, -1 at the top of the group
    bool appRoot = false; // the row that stands for the app
    QString windowClass;  // of an app root that owns a window
};

// 1. A process that owns a window is an app, and a process belongs to its
//    nearest ancestor that is one.
// 2. A process with no such ancestor, in an app.slice unit that holds an
//    app, belongs to that app: children that were reparented to systemd.
// 3. The rest is Background (the user's) or System (anyone else's, and
//    kernel threads), nested by parent except under a systemd manager.
// Without a window list, an XDG app unit stands in for step 1.
std::vector<Placement> place(const std::vector<Process>& processes, const Windows& windows, uint user);

} // namespace core
