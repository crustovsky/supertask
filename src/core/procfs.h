// Parsers for the /proc files a sample reads. Each takes the file's text and
// returns nothing when the text is malformed or cut short: a half-read
// number is worse than a blank cell.
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <optional>

namespace core {

// /proc/<pid>/stat. Times are in clock ticks.
struct StatLine {
    int pid = 0;
    QByteArray comm;
    char state = '?';
    int ppid = 0;
    quint32 flags = 0;
    quint64 utime = 0;
    quint64 stime = 0;
    int priority = 0;
    int nice = 0;
    quint64 startTime = 0;

    bool kernelThread() const { return flags & 0x00200000; } // PF_KTHREAD
};
std::optional<StatLine> parseStat(QByteArrayView text);

// /proc/<pid>/statm, in pages.
struct Statm {
    quint64 resident = 0;
    quint64 shared = 0;
};
std::optional<Statm> parseStatm(QByteArrayView text);

// /proc/<pid>/io: bytes that reached or left a block device.
struct IoCounters {
    quint64 readBytes = 0;
    quint64 writeBytes = 0;
};
std::optional<IoCounters> parseIo(QByteArrayView text);

// The first line of /proc/stat, summed. idle includes iowait.
struct CpuTimes {
    quint64 total = 0;
    quint64 idle = 0;
};
std::optional<CpuTimes> parseCpuTotal(QByteArrayView text);

// /proc/meminfo, in bytes.
struct MemInfo {
    quint64 total = 0;
    quint64 available = 0;
};
std::optional<MemInfo> parseMemInfo(QByteArrayView text);

// The cgroup v2 path from /proc/<pid>/cgroup ("0::/a/b"), empty without one.
QByteArray parseCgroup(QByteArrayView text);

// /proc/<pid>/cmdline: NUL-separated arguments.
struct CmdLine {
    QString text;     // arguments joined with spaces
    QString program;  // basename of the first argument
};
CmdLine parseCmdLine(QByteArrayView text);

} // namespace core
