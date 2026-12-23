#include "sampler.h"

#include "fields.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include <dirent.h>
#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

namespace core {

Sampler::Sampler(QByteArray root, QByteArray sys)
    : m_root(std::move(root))
    , m_sys(std::move(sys))
    , m_pageSize(sysconf(_SC_PAGESIZE))
{
}

// One open, one read, one close. The files read here fit the buffer; of
// longer ones (cmdline, meminfo) the head is all that is needed. Empty when
// the file cannot be read, which is what a process that just exited gives.
QByteArrayView Sampler::read(int dirFd, const char* path)
{
    const int fd = openat(dirFd, path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return {};
    const ssize_t n = ::read(fd, m_buffer, sizeof m_buffer);
    close(fd);
    return n > 0 ? QByteArrayView(m_buffer, n) : QByteArrayView();
}

QString Sampler::userName(uint uid)
{
    const auto it = m_users.constFind(uid);
    if (it != m_users.constEnd())
        return *it;
    char buffer[1024];
    passwd entry;
    passwd* found = nullptr;
    QString name;
    if (getpwuid_r(uid, &entry, buffer, sizeof buffer, &found) == 0 && found)
        name = QString::fromLocal8Bit(found->pw_name);
    else
        name = QString::number(uid);
    m_users.insert(uid, name);
    return name;
}

void Sampler::readSlowFields(int rootFd, int pid, Known& known)
{
    char path[32];
    std::snprintf(path, sizeof path, "%d", pid);
    struct stat info;
    if (fstatat(rootFd, path, &info, 0) == 0) {
        known.uid = info.st_uid;
        known.user = userName(info.st_uid);
    }
    std::snprintf(path, sizeof path, "%d/cmdline", pid);
    known.cmdline = parseCmdLine(read(rootFd, path));
    std::snprintf(path, sizeof path, "%d/cgroup", pid);
    known.cgroup = parseCgroup(read(rootFd, path));
}

bool Sampler::asleep(QByteArrayView node)
{
    for (const auto& [known, sleeping] : m_nodes)
        if (known == node)
            return sleeping;
    const QByteArray path = m_sys + "/class/drm/" + node + "/device/power/runtime_status";
    const QByteArrayView status = read(AT_FDCWD, path.constData()).trimmed();
    const bool sleeping = !status.isEmpty() && status != "active" && status != "unsupported";
    m_nodes.emplace_back(node.toByteArray(), sleeping);
    return sleeping;
}

void Sampler::countClient(const DrmClient& client, bool accel, double seconds, Sample& out,
                          std::vector<std::pair<QByteArray, quint64>>& engines, quint64& memory)
{
    const auto [it, added] = m_clients.try_emplace({client.pdev, client.id});
    Client& known = it->second;
    if (!added && known.generation == m_generation)
        return; // this client has been counted, here or in another process
    auto device = std::find_if(out.drm.begin(), out.drm.end(), [&](const DrmDevice& d) { return d.pdev == client.pdev; });
    if (device == out.drm.end()) {
        device = out.drm.insert(out.drm.end(), DrmDevice());
        device->pdev = client.pdev;
        device->accel = accel;
        device->rates = m_haveClients && seconds > 0
            && std::find(m_devices.begin(), m_devices.end(), client.pdev) != m_devices.end();
    }
    device->memory += client.memory;
    memory += client.memory;
    for (const auto& [name, ns] : client.engines) {
        // A client that opened since the last sample did all its work since.
        quint64 before = 0;
        for (const auto& [knownName, knownNs] : known.engines)
            if (knownName == name)
                before = knownNs;
        const quint64 worked = device->rates && ns >= before ? ns - before : 0;
        auto add = [&](auto& list, auto amount) {
            auto at = std::find_if(list.begin(), list.end(), [&](const auto& item) { return item.first == name; });
            if (at == list.end())
                list.emplace_back(name, amount);
            else
                at->second += amount;
        };
        add(engines, worked);
        if (device->rates)
            add(device->engines, 100.0 * double(worked) / (seconds * 1e9));
    }
    known.engines = client.engines;
    known.generation = m_generation;
}

void Sampler::walkFds(int rootFd, Process& process, bool network, bool drm, double seconds, Sample& out)
{
    char path[48];
    std::snprintf(path, sizeof path, "%d/fd", process.pid);
    const int fd = openat(rootFd, path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return;
    DIR* dir = fdopendir(fd);
    if (!dir) {
        close(fd);
        return;
    }
    quint64 moved = 0, gpuMemory = 0, npuMemory = 0;
    std::vector<std::pair<QByteArray, quint64>> gpuEngines, npuEngines;
    char target[64];
    while (const dirent* entry = readdir(dir)) {
        if (entry->d_name[0] < '0' || entry->d_name[0] > '9')
            continue;
        const ssize_t n = readlinkat(fd, entry->d_name, target, sizeof target);
        if (n <= 0)
            continue;
        const QByteArrayView link(target, n);
        if (network && link.startsWith("socket:")) {
            const quint32 inode = socketInode(link);
            const auto it = inode ? m_socketTable.find(inode) : m_socketTable.end();
            if (it != m_socketTable.end() && !it->second.claimed) {
                it->second.claimed = true;
                moved += it->second.moved;
            }
        } else if (drm && (link.startsWith("/dev/dri/") || link.startsWith("/dev/accel/"))) {
            const bool accel = link.startsWith("/dev/accel/");
            // Some drivers wake the device to answer fdinfo. A sleeping
            // GPU does no work, so nothing is lost by not asking.
            if (!accel && asleep(link.sliced(9)))
                continue;
            std::snprintf(path, sizeof path, "%d/fdinfo/%.16s", process.pid, entry->d_name);
            if (const auto client = parseDrmFdinfo(read(rootFd, path)))
                countClient(*client, accel, seconds, out, accel ? npuEngines : gpuEngines, accel ? npuMemory : gpuMemory);
        }
    }
    closedir(dir);
    if (network && m_haveSockets && seconds > 0)
        process.network = double(moved) / seconds;
    if (drm) {
        process.npu = npuMemory;
        if (m_haveClients && seconds > 0) {
            quint64 busiest = 0;
            for (const auto& engine : gpuEngines)
                busiest = std::max(busiest, engine.second);
            process.gpu = std::min(100.0, 100.0 * double(busiest) / (seconds * 1e9));
        }
    }
}

Sample Sampler::sample(qint64 now, const SampleOptions& options)
{
    Sample out;
    const int rootFd = open(m_root.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (rootFd < 0)
        return out;
    DIR* dir = fdopendir(rootFd); // owns rootFd from here on
    if (!dir) {
        close(rootFd);
        return out;
    }

    // Process times are compared with the machine's own tick count over the
    // same interval, so 100% is every core busy and no clock is involved.
    const std::optional<CpuTimes> cpu = parseCpuTotal(read(rootFd, "stat"));
    quint64 totalTicks = 0;
    if (cpu && m_cpu && cpu->total > m_cpu->total && cpu->idle >= m_cpu->idle) {
        totalTicks = cpu->total - m_cpu->total;
        const quint64 idle = std::min(cpu->idle - m_cpu->idle, totalTicks);
        out.system.cpu = 100.0 * double(totalTicks - idle) / double(totalTicks);
    }
    m_cpu = cpu;
    out.system.memory = parseMemInfo(read(rootFd, "meminfo"));
    const double seconds = m_time ? double(now - m_time) / 1e9 : 0;
    m_time = now;
    ++m_generation;

    // A socket first seen now has moved all its bytes since the last
    // sample, unless this is the first look at sockets at all.
    bool network = false;
    if (options.network) {
        if (const auto sockets = m_sockets()) {
            const bool first = !m_haveSockets;
            for (const SocketBytes& socket : *sockets) {
                const auto [it, added] = m_socketTable.try_emplace(socket.inode);
                Socket& known = it->second;
                known.moved = added && first ? 0 : socket.bytes >= known.bytes ? socket.bytes - known.bytes : 0;
                known.bytes = socket.bytes;
                known.generation = m_generation;
                known.claimed = false;
            }
            std::erase_if(m_socketTable, [this](const auto& item) { return item.second.generation != m_generation; });
            network = true;
        } else {
            m_socketTable.clear();
        }
    } else {
        m_socketTable.clear();
    }
    if (!network)
        m_haveSockets = false;
    m_nodes.clear();
    if (!options.gpu) {
        m_devices.clear();
        m_clients.clear();
        m_haveClients = false;
    }

    out.processes.reserve(m_known.size() + 16);
    char path[32];
    while (const dirent* entry = readdir(dir)) {
        if (entry->d_name[0] < '1' || entry->d_name[0] > '9')
            continue;
        int pid = 0;
        if (!fields::number(QByteArrayView(entry->d_name), pid))
            continue;
        std::snprintf(path, sizeof path, "%d/stat", pid);
        const std::optional<StatLine> stat = parseStat(read(rootFd, path));
        if (!stat)
            continue;
        if (stat->kernelThread() && !options.kernelThreads)
            continue;

        Known& known = m_known[pid];
        if (known.startTime != stat->startTime) { // a new process on an old PID
            known = Known();
            known.startTime = stat->startTime;
        }
        const bool fresh = known.sightings == 0;
        if (known.sightings < 2)
            readSlowFields(rootFd, pid, known);
        ++known.sightings;
        known.generation = m_generation;

        Process p;
        p.pid = pid;
        p.ppid = stat->ppid;
        p.startTime = stat->startTime;
        p.uid = known.uid;
        p.user = known.user;
        p.cmdline = known.cmdline.text;
        p.cgroup = known.cgroup;
        p.state = stat->state;
        p.kernelThread = stat->kernelThread();
        p.priority = stat->priority;
        p.nice = stat->nice;
        // The kernel keeps 15 bytes of the name. When they are the start of
        // the program's file name, the file name is the full one.
        p.name = QString::fromUtf8(stat->comm);
        if (stat->comm.size() == 15 && known.cmdline.program.startsWith(p.name))
            p.name = known.cmdline.program;

        const quint64 ticks = stat->utime + stat->stime;
        if (!fresh && totalTicks > 0 && ticks >= known.cpuTicks)
            p.cpu = std::min(100.0, 100.0 * double(ticks - known.cpuTicks) / double(totalTicks));
        known.cpuTicks = ticks;

        if (!p.kernelThread) {
            std::snprintf(path, sizeof path, "%d/statm", pid);
            if (const auto statm = parseStatm(read(rootFd, path)))
                p.memory = (statm->resident - statm->shared) * quint64(m_pageSize);
        }

        std::optional<quint64> ioBytes;
        if (options.disk && !p.kernelThread) {
            std::snprintf(path, sizeof path, "%d/io", pid);
            if (const auto io = parseIo(read(rootFd, path)))
                ioBytes = io->readBytes + io->writeBytes;
        }
        if (ioBytes && known.ioBytes && seconds > 0 && *ioBytes >= *known.ioBytes)
            p.disk = double(*ioBytes - *known.ioBytes) / seconds;
        known.ioBytes = ioBytes;

        if ((network || options.gpu) && !p.kernelThread)
            walkFds(rootFd, p, network, options.gpu, seconds, out);

        out.processes.push_back(std::move(p));
    }
    closedir(dir);

    std::erase_if(m_known, [this](const auto& item) { return item.second.generation != m_generation; });
    if (network)
        m_haveSockets = true;
    if (options.gpu) {
        std::erase_if(m_clients, [this](const auto& item) { return item.second.generation != m_generation; });
        m_haveClients = true;
        m_devices.clear();
        for (const DrmDevice& device : out.drm)
            m_devices.push_back(device.pdev);
    }
    return out;
}

} // namespace core
