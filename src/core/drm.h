// What a process does with a GPU or an NPU, from the drm-* keys the kernel
// prints in /proc/<pid>/fdinfo/<fd> for an open DRM device. One client is
// one open of the device; a process may hold it on several fds, and
// several processes may hold the same one.
#pragma once

#include <QByteArray>

#include <optional>
#include <utility>
#include <vector>

namespace core {

struct DrmClient {
    QByteArray pdev; // the PCI address, as in /sys/bus/pci/devices
    quint64 id = 0;
    // Nanoseconds each engine has worked for this client since it opened.
    std::vector<std::pair<QByteArray, quint64>> engines;
    quint64 memory = 0; // bytes, every region added up
};

// Nothing for a file that is not a DRM client's. Only lines that end in a
// newline count, so a short read loses its last line, not its meaning.
std::optional<DrmClient> parseDrmFdinfo(QByteArrayView text);

// One device's share of a sample: all its readable clients together.
struct DrmDevice {
    QByteArray pdev;
    bool accel = false; // opened through /dev/accel: an NPU, not a GPU
    bool rates = false; // false on the first look: engines hold nothing yet
    std::vector<std::pair<QByteArray, double>> engines; // percent of the interval
    quint64 memory = 0;
};

} // namespace core
