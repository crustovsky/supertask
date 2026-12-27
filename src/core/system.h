// The machine as a whole: CPU, memory, drives and network interfaces, for
// the Performance tab. The counters are four small files and are read on
// every sample so the graphs have a past when the tab is opened; what
// lives in /sys (frequency, temperatures, link speed) is read only while
// the tab shows.
#pragma once

#include "gpu.h"
#include "procfs.h"

#include <QHash>
#include <QString>

#include <optional>
#include <vector>

namespace core {

// /proc/stat: the total, then one entry per "cpuN" line.
std::optional<std::vector<CpuTimes>> parseCpuLines(QByteArrayView text);

struct MemDetail {
    quint64 total = 0; // all in bytes
    quint64 available = 0;
    quint64 cached = 0; // page cache and reclaimable slab, without shmem
    quint64 swapTotal = 0;
    quint64 swapFree = 0;
};
std::optional<MemDetail> parseMemDetail(QByteArrayView text);

struct DiskCounters {
    QByteArray name;
    quint64 bytesRead = 0;
    quint64 bytesWritten = 0;
    quint64 busyMs = 0; // time with at least one request in flight
};
// Every line of /proc/diskstats, partitions included.
std::vector<DiskCounters> parseDiskStats(QByteArrayView text);

struct NetCounters {
    QByteArray name;
    quint64 bytesReceived = 0;
    quint64 bytesSent = 0;
};
std::vector<NetCounters> parseNetDev(QByteArrayView text);

struct LoadAvg {
    double one = 0, five = 0, fifteen = 0;
};
std::optional<LoadAvg> parseLoadAvg(QByteArrayView text);
std::optional<quint64> parseUptime(QByteArrayView text); // seconds

struct Zram {
    quint64 stored = 0; // bytes of memory held, before compression
    quint64 used = 0;   // bytes of RAM they take
};
std::optional<Zram> parseZramStat(QByteArrayView text);
// A hwmon temp*_input file, in degrees Celsius.
std::optional<double> parseMilliDegrees(QByteArrayView text);
QString parseCpuModel(QByteArrayView cpuinfo);

struct CpuState {
    std::optional<double> usage; // percent of the whole machine
    std::vector<double> cores;   // percent of each core; empty on the first sample
    QString model;
    // Below: only with detail.
    std::optional<double> mhz; // mean over the cores
    std::optional<double> temperature;
    std::optional<LoadAvg> load;
    std::optional<quint64> uptime;
};

struct MemoryState {
    std::optional<MemDetail> info;
    std::optional<Zram> zram; // only with detail
};

struct DiskState {
    QString name;
    std::optional<double> active; // percent of the interval
    std::optional<double> read;   // bytes per second
    std::optional<double> write;
    // Below: only with detail.
    QString model;
    quint64 size = 0;
    std::optional<double> temperature;
};

struct NetState {
    QString name;
    std::optional<double> receive; // bytes per second
    std::optional<double> send;
    // Below: only with detail.
    std::optional<int> mbps;
    QString state;
};

// One hwmon sensor, named by what its chip is, then the sensor's label
// where it has one: "CPU Tctl" for k10temp's, "NVMe Composite".
struct TempState {
    QString name;
    double celsius = 0;
};

struct Performance {
    CpuState cpu;
    MemoryState memory;
    std::vector<DiskState> disks;
    std::vector<NetState> nets;
    // Only with detail, like every other read of /sys.
    bool detail = false;
    std::vector<GpuState> gpus;
    std::vector<NpuState> npus;
    std::vector<TempState> temps; // those that could be read, in the kernel's order
};

class SystemSampler {
public:
    explicit SystemSampler(QByteArray proc = "/proc", QByteArray sys = "/sys",
                           QByteArray pciIds = "/usr/share/hwdata/pci.ids");
    void setRoots(const QByteArray& proc, const QByteArray& sys);

    Performance sample(qint64 now, bool detail);

private:
    struct DiskKnown {
        quint64 seen = 0;
        bool whole = false; // a drive, not a partition or a virtual device
        bool described = false;
        std::optional<DiskCounters> last;
        QString model;
        quint64 size = 0;
        QByteArray temperaturePath;
    };
    struct NetKnown {
        quint64 seen = 0;
        bool shown = false;
        std::optional<NetCounters> last;
    };

    QByteArray read(const QByteArray& path) const;
    void describe(const QByteArray& name, DiskKnown& known);

    QByteArray m_proc;
    QByteArray m_sys;
    std::vector<CpuTimes> m_cpu;
    qint64 m_time = 0;
    quint64 m_generation = 0;
    QHash<QByteArray, DiskKnown> m_disks;
    QHash<QByteArray, NetKnown> m_nets;
    QString m_model;
    struct Sensor {
        QString name;
        QByteArray path;
        QByteArray status; // the power/runtime_status of the device it sits on
    };
    void findSensors();

    QByteArray m_cpuTemperaturePath;
    std::vector<Sensor> m_sensors;
    bool m_hwmonScanned = false;
    DrmProbe m_drm;
};

} // namespace core
