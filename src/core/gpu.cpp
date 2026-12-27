#include "gpu.h"

#include "fields.h"

#include <QDir>
#include <QFile>

#include <algorithm>

namespace core {

namespace {

QByteArray readSmall(const QByteArray& path)
{
    QFile file(QString::fromUtf8(path));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.read(256).trimmed();
}

template <typename T>
std::optional<T> numberIn(const QByteArray& path)
{
    T value = 0;
    if (fields::number(QByteArrayView(readSmall(path)), value))
        return value;
    return std::nullopt;
}

// The last part of what a sysfs link points at: "device" gives the PCI
// address, "driver" the driver's name.
QString linkName(const QByteArray& path)
{
    return QFile::symLinkTarget(QString::fromUtf8(path)).section(QLatin1Char('/'), -1);
}

bool numbered(const QString& entry, QLatin1StringView prefix)
{
    if (!entry.startsWith(prefix) || entry.size() == prefix.size())
        return false;
    return std::all_of(entry.begin() + prefix.size(), entry.end(), [](QChar c) { return c.isDigit(); });
}

std::optional<quint16> hexId(const QByteArray& text)
{
    bool ok = false;
    const uint value = text.toUInt(&ok, 16); // "0x1002"
    return ok && value <= 0xffff ? std::optional<quint16>(quint16(value)) : std::nullopt;
}

quint16 wordAt(QByteArrayView data, qsizetype at)
{
    return quint16(quint8(data[at]) | quint8(data[at + 1]) << 8);
}

} // namespace

std::optional<ApuMetrics> parseGpuMetrics(QByteArrayView data)
{
    // Offsets into struct gpu_metrics_v3_0, counted from the kernel source
    // with the padding the compiler adds, and checked against the 264
    // bytes a Strix Point prints. Little-endian: amdgpu's APUs are x86.
    constexpr qsizetype Size = 264, IpuActivity = 46, IpuColumns = 8, IpuPower = 116, IpuClock = 180;
    if (data.size() < Size || wordAt(data, 0) < Size || data[2] != 3 || data[3] != 0)
        return std::nullopt;
    ApuMetrics metrics;
    for (qsizetype column = 0; column < IpuColumns; ++column)
        metrics.npuBusy = std::max(metrics.npuBusy, double(wordAt(data, IpuActivity + 2 * column)));
    metrics.npuBusy = std::min(100.0, metrics.npuBusy);
    metrics.npuWatts = wordAt(data, IpuPower) / 1000.0; // mW
    metrics.npuMhz = wordAt(data, IpuClock);
    return metrics;
}

QString parsePciName(QByteArrayView ids, quint16 vendor, quint16 device)
{
    const QByteArray wantVendor = QByteArray::number(vendor, 16).rightJustified(4, '0') + "  ";
    const QByteArray wantDevice = '\t' + QByteArray::number(device, 16).rightJustified(4, '0') + "  ";
    bool inVendor = false;
    qsizetype at = 0;
    while (at < ids.size()) {
        const qsizetype end = ids.indexOf('\n', at);
        if (end < 0)
            break;
        const QByteArrayView line = ids.sliced(at, end - at);
        at = end + 1;
        if (line.isEmpty() || line[0] == '#')
            continue;
        if (line[0] != '\t') {
            if (inVendor)
                break; // the next vendor: the device is not listed
            inVendor = line.startsWith(wantVendor);
        } else if (inVendor && line.startsWith(wantDevice)) {
            const QByteArrayView name = line.sliced(wantDevice.size());
            const qsizetype open = name.indexOf('['), close = name.lastIndexOf(']');
            return QString::fromUtf8(open >= 0 && close > open + 1 ? name.sliced(open + 1, close - open - 1) : name).trimmed();
        }
    }
    return {};
}

DrmProbe::DrmProbe(QByteArray sys, QByteArray pciIds)
    : m_sys(std::move(sys))
    , m_pciIds(std::move(pciIds))
{
}

void DrmProbe::setRoot(const QByteArray& sys)
{
    m_sys = sys;
    m_devices.clear();
    m_found = false;
}

void DrmProbe::find()
{
    m_found = true;
    QByteArray ids; // 1.7 MB, read at most once and only when there is a GPU to name
    for (const bool accel : {false, true}) {
        const QDir dir(QString::fromUtf8(m_sys + (accel ? "/class/accel" : "/class/drm")));
        const QLatin1StringView prefix(accel ? "accel" : "card");
        for (const QString& entry : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (!numbered(entry, prefix)) // card1-DP-1 is a connector
                continue;
            Known known;
            known.accel = accel;
            known.base = dir.filePath(entry).toUtf8() + "/device";
            known.name = linkName(known.base);
            if (known.name.isEmpty())
                continue; // a card with no device behind it: vkms, a virtual display
            known.driver = linkName(known.base + "/driver");
            if (accel) {
                // Board name as the driver gives it; not every driver does.
                known.model = QString::fromUtf8(readSmall(known.base + "/vbnv"));
            } else {
                const auto vendor = hexId(readSmall(known.base + "/vendor"));
                const auto device = hexId(readSmall(known.base + "/device"));
                if (vendor && device) {
                    if (ids.isEmpty())
                        if (QFile file(QString::fromUtf8(m_pciIds)); file.open(QIODevice::ReadOnly))
                            ids = file.readAll();
                    known.model = parsePciName(ids, *vendor, *device);
                }
                const QDir hwmon(QString::fromUtf8(known.base + "/hwmon"));
                const QStringList sensors = hwmon.entryList({QStringLiteral("hwmon*")}, QDir::Dirs);
                if (!sensors.isEmpty())
                    known.hwmon = hwmon.filePath(sensors.first()).toUtf8();
            }
            m_devices.push_back(std::move(known));
        }
    }
}

void DrmProbe::sample(std::vector<GpuState>& gpus, std::vector<NpuState>& npus)
{
    if (!m_found)
        find();
    std::optional<ApuMetrics> apu;
    for (const Known& known : m_devices) { // the cards first, then the NPUs
        // Reading this file wakes nothing. A device without runtime power
        // management says "unsupported", or has no such file.
        const QByteArray status = readSmall(known.base + "/power/runtime_status");
        const bool sleeping = !status.isEmpty() && status != "active" && status != "unsupported";
        if (known.accel) {
            NpuState npu;
            npu.name = known.name;
            npu.model = known.model;
            npu.sleeping = sleeping;
            // Read from the GPU, so asked of the NPU even while it sleeps:
            // measured, that neither wakes it nor keeps it awake. Asleep it
            // does no work; its power and clock are then only the SMU's
            // filter running out.
            if (apu && known.driver.startsWith(QLatin1String("amdxdna"))) {
                npu.usage = sleeping ? 0.0 : apu->npuBusy;
                if (!sleeping) {
                    npu.watts = apu->npuWatts;
                    npu.mhz = apu->npuMhz;
                }
            }
            npus.push_back(std::move(npu));
            continue;
        }
        GpuState gpu;
        gpu.name = known.name;
        gpu.model = known.model;
        gpu.driver = known.driver;
        gpu.sleeping = sleeping;
        if (!sleeping) {
            if (const auto busy = numberIn<uint>(known.base + "/gpu_busy_percent"))
                gpu.busy = std::min(100.0, double(*busy));
            gpu.vramUsed = numberIn<quint64>(known.base + "/mem_info_vram_used");
            gpu.vramTotal = numberIn<quint64>(known.base + "/mem_info_vram_total");
            gpu.sharedUsed = numberIn<quint64>(known.base + "/mem_info_gtt_used");
            gpu.sharedTotal = numberIn<quint64>(known.base + "/mem_info_gtt_total");
            if (!apu && known.driver == QLatin1String("amdgpu"))
                if (QFile file(QString::fromUtf8(known.base + "/gpu_metrics")); file.open(QIODevice::ReadOnly))
                    apu = parseGpuMetrics(file.read(4096));
            if (!known.hwmon.isEmpty()) {
                if (const auto milli = numberIn<qint64>(known.hwmon + "/temp1_input"))
                    gpu.temperature = double(*milli) / 1000.0;
                auto microwatts = numberIn<quint64>(known.hwmon + "/power1_input");
                if (!microwatts)
                    microwatts = numberIn<quint64>(known.hwmon + "/power1_average");
                if (microwatts)
                    gpu.watts = double(*microwatts) / 1e6;
                if (const auto hz = numberIn<quint64>(known.hwmon + "/freq1_input"))
                    gpu.mhz = double(*hz) / 1e6;
            }
        }
        gpus.push_back(std::move(gpu));
    }
}

void attachDrm(std::vector<GpuState>& gpus, std::vector<NpuState>& npus, const std::vector<DrmDevice>& devices)
{
    for (const DrmDevice& device : devices) {
        const QString name = QString::fromUtf8(device.pdev);
        double busiest = 0;
        for (const auto& engine : device.engines)
            busiest = std::max(busiest, engine.second);
        for (GpuState& gpu : gpus) {
            if (gpu.name != name || !device.rates)
                continue;
            gpu.rates = true;
            for (const auto& [engine, percent] : device.engines)
                gpu.engines.emplace_back(QString::fromUtf8(engine), std::min(100.0, percent));
            // amdgpu's own figure is the 3D engine alone: a video encode
            // at 57% reads 4% there. The busiest engine is the truer top.
            if (!gpu.sleeping && !device.engines.empty())
                gpu.busy = std::min(100.0, std::max(gpu.busy.value_or(0), busiest));
        }
        for (NpuState& npu : npus) {
            if (npu.name != name)
                continue;
            npu.memory = device.memory;
            if (device.rates && !device.engines.empty())
                npu.usage = std::min(100.0, std::max(npu.usage.value_or(0), busiest));
        }
    }
}

} // namespace core
