// Reads every process under a /proc root and turns two consecutive reads
// into rates. One Sampler belongs to one thread.
#pragma once

#include "procfs.h"

#include <QHash>
#include <QString>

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
};

struct System {
    std::optional<double> cpu; // percent of the whole machine
    std::optional<MemInfo> memory;
};

struct Sample {
    std::vector<Process> processes;
    System system;
};

struct SampleOptions {
    bool kernelThreads = false;
    bool disk = true; // /proc/<pid>/io is read only while the column shows
};

class Sampler {
public:
    explicit Sampler(QByteArray root = "/proc");
    void setRoot(const QByteArray& root) { m_root = root; }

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

    QByteArray m_root;
    std::unordered_map<int, Known> m_known;
    QHash<uint, QString> m_users;
    std::optional<CpuTimes> m_cpu;
    qint64 m_time = 0;
    quint64 m_generation = 0;
    long m_pageSize = 4096;
    char m_buffer[4096];
};

} // namespace core
