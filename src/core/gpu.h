// The GPUs and NPUs of the machine, from /sys. What their clients do comes
// from the process sampler (drm.h) and is joined on here by PCI address.
//
// A sleeping device is never woken: power/runtime_status is read first,
// and when it does not say "active" nothing else of the device is touched.
#pragma once

#include "drm.h"

#include <QString>

namespace core {

struct GpuState {
    QString name; // the PCI address: what tells two cards apart
    QString model;
    QString driver;
    bool sleeping = false;
    std::optional<double> busy; // percent
    std::optional<quint64> vramUsed, vramTotal; // bytes
    std::optional<quint64> sharedUsed, sharedTotal;
    std::optional<double> watts;
    std::optional<double> temperature;
    std::optional<double> mhz;
    std::vector<std::pair<QString, double>> engines; // percent each, of the readable clients
    bool rates = false; // the engines were measured: one not listed is at 0
};

struct NpuState {
    QString name;
    QString model;
    bool sleeping = false;
    std::optional<double> usage;   // percent: the SMU's figure, or the driver's engine time
    std::optional<quint64> memory; // bytes held by the readable clients
    std::optional<double> watts;
    std::optional<double> mhz;
};

// What the SMU of an AMD APU measures for its NPU. amdxdna counts no working
// time, so this is the only usage figure there is: for the whole device,
// not per process.
struct ApuMetrics {
    double npuBusy = 0; // percent, the busiest column
    double npuWatts = 0;
    double npuMhz = 0;
};
// amdgpu's gpu_metrics file. Only format 3.0 (struct gpu_metrics_v3_0 in
// the kernel's kgd_pp_interface.h) carries the NPU; anything else is nothing.
std::optional<ApuMetrics> parseGpuMetrics(QByteArrayView data);

// The name pci.ids gives a device, the part in brackets where there is
// one ("Radeon 880M / 890M"). Empty when the file does not know it.
QString parsePciName(QByteArrayView ids, quint16 vendor, quint16 device);

class DrmProbe {
public:
    explicit DrmProbe(QByteArray sys = "/sys", QByteArray pciIds = "/usr/share/hwdata/pci.ids");
    void setRoot(const QByteArray& sys);

    // Found once, on the first call; read on each.
    void sample(std::vector<GpuState>& gpus, std::vector<NpuState>& npus);

private:
    struct Known {
        QByteArray base; // .../device
        QString name;
        QString model;
        QString driver;
        QByteArray hwmon;
        bool accel = false;
    };
    void find();

    QByteArray m_sys;
    QByteArray m_pciIds;
    std::vector<Known> m_devices;
    bool m_found = false;
};

// Adds what the clients did to the devices they did it on. A GPU is as
// busy as its busiest engine, or as its driver says if that is more.
void attachDrm(std::vector<GpuState>& gpus, std::vector<NpuState>& npus, const std::vector<DrmDevice>& devices);

} // namespace core
