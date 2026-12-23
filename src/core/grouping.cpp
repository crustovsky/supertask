#include "grouping.h"

#include "systemdunit.h"

#include <QHash>

#include <unordered_map>

namespace core {

namespace {

constexpr int Unknown = -2;
constexpr int None = -1;

} // namespace

std::vector<Placement> place(const std::vector<Process>& processes, const Windows& windows, uint user)
{
    const int count = int(processes.size());
    std::vector<Placement> placements(processes.size());

    std::unordered_map<int, int> indexOfPid;
    indexOfPid.reserve(processes.size());
    for (int i = 0; i < count; ++i)
        indexOfPid.emplace(processes[i].pid, i);
    auto parentOf = [&](int i) {
        const auto it = indexOfPid.find(processes[i].ppid);
        return it == indexOfPid.end() || it->second == i ? None : it->second;
    };

    // The oldest of several candidates in one unit stands for the unit.
    QHash<QByteArray, int> oldestIn;
    auto offer = [&](int i) {
        const auto it = oldestIn.find(processes[i].cgroup);
        if (it == oldestIn.end())
            oldestIn.insert(processes[i].cgroup, i);
        else if (processes[i].startTime < processes[*it].startTime)
            *it = i;
    };

    std::vector<bool> owner(processes.size(), false);
    if (windows.known) {
        for (const Window& window : windows.list) {
            const auto it = indexOfPid.find(window.pid);
            if (it == indexOfPid.end() || owner[it->second])
                continue;
            owner[it->second] = true;
            placements[it->second].windowClass = window.windowClass;
            if (inAppSlice(processes[it->second].cgroup))
                offer(it->second);
        }
    } else {
        for (int i = 0; i < count; ++i)
            if (isAppUnit(processes[i].cgroup))
                offer(i);
        for (const int i : std::as_const(oldestIn))
            owner[i] = true;
    }

    // The nearest ancestor, or the process itself, that is an app. Each
    // walk stops at the first process whose answer is already known.
    std::vector<int> root(processes.size(), Unknown);
    std::vector<int> walk;
    for (int i = 0; i < count; ++i) {
        walk.clear();
        int at = i;
        int found = None;
        while (at != None && int(walk.size()) <= count) {
            if (root[at] != Unknown) {
                found = root[at];
                break;
            }
            if (owner[at]) {
                found = at;
                break;
            }
            walk.push_back(at);
            at = parentOf(at);
        }
        for (const int visited : walk)
            root[visited] = found;
        if (root[i] == Unknown)
            root[i] = found; // i is itself the owner
    }
    for (int i = 0; i < count; ++i) {
        if (root[i] != None || !inAppSlice(processes[i].cgroup))
            continue;
        const auto it = oldestIn.constFind(processes[i].cgroup);
        if (it != oldestIn.constEnd())
            root[i] = *it;
    }

    for (int i = 0; i < count; ++i) {
        Placement& placement = placements[i];
        const Process& process = processes[i];
        const int parent = parentOf(i);
        if (root[i] != None) {
            placement.group = Group::Apps;
            placement.appRoot = root[i] == i;
            if (!placement.appRoot)
                placement.parent = parent != None && root[parent] == root[i] ? parent : root[i];
            continue;
        }
        const bool system = process.kernelThread || process.uid != user;
        placement.group = system ? Group::System : Group::Background;
        if (parent == None || root[parent] != None)
            continue;
        const Process& above = processes[parent];
        const bool aboveSystem = above.kernelThread || above.uid != user;
        if (aboveSystem == system && above.pid != 1 && !isManager(above.cgroup))
            placement.parent = parent;
    }
    return placements;
}

} // namespace core
