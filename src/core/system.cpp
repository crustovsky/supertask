#include "system.h"

#include "fields.h"

#include <QDir>
#include <QFile>

#include <algorithm>

#include <fcntl.h>
#include <unistd.h>

namespace core {

using namespace fields;

namespace {

// Calls line(text) for every newline-terminated line. An unterminated tail
// is not passed on: it may be cut.
template <typename F>
void eachLine(QByteArrayView text, F line)
{
    qsizetype at = 0;
    while (at < text.size()) {
        const qsizetype end = text.indexOf('\n', at);
        if (end < 0)
            return;
        line(text.sliced(at, end - at));
        at = end + 1;
    }
}

std::optional<double> rate(quint64 now, quint64 before, double seconds)
{
    if (seconds <= 0 || now < before)
        return std::nullopt; // a counter that went back was reset
    return double(now - before) / seconds;
}

} // namespace

std::optional<std::vector<CpuTimes>> parseCpuLines(QByteArrayView text)
{
    std::vector<CpuTimes> all;
    bool bad = false;
    eachLine(text, [&](QByteArrayView line) {
        if (!line.startsWith("cpu"))
            return;
        // parseCpuTotal wants "cpu " and a newline; give each line both.
        const qsizetype space = line.indexOf(' ');
        if (space < 0) {
            bad = true;
            return;
        }
        const QByteArray asTotal = "cpu " + line.sliced(space + 1).toByteArray() + '\n';
        if (const auto times = parseCpuTotal(asTotal))
            all.push_back(*times);
        else
            bad = true;
    });
    if (bad || all.empty())
        return std::nullopt;
    return all;
}

std::optional<MemDetail> parseMemDetail(QByteArrayView text)
{
    const auto total = valueOf(text, "MemTotal:");
    const auto available = valueOf(text, "MemAvailable:");
    const auto cached = valueOf(text, "Cached:");
    const auto reclaimable = valueOf(text, "SReclaimable:");
    const auto shmem = valueOf(text, "Shmem:");
    const auto swapTotal = valueOf(text, "SwapTotal:");
    const auto swapFree = valueOf(text, "SwapFree:");
    if (!total || !available || !cached || !reclaimable || !shmem || !swapTotal || !swapFree || *available > *total
        || *swapFree > *swapTotal)
        return std::nullopt;
    MemDetail m;
    m.total = *total * 1024;
    m.available = *available * 1024;
    // Shmem is counted in Cached but cannot be dropped like a cache.
    m.cached = (*cached + *reclaimable - std::min(*shmem, *cached)) * 1024;
    m.swapTotal = *swapTotal * 1024;
    m.swapFree = *swapFree * 1024;
    return m;
}

std::vector<DiskCounters> parseDiskStats(QByteArrayView text)
{
    std::vector<DiskCounters> disks;
    eachLine(text, [&](QByteArrayView line) {
        QByteArrayView rest = line;
        nextField(rest); // major
        nextField(rest); // minor
        DiskCounters d;
        d.name = nextField(rest).toByteArray();
        // reads, merged, sectors, ms, writes, merged, sectors, ms, in flight, busy ms
        quint64 f[10];
        for (quint64& value : f)
            if (!number(nextField(rest), value))
                return;
        if (d.name.isEmpty())
            return;
        d.bytesRead = f[2] * 512; // a sector here is 512 bytes on every drive
        d.bytesWritten = f[6] * 512;
        d.busyMs = f[9];
        disks.push_back(std::move(d));
    });
    return disks;
}

std::vector<NetCounters> parseNetDev(QByteArrayView text)
{
    std::vector<NetCounters> nets;
    eachLine(text, [&](QByteArrayView line) {
        const qsizetype colon = line.indexOf(':');
        if (colon < 0)
            return; // the two header lines
        NetCounters n;
        n.name = line.first(colon).trimmed().toByteArray();
        QByteArrayView rest = line.sliced(colon + 1);
        // Eight receive counters, then eight transmit ones; bytes lead both.
        quint64 f[9];
        for (quint64& value : f)
            if (!number(nextField(rest), value))
                return;
        if (n.name.isEmpty())
            return;
        n.bytesReceived = f[0];
        n.bytesSent = f[8];
        nets.push_back(std::move(n));
    });
    return nets;
}

std::optional<LoadAvg> parseLoadAvg(QByteArrayView text)
{
    QByteArrayView rest = text;
    LoadAvg load;
    if (!number(nextField(rest), load.one) || !number(nextField(rest), load.five)
        || !number(nextField(rest), load.fifteen) || rest.isEmpty())
        return std::nullopt;
    return load;
}

std::optional<quint64> parseUptime(QByteArrayView text)
{
    QByteArrayView rest = text;
    double seconds = 0;
    if (!number(nextField(rest), seconds) || rest.isEmpty() || seconds < 0)
        return std::nullopt;
    return quint64(seconds);
}

std::optional<Zram> parseZramStat(QByteArrayView text)
{
    // orig_data_size compr_data_size mem_used_total ...
    QByteArrayView rest = text;
    Zram z;
    quint64 compressed = 0;
    if (!number(nextField(rest), z.stored) || !number(nextField(rest), compressed) || !number(nextField(rest), z.used)
        || rest.isEmpty())
        return std::nullopt;
    return z;
}

std::optional<double> parseMilliDegrees(QByteArrayView text)
{
    if (!text.endsWith('\n'))
        return std::nullopt;
    qint64 value = 0;
    if (!number(text.chopped(1), value))
        return std::nullopt;
    return double(value) / 1000.0;
}

QString parseCpuModel(QByteArrayView cpuinfo)
{
    QString model;
    eachLine(cpuinfo, [&](QByteArrayView line) {
        if (model.isEmpty() && line.startsWith("model name"))
            model = QString::fromUtf8(line.sliced(line.indexOf(':') + 1).trimmed());
    });
    return model;
}

SystemSampler::SystemSampler(QByteArray proc, QByteArray sys, QByteArray pciIds)
    : m_proc(std::move(proc))
    , m_sys(std::move(sys))
    , m_drm(m_sys, std::move(pciIds))
{
}

void SystemSampler::setRoots(const QByteArray& proc, const QByteArray& sys)
{
    m_proc = proc;
    m_sys = sys;
    m_drm.setRoot(sys);
}

// The head of a file: all of every file read here but /proc/cpuinfo.
QByteArray SystemSampler::read(const QByteArray& path) const
{
    const int fd = open(path.constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return {};
    QByteArray text(16384, Qt::Uninitialized);
    qsizetype size = 0;
    for (;;) {
        const ssize_t n = ::read(fd, text.data() + size, size_t(text.size() - size));
        if (n <= 0)
            break;
        size += n;
        if (size == text.size())
            break;
    }
    close(fd);
    text.truncate(size);
    return text;
}

// What does not change while a drive is attached.
void SystemSampler::describe(const QByteArray& name, DiskKnown& known)
{
    known.described = true;
    const QByteArray base = m_sys + "/block/" + name;
    known.model = QString::fromUtf8(read(base + "/device/model").trimmed());
    known.size = read(base + "/size").trimmed().toULongLong() * 512;
    // NVMe hangs its sensor on the controller, drivetemp one level deeper.
    for (const char* below : {"/device", "/device/hwmon"}) {
        const QDir dir(QString::fromUtf8(base + below));
        const QStringList sensors = dir.entryList({QStringLiteral("hwmon*")}, QDir::Dirs);
        for (const QString& sensor : sensors) {
            const QString path = dir.filePath(sensor) + QStringLiteral("/temp1_input");
            if (QFile::exists(path)) {
                known.temperaturePath = path.toUtf8();
                return;
            }
        }
    }
}

Performance SystemSampler::sample(qint64 now, bool detail)
{
    Performance out;
    const double seconds = m_time ? double(now - m_time) / 1e9 : 0;
    m_time = now;
    ++m_generation;

    if (auto cpu = parseCpuLines(read(m_proc + "/stat"))) {
        auto busy = [](const CpuTimes& a, const CpuTimes& b) -> std::optional<double> {
            if (a.total <= b.total || a.idle < b.idle)
                return std::nullopt;
            const quint64 total = a.total - b.total;
            return 100.0 * double(total - std::min(a.idle - b.idle, total)) / double(total);
        };
        if (cpu->size() == m_cpu.size()) {
            out.cpu.usage = busy((*cpu)[0], m_cpu[0]);
            for (size_t i = 1; i < cpu->size(); ++i)
                out.cpu.cores.push_back(busy((*cpu)[i], m_cpu[i]).value_or(0));
        }
        m_cpu = std::move(*cpu);
    } else {
        m_cpu.clear();
    }
    out.memory.info = parseMemDetail(read(m_proc + "/meminfo"));

    for (DiskCounters& counters : parseDiskStats(read(m_proc + "/diskstats"))) {
        auto it = m_disks.find(counters.name);
        if (it == m_disks.end()) {
            it = m_disks.insert(counters.name, DiskKnown());
            // A drive has a device behind it. Partitions are not in
            // /sys/block at all; loop, zram and device-mapper have none.
            it->whole = QFile::exists(QString::fromUtf8(m_sys + "/block/" + counters.name + "/device"));
        }
        DiskKnown& known = *it;
        known.seen = m_generation;
        if (!known.whole)
            continue;
        DiskState disk;
        disk.name = QString::fromUtf8(counters.name);
        if (known.last) {
            disk.read = rate(counters.bytesRead, known.last->bytesRead, seconds);
            disk.write = rate(counters.bytesWritten, known.last->bytesWritten, seconds);
            if (const auto busy = rate(counters.busyMs, known.last->busyMs, seconds))
                disk.active = std::min(100.0, *busy / 10.0); // ms per second to percent
        }
        if (detail) {
            if (!known.described)
                describe(counters.name, known);
            disk.model = known.model;
            disk.size = known.size;
            if (!known.temperaturePath.isEmpty())
                disk.temperature = parseMilliDegrees(read(known.temperaturePath));
        }
        known.last = std::move(counters);
        out.disks.push_back(std::move(disk));
    }

    for (NetCounters& counters : parseNetDev(read(m_proc + "/net/dev"))) {
        auto it = m_nets.find(counters.name);
        const QByteArray base = m_sys + "/class/net/" + counters.name;
        if (it == m_nets.end()) {
            it = m_nets.insert(counters.name, NetKnown());
            // Hardware, and tunnels (type 65534: WireGuard, Tailscale).
            // Not loopback, bridges or the two ends of a container's veth.
            it->shown = QFile::exists(QString::fromUtf8(base + "/device")) || read(base + "/type").trimmed() == "65534";
        }
        NetKnown& known = *it;
        known.seen = m_generation;
        if (!known.shown)
            continue;
        NetState net;
        net.name = QString::fromUtf8(counters.name);
        if (known.last) {
            net.receive = rate(counters.bytesReceived, known.last->bytesReceived, seconds);
            net.send = rate(counters.bytesSent, known.last->bytesSent, seconds);
        }
        if (detail) {
            net.state = QString::fromUtf8(read(base + "/operstate").trimmed());
            bool ok = false;
            const int mbps = read(base + "/speed").trimmed().toInt(&ok);
            if (ok && mbps > 0)
                net.mbps = mbps;
        }
        known.last = std::move(counters);
        out.nets.push_back(std::move(net));
    }
    // A drive or an interface that is gone takes its counters with it.
    m_disks.removeIf([this](const auto& item) { return item.value().seen != m_generation; });
    m_nets.removeIf([this](const auto& item) { return item.value().seen != m_generation; });

    if (m_model.isEmpty())
        m_model = parseCpuModel(read(m_proc + "/cpuinfo"));
    out.cpu.model = m_model;
    if (!detail)
        return out;
    out.detail = true;
    m_drm.sample(out.gpus, out.npus);

    out.cpu.load = parseLoadAvg(read(m_proc + "/loadavg"));
    out.cpu.uptime = parseUptime(read(m_proc + "/uptime"));
    if (const QByteArray zram = read(m_sys + "/block/zram0/mm_stat"); !zram.isEmpty())
        out.memory.zram = parseZramStat(zram);

    double khz = 0;
    int counted = 0;
    for (size_t core = 0; core + 1 < m_cpu.size(); ++core) {
        const QByteArray path = m_sys + "/devices/system/cpu/cpu" + QByteArray::number(qulonglong(core))
            + "/cpufreq/scaling_cur_freq";
        bool ok = false;
        const double value = read(path).trimmed().toDouble(&ok);
        if (ok) {
            khz += value;
            ++counted;
        }
    }
    if (counted)
        out.cpu.mhz = khz / counted / 1000.0;

    if (!m_hwmonScanned)
        findSensors();
    if (!m_cpuTemperaturePath.isEmpty())
        out.cpu.temperature = parseMilliDegrees(read(m_cpuTemperaturePath));
    // A sensor on a sleeping device is not asked: a GPU would wake for it.
    QByteArray status, verdict;
    for (const Sensor& sensor : m_sensors) {
        if (sensor.status != status) {
            status = sensor.status;
            verdict = read(status).trimmed();
        }
        if (!verdict.isEmpty() && verdict != "active" && verdict != "unsupported")
            continue;
        if (const auto celsius = parseMilliDegrees(read(sensor.path)))
            out.temps.push_back({sensor.name, *celsius});
    }
    return out;
}

namespace {

// What a chip is, where its name does not say: "k10temp" is the CPU. One
// that is not known keeps the name its driver gave it.
QByteArray chipTitle(const QByteArray& name)
{
    static constexpr std::pair<const char*, const char*> known[] = {
        {"k10temp", "CPU"}, {"zenpower", "CPU"}, {"coretemp", "CPU"}, {"cpu_thermal", "CPU"},
        {"amdgpu", "GPU"},  {"radeon", "GPU"},   {"nouveau", "GPU"},  {"i915", "GPU"},
        {"xe", "GPU"},      {"nvme", "NVMe"},    {"acpitz", "ACPI"},  {"iwlwifi", "Wi-Fi"},
    };
    for (const auto& [chip, title] : known)
        if (name == chip || name.startsWith(QByteArray(chip) + '_'))
            return title;
    return name.contains("_phy") ? QByteArray("Wi-Fi") : name; // mt7921_phy0, ath11k_phy0
}

} // namespace

void SystemSampler::findSensors()
{
    m_hwmonScanned = true;
    const QDir dir(QString::fromUtf8(m_sys + "/class/hwmon"));
    for (const QString& chip : dir.entryList({QStringLiteral("hwmon*")}, QDir::Dirs)) {
        const QByteArray base = dir.filePath(chip).toUtf8();
        const QByteArray name = read(base + "/name").trimmed();
        if (m_cpuTemperaturePath.isEmpty()
            && (name == "k10temp" || name == "zenpower" || name == "coretemp" || name == "cpu_thermal"))
            m_cpuTemperaturePath = base + "/temp1_input";
        const QStringList inputs = QDir(QString::fromUtf8(base)).entryList({QStringLiteral("temp*_input")}, QDir::Files, QDir::Name);
        for (const QString& input : inputs) {
            const QByteArray path = base + '/' + input.toUtf8();
            const QByteArray label = read(path.chopped(5) + "label").trimmed(); // temp1_input, temp1_label
            QString title = QString::fromUtf8(label.isEmpty() ? chipTitle(name) : chipTitle(name) + ' ' + label);
            // Two drives are both "nvme Composite": the second says which it is.
            const auto taken = [&](const Sensor& s) { return s.name == title; };
            if (std::ranges::any_of(m_sensors, taken))
                title += QStringLiteral(" (%1)").arg(chip);
            m_sensors.push_back({title, path, base + "/device/power/runtime_status"});
        }
    }
}

} // namespace core
