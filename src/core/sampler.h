// Reads every process under a /proc root and turns two consecutive reads
// into rates. One Sampler belongs to one thread.
#pragma once

#include "drm.h"
#include "netdiag.h"
#include "procfs.h"

#include <QHash>
#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace core {

// A value that could not be read stays empty; it is never 0.
struct Process {
    int pid = 0;
    int ppid = 0;
    quint64 startTime = 0; // clock ticks since boot; with pid, the identity
    uint uid = 0;
    QString user;
    QString name;
    QString cmdline;
    QByteArray cgroup;
    char state = '?';
    bool kernelThread = false;
    int priority = 0;
    int nice = 0;
    std::optional<double> cpu;     // percent of the whole machine
    std::optional<quint64> memory; // private resident bytes
    std::optional<double> disk;    // bytes per second, read plus written
    std::optional<double> network; // bytes per second over TCP, sent plus received
    std::optional<double> gpu;     // percent of its busiest engine
    std::optional<quint64> npu;    // bytes it holds on an NPU
};

struct System {
    std::optional<double> cpu; // percent of the whole machine
    std::optional<MemInfo> memory;
};

struct Sample {
    std::vector<Process> processes;
    System system;
    std::vector<DrmDevice> drm; // only with the gpu option
};

struct SampleOptions {
    bool kernelThreads = false;
    bool disk = true; // /proc/<pid>/io is read only while the column shows
    bool network = false; // sockets and every fd link, likewise
    bool gpu = false; // every fd link, and fdinfo of the DRM ones
};

class Sampler {
public:
    explicit Sampler(QByteArray root = "/proc", QByteArray sys = "/sys");
    void setRoot(const QByteArray& root) { m_root = root; }
    // Where the socket counters come from; the kernel unless a test says.
    void setSocketSource(std::function<std::optional<std::vector<SocketBytes>>()> source) { m_sockets = std::move(source); }

    // now is a monotonic clock in nanoseconds; it is a parameter so that
    // tests decide how much time passed between two fixtures.
    Sample sample(qint64 now, const SampleOptions& options);

private:
    struct Known {
        quint64 startTime = 0;
        quint64 generation = 0;
        int sightings = 0;
        quint64 cpuTicks = 0;
        std::optional<quint64> ioBytes;
        // Read on the first two sightings only: a new process is often
        // seen before it execs or is moved to its unit.
        uint uid = 0;
        QString user;
        CmdLine cmdline;
        QByteArray cgroup;
    };

    QByteArrayView read(int dirFd, const char* path);
    void readSlowFields(int rootFd, int pid, Known& known);
    QString userName(uint uid);
    // One walk over the fds of a process, for both the sockets and the
    // DRM clients among them. Leaves the cells blank when the fds cannot
    // be listed, which is so for another user's process.
    void walkFds(int rootFd, Process& process, bool network, bool drm, double seconds, Sample& out);
    void countClient(const DrmClient& client, bool accel, double seconds, Sample& out,
                     std::vector<std::pair<QByteArray, quint64>>& engines, quint64& memory);

    // Whether the GPU behind /dev/dri/<node> sleeps. Asked once a sample,
    // and of power/runtime_status only, which wakes nothing.
    bool asleep(QByteArrayView node);

    QByteArray m_root;
    QByteArray m_sys;
    std::vector<std::pair<QByteArray, bool>> m_nodes;
    std::unordered_map<int, Known> m_known;
    QHash<uint, QString> m_users;
    std::optional<CpuTimes> m_cpu;
    qint64 m_time = 0;
    quint64 m_generation = 0;
    std::function<std::optional<std::vector<SocketBytes>>()> m_sockets = querySockets;
    // By inode: what each socket has moved since the last sample, and its
    // counter then. A socket shared by several processes is given to the
    // first that lists it, so a total never counts it twice.
    struct Socket {
        quint64 bytes = 0;
        quint64 moved = 0;
        quint64 generation = 0;
        bool claimed = false;
    };
    std::unordered_map<quint32, Socket> m_socketTable;
    bool m_haveSockets = false;
    // By device and client id. A client is counted once per sample, for
    // the first process that shows it.
    struct Client {
        std::vector<std::pair<QByteArray, quint64>> engines;
        quint64 generation = 0;
    };
    std::map<std::pair<QByteArray, quint64>, Client> m_clients;
    bool m_haveClients = false;
    // The devices that had clients in the last sample. A client of any
    // other device is new to us, not new: a GPU that slept was not read,
    // and what its clients did before is not this interval's work.
    std::vector<QByteArray> m_devices;
    long m_pageSize = 4096;
    char m_buffer[4096];
};

} // namespace core
