// What the worker hands to the window: every process with its numbers and
// its place in the tree. Built once, then only read.
#pragma once

#include "desktop.h"
#include "grouping.h"
#include "sampler.h"
#include "services.h"
#include "system.h"

#include <memory>
#include <vector>

namespace core {

struct Row {
    Process process;
    Placement place;
    bool guarded = false; // PID 1, the compositor, the user's systemd
    QString appName;      // of an app root, once desktop entries are read
    QString icon;
};

struct Snapshot {
    // False when the processes were not read: nothing shows them just now.
    bool hasProcesses = true;
    std::vector<Row> rows;
    System system;
    Performance performance;
    bool hasServices = false; // read only while the Services tab shows
    std::vector<Service> services;
};

using SnapshotPtr = std::shared_ptr<const Snapshot>;

// desktop may be null: names and icons arrive after the first rows.
Snapshot buildSnapshot(Sample sample, const Windows& windows, uint user, const DesktopIndex* desktop);

} // namespace core
