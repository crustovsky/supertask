#include "snapshot.h"

#include "systemdunit.h"

namespace core {

Snapshot buildSnapshot(Sample sample, const Windows& windows, uint user, const DesktopIndex* desktop)
{
    Snapshot snapshot;
    snapshot.system = sample.system;
    std::vector<Placement> placements = place(sample.processes, windows, user);
    snapshot.rows.resize(sample.processes.size());
    for (size_t i = 0; i < sample.processes.size(); ++i) {
        Row& row = snapshot.rows[i];
        row.process = std::move(sample.processes[i]);
        row.place = std::move(placements[i]);
        const Process& p = row.process;
        row.guarded = p.pid == 1 || (windows.compositorPid && p.pid == windows.compositorPid)
            || (p.uid == user && isManager(p.cgroup));
        if (!row.place.appRoot || !desktop)
            continue;
        const DesktopEntry* entry = desktop->find(row.place.windowClass);
        if (!entry)
            entry = desktop->find(appIdOf(p.cgroup));
        if (!entry)
            entry = desktop->find(p.name);
        if (entry) {
            row.appName = entry->name;
            row.icon = entry->icon;
        }
    }
    return snapshot;
}

} // namespace core
