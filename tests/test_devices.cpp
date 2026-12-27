// The collectors of the machine rather than of its processes: CPU, memory,
// drives, interfaces, sockets, GPUs and the NPU, each against fixtures.
#include "core/drm.h"
#include "core/gpu.h"
#include "core/history.h"
#include "core/netdiag.h"
#include "core/sampler.h"
#include "core/system.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sock_diag.h>
#include <linux/tcp.h>

using namespace core;

namespace {

const Process* find(const Sample& sample, int pid)
{
    for (const Process& p : sample.processes)
        if (p.pid == pid)
            return &p;
    return nullptr;
}

// One socket's answer as the kernel words it: header, inet_diag_msg, and
// a tcp_info attribute of the given length.
QByteArray diagMessage(quint32 inode, quint64 acked, quint64 received, size_t infoSize = sizeof(tcp_info))
{
    tcp_info info{};
    info.tcpi_bytes_acked = acked;
    info.tcpi_bytes_received = received;
    inet_diag_msg diag{};
    diag.idiag_inode = inode;
    rtattr other{RTA_LENGTH(4), INET_DIAG_TOS};
    rtattr attribute{static_cast<unsigned short>(RTA_LENGTH(infoSize)), INET_DIAG_INFO};
    QByteArray body(reinterpret_cast<const char*>(&diag), sizeof diag);
    body.append(reinterpret_cast<const char*>(&other), sizeof other).append(4, '\0');
    body.append(reinterpret_cast<const char*>(&attribute), sizeof attribute);
    body.append(reinterpret_cast<const char*>(&info), qsizetype(infoSize));
    body.append(QByteArray(RTA_ALIGN(body.size()) - body.size(), '\0'));
    nlmsghdr header{};
    header.nlmsg_len = quint32(NLMSG_HDRLEN + body.size());
    header.nlmsg_type = SOCK_DIAG_BY_FAMILY;
    return QByteArray(reinterpret_cast<const char*>(&header), sizeof header) + body;
}

QByteArray diagEnd(quint16 type)
{
    nlmsghdr header{};
    header.nlmsg_len = NLMSG_HDRLEN + 4;
    header.nlmsg_type = type;
    return QByteArray(reinterpret_cast<const char*>(&header), sizeof header) + QByteArray(4, '\0');
}

} // namespace

class TestDevices : public QObject {
    Q_OBJECT
private slots:
    void systemParsers()
    {
        const auto cpus = parseCpuLines("cpu  300 0 200 1300 200 0 0 0 0 0\ncpu0 250 0 150 550 50 0 0 0 0 0\n"
                                        "cpu1 50 0 50 750 150 0 0 0 0 0\nintr 5\n");
        QVERIFY(cpus);
        QCOMPARE(cpus->size(), size_t(3));
        QCOMPARE((*cpus)[1].total, 1000u);
        QCOMPARE((*cpus)[2].idle, 900u);
        QVERIFY(!parseCpuLines("cpu  300 0 200 1300\ncpu0 250 0 x 550\n"));
        QVERIFY(!parseCpuLines("intr 5\n"));
        QVERIFY(!parseCpuLines(""));
        // A last line without its newline is not counted, never half read.
        QCOMPARE(parseCpuLines("cpu  1 2 3 4\ncpu0 1 2 3 4\ncpu1 1 2 3")->size(), size_t(2));

        const QByteArray meminfo = "MemTotal: 16000000 kB\nMemAvailable: 10000000 kB\nCached: 3000000 kB\n"
                                   "Shmem: 500000 kB\nSReclaimable: 200000 kB\nSwapTotal: 4000000 kB\nSwapFree: 3000000 kB\n";
        const auto mem = parseMemDetail(meminfo);
        QVERIFY(mem);
        QCOMPARE(mem->cached, 2700000ull * 1024); // shmem is not a cache
        QCOMPARE(mem->swapTotal - mem->swapFree, 1000000ull * 1024);
        QVERIFY(!parseMemDetail(meminfo.chopped(1)));
        QVERIFY(!parseMemDetail("MemTotal: 16000000 kB\n"));

        const auto disks = parseDiskStats(" 259 0 nvme0n1 100 0 6096 50 200 0 6048 80 0 2000 130 0 0\n"
                                          " 7 0 loop0 1 0 2\ngarbage\n\n 8 0 sda 1 0 8 0 1 0 16 0 0 5 5");
        QCOMPARE(disks.size(), size_t(1)); // short, garbage and unterminated lines are dropped
        QCOMPARE(disks[0].name, QByteArray("nvme0n1"));
        QCOMPARE(disks[0].bytesRead, 6096u * 512);
        QCOMPARE(disks[0].bytesWritten, 6048u * 512);
        QCOMPARE(disks[0].busyMs, 2000u);

        const auto nets = parseNetDev("Inter-|   Receive  |  Transmit\n face |bytes packets|bytes packets\n"
                                      "    lo: 5000 50 0 0 0 0 0 0 6000 50 0 0 0 0 0 0\n"
                                      " wlan0:2001000 10 0 0 0 0 0 0 1000500 10 0 0 0 0 0 0\n eth0: 1 2 3\n");
        QCOMPARE(nets.size(), size_t(2));
        QCOMPARE(nets[1].name, QByteArray("wlan0")); // no space after the colon once numbers are wide
        QCOMPARE(nets[1].bytesReceived, 2001000u);
        QCOMPARE(nets[1].bytesSent, 1000500u);
        QVERIFY(parseNetDev("").empty());

        QCOMPARE(parseLoadAvg("1.10 1.07 0.84 1/1025 611900\n")->five, 1.07);
        QVERIFY(!parseLoadAvg("1.10 1.07"));
        QVERIFY(!parseLoadAvg("a b c d\n"));
        QCOMPARE(*parseUptime("100134.36 418839.90\n"), 100134u);
        QVERIFY(!parseUptime("100134.3"));
        QVERIFY(!parseUptime(""));
        QCOMPARE(parseZramStat("1310859264 614070604 704585728 0 1565417472\n")->used, 704585728u);
        QVERIFY(!parseZramStat("1310859264 614070604 7045"));
        QCOMPARE(*parseMilliDegrees("45125\n"), 45.125);
        QCOMPARE(*parseMilliDegrees("-5000\n"), -5.0);
        QVERIFY(!parseMilliDegrees("451"));
        QVERIFY(!parseMilliDegrees("\n"));
        QVERIFY(!parseMilliDegrees("warm\n"));
        QCOMPARE(parseCpuModel("processor\t: 0\nmodel name\t: Test CPU 9000\nmodel name\t: Other\n"),
                 QStringLiteral("Test CPU 9000"));
        QCOMPARE(parseCpuModel("model name\t: cut"), QString());
    }

    void systemSamplerTurnsTwoReadsIntoRates()
    {
        SystemSampler sampler(FIXTURES "/proc-a", FIXTURES "/sys");
        const Performance first = sampler.sample(1'000'000'000, false);
        QVERIFY(!first.cpu.usage);
        QVERIFY(first.cpu.cores.empty());
        QCOMPARE(first.cpu.model, QStringLiteral("Test CPU 9000"));
        QCOMPARE(first.disks.size(), size_t(1)); // no partition, loop or zram
        QVERIFY(!first.disks[0].read);
        QVERIFY(first.disks[0].model.isEmpty()); // /sys is not read without detail
        QVERIFY(!first.cpu.temperature);
        QCOMPARE(first.nets.size(), size_t(2)); // hardware and the tunnel; not lo, not veth
        QVERIFY(!first.nets[0].receive);

        sampler.setRoots(FIXTURES "/proc-b", FIXTURES "/sys");
        const Performance second = sampler.sample(3'000'000'000, true);
        QCOMPARE(*second.cpu.usage, 30.0);
        QCOMPARE(second.cpu.cores, (std::vector<double>{60.0, 0.0}));
        QCOMPARE(*second.cpu.mhz, 2500.0);
        QCOMPARE(*second.cpu.temperature, 45.125); // k10temp, not the ACPI zone
        QCOMPARE(second.cpu.load->one, 1.10);
        QCOMPARE(*second.cpu.uptime, 100134u);
        QCOMPARE(second.memory.info->total - second.memory.info->available, 6000000ull * 1024);
        QCOMPARE(second.memory.zram->stored, 1310859264u);
        const DiskState& disk = second.disks[0];
        QCOMPARE(disk.name, QStringLiteral("nvme0n1"));
        QCOMPARE(*disk.read, 1048576.0);
        QCOMPARE(*disk.write, 524288.0);
        QCOMPARE(*disk.active, 50.0);
        QCOMPARE(disk.model, QStringLiteral("Test Drive 1TB"));
        QCOMPARE(disk.size, 2000000ull * 512);
        QCOMPARE(*disk.temperature, 38.85);
        const NetState& wlan = second.nets[0];
        QCOMPARE(wlan.name, QStringLiteral("wlan0"));
        QCOMPARE(*wlan.receive, 1'000'000.0);
        QCOMPARE(*wlan.send, 500'000.0);
        QCOMPARE(wlan.state, QStringLiteral("up"));
        QVERIFY(!wlan.mbps); // wifi reports -1
        QCOMPARE(*second.nets[1].receive, 0.0);

        // Every sensor that can be read, named by what its chip is. Not the
        // one that says "junk", and not the sleeping GPU's, which says 99.
        QVERIFY(first.temps.empty()); // /sys is not read without detail
        std::vector<std::pair<QString, double>> temps;
        for (const TempState& temp : second.temps)
            temps.emplace_back(temp.name, temp.celsius);
        const std::vector<std::pair<QString, double>> expected{{QStringLiteral("ACPI"), 20.0},
                                                               {QStringLiteral("NVMe Composite"), 32.0},
                                                               {QStringLiteral("GPU"), 43.0},
                                                               {QStringLiteral("CPU Tctl"), 45.125},
                                                               {QStringLiteral("Wi-Fi"), 44.0}, // mt7921_phy0
                                                               {QStringLiteral("NVMe Composite (hwmon9)"), 31.0}};
        QCOMPARE(temps, expected);
        PerfHistory heat;
        heat.push(first);
        QVERIFY(heat.temps.empty()); // a sample without sensors is not a 0 degree point
        heat.push(second);
        QCOMPARE(heat.temps.at(QStringLiteral("CPU Tctl")).at(0), 45.125);
        QCOMPARE(heat.temps.at(QStringLiteral("GPU")).at(0), 43.0);

        // Counters that went back (a device reset) give a blank, not a huge number.
        sampler.setRoots(FIXTURES "/proc-a", FIXTURES "/sys");
        const Performance back = sampler.sample(5'000'000'000, false);
        QVERIFY(!back.disks[0].read);
        QVERIFY(!back.nets[0].receive);
        QVERIFY(!back.cpu.usage);

        PerfHistory history;
        history.push(first);
        QCOMPARE(history.cpu.size(), 0); // a blank leaves no point
        history.push(second);
        QCOMPARE(history.cpu.size(), 1);
        QCOMPARE(history.cores.size(), size_t(2));
        QCOMPARE(history.memory.at(0), 25.0);
        QCOMPARE(history.memory.at(1), 37.5);
        QCOMPARE(history.disks.at(QStringLiteral("nvme0n1")).active.at(0), 50.0);
        QCOMPARE(history.nets.at(QStringLiteral("wlan0")).receive.max(), 1'000'000.0);
        Performance unplugged = second;
        unplugged.disks.clear();
        history.push(unplugged);
        QCOMPARE(history.disks.size(), size_t(1)); // kept until whoever draws it lets go
        history.prune();
        QVERIFY(history.disks.empty());

        History ring;
        for (int i = 0; i < History::Capacity + 5; ++i)
            ring.push(i);
        QCOMPARE(ring.size(), int(History::Capacity));
        QCOMPARE(ring.at(0), 5.0);
        QCOMPARE(ring.at(History::Capacity - 1), double(History::Capacity + 4));

        QVERIFY(SystemSampler("/nonexistent", "/nonexistent").sample(1, true).disks.empty());
    }

    void socketDiagnostics()
    {
        const QByteArray dump = diagMessage(5001, 1000, 500) + diagMessage(5002, 7, 0) + diagEnd(NLMSG_DONE);
        bool done = false, failed = false;
        auto sockets = parseInetDiag(dump, &done, &failed);
        QCOMPARE(sockets.size(), size_t(2));
        QCOMPARE(sockets[0].inode, 5001u);
        QCOMPARE(sockets[0].bytes, 1500u);
        QCOMPARE(sockets[1].bytes, 7u);
        QVERIFY(done);
        QVERIFY(!failed);

        // Cut anywhere, it never reads past the end and never invents a socket.
        for (qsizetype length = 0; length < dump.size(); ++length) {
            done = false;
            QVERIFY(parseInetDiag(QByteArrayView(dump).first(length), &done).size() <= 2);
            QVERIFY(!done);
        }
        // A tcp_info from before the byte counters existed tells nothing.
        QVERIFY(parseInetDiag(diagMessage(5001, 1, 1, 64)).empty());
        // Lengths that lie.
        QByteArray lying = diagMessage(5001, 1, 1);
        lying[0] = char(0xff);
        lying[1] = char(0xff);
        QVERIFY(parseInetDiag(lying).empty());
        lying = diagMessage(5001, 1, 1);
        lying[0] = 3; // shorter than its own header
        lying[1] = 0;
        QVERIFY(parseInetDiag(lying).empty());
        failed = false;
        QVERIFY(parseInetDiag(diagEnd(NLMSG_ERROR) + dump, nullptr, &failed).empty());
        QVERIFY(failed);
        QVERIFY(parseInetDiag(QByteArray(100, '\xff')).empty());
        QVERIFY(parseInetDiag("").empty());

        QCOMPARE(socketInode("socket:[5001]"), 5001u);
        QCOMPARE(socketInode("socket:[]"), 0u);
        QCOMPARE(socketInode("socket:[12x]"), 0u);
        QCOMPARE(socketInode("socket:[5001"), 0u);
        QCOMPARE(socketInode("pipe:[5001]"), 0u);
        QCOMPARE(socketInode("/dev/null"), 0u);
        QCOMPARE(socketInode(""), 0u);

        // The kernel itself, where it can be asked.
        if (!querySockets())
            QSKIP("this kernel or container answers no socket diagnostics");
    }

    void samplerMapsSocketsToProcesses()
    {
        Sampler sampler(FIXTURES "/proc-a");
        std::vector<SocketBytes> table = {{5001, 1000}, {5002, 0}, {5003, 400}, {9999, 50000}};
        sampler.setSocketSource([&] { return std::optional(table); });
        SampleOptions options;
        options.network = true;
        const Sample first = sampler.sample(1'000'000'000, options);
        QVERIFY(!find(first, 200)->network); // one look at the counters is not a rate

        // Two seconds on: 5001 moved 3000 bytes, 5003 moved 600, 5002 closed
        // and 5004 is new with 200 bytes, all of them moved since.
        table = {{5001, 4000}, {5003, 1000}, {5004, 200}, {9999, 90000}};
        sampler.setRoot(FIXTURES "/proc-b");
        const Sample second = sampler.sample(3'000'000'000, options);
        // The shared socket 5003 goes to whichever of the two is read
        // first, and to that one only.
        const double kitty = *find(second, 200)->network, child = *find(second, 300)->network;
        QCOMPARE(kitty + child, 1800.0); // (3000 + 600) / 2 s, nothing twice
        QVERIFY(kitty == 1800.0 || kitty == 1500.0);
        QCOMPARE(*find(second, 400)->network, 0.0); // readable, no sockets
        QVERIFY(!find(second, 1)->network); // its fds cannot be listed: blank

        // The kernel does not answer: blank, not 0.
        sampler.setSocketSource([] { return std::optional<std::vector<SocketBytes>>(); });
        QVERIFY(!find(sampler.sample(4'000'000'000, options), 200)->network);
        // The column is hidden: nothing is asked.
        bool asked = false;
        sampler.setSocketSource([&] { asked = true; return std::optional(table); });
        options.network = false;
        QVERIFY(!find(sampler.sample(5'000'000'000, options), 200)->network);
        QVERIFY(!asked);
    }

    void drmFdinfo()
    {
        const QByteArray amd = "pos:\t0\nflags:\t02100002\ndrm-driver:\tamdgpu\ndrm-client-id:\t10\n"
                               "drm-pdev:\t0000:62:00.0\ndrm-total-gtt:\t2 MiB\ndrm-total-vram:\t12 KiB\n"
                               "drm-shared-vram:\t5 MiB\ndrm-memory-vram:\t99 KiB\ndrm-memory-gtt: \t99 KiB\n"
                               "drm-engine-gfx:\t1917144755567 ns\ndrm-engine-capacity-gfx:\t4\n"
                               "drm-engine-compute:\t1093580070 ns\n";
        const auto client = parseDrmFdinfo(amd);
        QVERIFY(client.has_value());
        QCOMPARE(client->id, 10u);
        QCOMPARE(client->pdev, QByteArray("0000:62:00.0"));
        QCOMPARE(client->memory, quint64(2 * 1024 * 1024 + 12 * 1024)); // drm-total-* wins, shared is not added
        QCOMPARE(client->engines.size(), size_t(2));
        QCOMPARE(client->engines[0].first, QByteArray("gfx"));
        QCOMPARE(client->engines[0].second, 1917144755567u);
        QCOMPARE(client->engines[1].first, QByteArray("compute"));

        // Only the older keys: they are what there is.
        QCOMPARE(parseDrmFdinfo("drm-client-id:\t1\ndrm-memory-vram:\t3 KiB\ndrm-memory-gtt: \t1 KiB\n")->memory, 4096u);
        // The read ended inside the last engine line: that engine is not
        // there, and no half number is taken for a whole one.
        const auto cut = parseDrmFdinfo(QByteArrayView(amd).chopped(8));
        QVERIFY(cut.has_value());
        QCOMPARE(cut->engines.size(), size_t(1));
        for (qsizetype length = 0; length < amd.size(); ++length)
            if (const auto part = parseDrmFdinfo(QByteArrayView(amd).first(length)))
                for (const auto& engine : part->engines)
                    QVERIFY(engine.second == 1917144755567u || engine.second == 1093580070u);
        // Not a DRM client's file, and nonsense.
        QVERIFY(!parseDrmFdinfo("pos:\t0\nflags:\t02\nmnt_id:\t41\n"));
        QVERIFY(!parseDrmFdinfo("drm-driver:\tamdgpu\ndrm-engine-gfx:\t5 ns\n")); // no client id
        QVERIFY(!parseDrmFdinfo("drm-client-id:\tten\n"));
        QVERIFY(!parseDrmFdinfo("drm-client-id:\t10")); // cut before the newline
        QVERIFY(!parseDrmFdinfo(""));
        const auto odd = parseDrmFdinfo("drm-client-id:\t3\ndrm-engine-gfx:\t5 ms\ndrm-engine-x:\t-4 ns\ndrm-engine-:\t\n"
                                        "drm-total-vram:\t7 parsecs\ndrm-total-gtt:\t99999999999999999999 KiB\n"
                                        "drm-total-cpu:\t18014398509481984 GiB\ndrm-total\n:\n");
        QVERIFY(odd.has_value());
        QVERIFY(odd->engines.empty());
        QCOMPARE(odd->memory, 0u);
    }

    void samplerCountsDrmClientsOnce()
    {
        Sampler sampler(FIXTURES "/proc-a", FIXTURES "/sys");
        SampleOptions options;
        options.gpu = true;
        const Sample first = sampler.sample(1'000'000'000, options);
        QVERIFY(!find(first, 200)->gpu); // one look at the engines is not a rate
        QCOMPARE(*find(first, 400)->npu, quint64(64) << 20); // memory needs no second look
        QCOMPARE(first.drm.size(), size_t(2));
        for (const DrmDevice& device : first.drm)
            QVERIFY(!device.rates && device.engines.empty());

        sampler.setRoot(FIXTURES "/proc-b");
        const Sample second = sampler.sample(3'000'000'000, options);
        // Client 10 worked 0.5 s on gfx and 0.2 s on compute in 2 s; client
        // 11 worked 0.1 s on gfx. Kitty has client 10 on two fds and
        // shares it with 300: it counts once, for whichever is read first.
        const double kitty = *find(second, 200)->gpu, child = *find(second, 300)->gpu;
        QCOMPARE(kitty + child, 30.0);
        QVERIFY((kitty == 25.0 && child == 5.0) || (kitty == 0.0 && child == 30.0));
        // An NPU client is not GPU work. Nor is the client on the GPU that
        // sleeps, whose file claims a full second: it was not opened.
        QCOMPARE(*find(second, 400)->gpu, 0.0);
        QCOMPARE(*find(second, 200)->npu, 0u);
        QVERIFY(!find(second, 1)->gpu); // its fds cannot be listed: blank
        QVERIFY(!find(second, 1)->npu);

        QCOMPARE(second.drm.size(), size_t(2));
        for (const DrmDevice& device : second.drm) {
            QVERIFY(device.rates);
            if (device.accel) {
                QCOMPARE(device.pdev, QByteArray("0000:63:00.1"));
                QCOMPARE(device.memory, quint64(64) << 20);
                QVERIFY(device.engines.empty());
                continue;
            }
            QCOMPARE(device.pdev, QByteArray("0000:62:00.0"));
            QCOMPARE(device.memory, quint64(3072) << 10); // client 10 once; 11 holds nothing
            QCOMPARE(device.engines.size(), size_t(2));
            for (const auto& [name, percent] : device.engines)
                QCOMPARE(percent, name == "gfx" ? 30.0 : 10.0);
        }

        // The same counters again: nothing worked.
        const Sample third = sampler.sample(4'000'000'000, options);
        QCOMPARE(*find(third, 200)->gpu + *find(third, 300)->gpu, 0.0);
        // The column is hidden: no fd is looked at, and the next look is a first one.
        options.gpu = false;
        const Sample off = sampler.sample(5'000'000'000, options);
        QVERIFY(!find(off, 200)->gpu && !find(off, 400)->npu && off.drm.empty());
        options.gpu = true;
        QVERIFY(!find(sampler.sample(6'000'000'000, options), 200)->gpu);
    }

    // A GPU sleeps, is not read, and wakes. What its clients did before
    // it slept is not the work of the sample that finds it awake.
    void aWakingGpuDidNotJustWorkAnHour()
    {
        QTemporaryDir dir;
        const QString proc = dir.filePath("proc"), status = dir.filePath("sys/class/drm/renderD200/device/power/runtime_status");
        QVERIFY(QDir().mkpath(proc + "/200/fdinfo") && QDir().mkpath(proc + "/200/fd"));
        QVERIFY(QDir().mkpath(QFileInfo(status).path()));
        for (const char* file : {"stat", "meminfo", "200/stat", "200/statm"})
            QVERIFY(QFile::copy(QStringLiteral(FIXTURES "/proc-a/") + file, proc + '/' + file));
        QVERIFY(QFile::link(QStringLiteral("/dev/dri/renderD200"), proc + "/200/fd/3"));
        auto write = [](const QString& path, const QByteArray& text) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(text) == text.size();
        };
        const QByteArray hour = "drm-client-id:\t5\ndrm-pdev:\t0000:01:00.0\ndrm-engine-gfx:\t3600000000000 ns\n";
        QVERIFY(write(proc + "/200/fdinfo/3", hour));
        QVERIFY(write(status, "active\n"));

        Sampler sampler(proc.toUtf8(), dir.filePath("sys").toUtf8());
        SampleOptions options;
        options.gpu = true;
        sampler.sample(1'000'000'000, options);
        QCOMPARE(*find(sampler.sample(2'000'000'000, options), 200)->gpu, 0.0);
        QVERIFY(write(status, "suspended\n"));
        for (const qint64 second : {3, 4})
            QVERIFY(sampler.sample(second * 1'000'000'000, options).drm.empty());
        QVERIFY(write(status, "active\n"));
        const Sample woke = sampler.sample(5'000'000'000, options);
        QCOMPARE(*find(woke, 200)->gpu, 0.0);
        QCOMPARE(woke.drm.size(), size_t(1));
        QVERIFY(!woke.drm[0].rates && woke.drm[0].engines.empty());
        // From the next sample on it is measured again.
        QVERIFY(write(proc + "/200/fdinfo/3", QByteArray(hour).replace("3600000000000", "3600500000000")));
        const Sample working = sampler.sample(6'000'000'000, options);
        QCOMPARE(*find(working, 200)->gpu, 50.0);
        QCOMPARE(working.drm[0].engines[0].second, 50.0);
    }

    void gpusAndNpus()
    {
        QFile ids(FIXTURES "/pci.ids");
        QVERIFY(ids.open(QIODevice::ReadOnly));
        const QByteArray text = ids.readAll();
        QCOMPARE(parsePciName(text, 0x1002, 0x150e), QStringLiteral("Radeon Made Up 880M"));
        QCOMPARE(parsePciName(text, 0x1002, 0x150d), QStringLiteral("Something Else"));
        QCOMPARE(parsePciName(text, 0x1002, 0x0001), QString()); // a subsystem line is not a device
        QCOMPARE(parsePciName(text, 0x1002, 0xffff), QString());
        QCOMPARE(parsePciName(text, 0x1004, 0x150e), QString());
        QCOMPARE(parsePciName(text.first(text.indexOf("150e  Strix") + 14), 0x1002, 0x150e), QString()); // cut mid-line
        QCOMPARE(parsePciName("", 1, 1), QString());

        SystemSampler sampler(FIXTURES "/proc-a", FIXTURES "/sys", FIXTURES "/pci.ids");
        QVERIFY(sampler.sample(1'000'000'000, false).gpus.empty()); // /sys is for the Performance tab
        Performance now = sampler.sample(2'000'000'000, true);
        QCOMPARE(now.gpus.size(), size_t(2)); // card0 and card1; card1-DP-1 is a connector
        const GpuState& asleep = now.gpus[0];
        QCOMPARE(asleep.name, QStringLiteral("0000:01:00.0"));
        QVERIFY(asleep.sleeping);
        // The files are there and say 99. They were not read.
        QVERIFY(!asleep.busy && !asleep.temperature && !asleep.vramUsed && !asleep.watts);
        const GpuState& gpu = now.gpus[1];
        QCOMPARE(gpu.name, QStringLiteral("0000:62:00.0"));
        QCOMPARE(gpu.model, QStringLiteral("Radeon Made Up 880M"));
        QCOMPARE(gpu.driver, QStringLiteral("amdgpu"));
        QVERIFY(!gpu.sleeping);
        QCOMPARE(*gpu.busy, 14.0);
        QCOMPARE(*gpu.vramUsed, quint64(1) << 30);
        QCOMPARE(*gpu.vramTotal, quint64(4) << 30);
        QCOMPARE(*gpu.sharedUsed, quint64(256) << 20);
        QCOMPARE(*gpu.temperature, 43.0);
        QCOMPARE(*gpu.watts, 7.5);
        QCOMPARE(*gpu.mhz, 1240.0);
        QCOMPARE(now.npus.size(), size_t(1));
        QCOMPARE(now.npus[0].model, QStringLiteral("NPU Made Up"));
        QVERIFY(now.npus[0].sleeping);
        QVERIFY(!now.npus[0].memory);
        // The awake GPU's metrics say 42% for the NPU. Asleep, it does nothing.
        QCOMPARE(*now.npus[0].usage, 0.0);
        QVERIFY(!now.npus[0].watts && !now.npus[0].mhz);

        // What the clients did, joined on by address.
        DrmDevice onGpu{"0000:62:00.0", false, true, {{"gfx", 30.0}, {"compute", 250.0}}, 0};
        DrmDevice onNpu{"0000:63:00.1", true, true, {}, quint64(64) << 20};
        DrmDevice onSleeper{"0000:01:00.0", false, true, {{"gfx", 0.0}}, 0};
        DrmDevice elsewhere{"0000:99:00.0", false, true, {{"gfx", 50.0}}, 0};
        attachDrm(now.gpus, now.npus, {onGpu, onNpu, onSleeper, elsewhere});
        QCOMPARE(now.gpus[1].engines.size(), size_t(2));
        QCOMPARE(now.gpus[1].engines[1].second, 100.0); // never above 100
        QCOMPARE(*now.gpus[1].busy, 100.0); // the busiest engine, not the driver's 14
        QVERIFY(!now.gpus[0].busy); // asleep is not 0% busy
        QCOMPARE(*now.npus[0].memory, quint64(64) << 20);
        QCOMPARE(*now.npus[0].usage, 0.0); // this driver counts no engine time: the SMU's figure stands
        // The driver's figure stands when it is the higher one.
        std::vector<GpuState> busy(1);
        busy[0].name = QStringLiteral("0000:62:00.0");
        busy[0].busy = 60.0;
        std::vector<NpuState> unused;
        attachDrm(busy, unused, {DrmDevice{"0000:62:00.0", false, true, {{"gfx", 30.0}}, 0}});
        QCOMPARE(*busy[0].busy, 60.0);
        // A driver with no busy file: the busiest engine stands in. On the
        // first look there are no rates, and so nothing.
        std::vector<GpuState> plain(1);
        plain[0].name = QStringLiteral("0000:62:00.0");
        std::vector<NpuState> none;
        onGpu.rates = false;
        attachDrm(plain, none, {onGpu});
        QVERIFY(!plain[0].busy && plain[0].engines.empty());
        onGpu.rates = true;
        attachDrm(plain, none, {onGpu});
        QCOMPARE(*plain[0].busy, 100.0);

        SystemSampler nothing("/nonexistent", "/nonexistent", "/nonexistent");
        QVERIFY(nothing.sample(1, true).gpus.empty() && nothing.sample(2, true).npus.empty());
    }

    void npuUsageComesFromTheGpusMetrics()
    {
        QFile file(FIXTURES "/sys/devices/pci0000:00/0000:62:00.0/gpu_metrics");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray metrics = file.readAll();
        const auto parsed = parseGpuMetrics(metrics);
        QVERIFY(parsed);
        QCOMPARE(parsed->npuBusy, 42.0); // the busiest column
        QCOMPARE(parsed->npuWatts, 1.25);
        QCOMPARE(parsed->npuMhz, 1500.0);
        QByteArray other = metrics;
        other[2] = 2; // the layout of another format is another layout
        QVERIFY(!parseGpuMetrics(other));
        other = metrics;
        other[3] = 1;
        QVERIFY(!parseGpuMetrics(other));
        other = metrics;
        other[0] = 100; // says it is shorter than the struct
        other[1] = 0;
        QVERIFY(!parseGpuMetrics(other));
        QVERIFY(!parseGpuMetrics(metrics.first(263)));
        QVERIFY(!parseGpuMetrics(metrics.first(3)));
        QVERIFY(!parseGpuMetrics(""));
        other = metrics;
        other[46] = char(200); // 200 in a percent
        QCOMPARE(parseGpuMetrics(other)->npuBusy, 100.0);

        // A machine whose NPU is awake: a GPU and an NPU, each behind a link
        // as in /sys.
        QTemporaryDir dir;
        const QByteArray sys = dir.path().toUtf8();
        auto write = [&](const QByteArray& path, const QByteArray& text) {
            QFile out(QString::fromUtf8(sys + path));
            return QDir().mkpath(QFileInfo(out).path()) && out.open(QIODevice::WriteOnly) && out.write(text) == text.size();
        };
        auto device = [&](const QByteArray& entry, const QByteArray& address, const QByteArray& driver) {
            return QDir().mkpath(QString::fromUtf8(sys + "/class/" + entry)) && QDir().mkpath(QString::fromUtf8(sys + "/drivers/" + driver))
                && QFile::link(QString::fromUtf8(sys + "/devices/" + address), QString::fromUtf8(sys + "/class/" + entry + "/device"))
                && QFile::link(QString::fromUtf8(sys + "/drivers/" + driver), QString::fromUtf8(sys + "/devices/" + address + "/driver"));
        };
        QVERIFY(write("/devices/0000:62:00.0/gpu_metrics", metrics));
        QVERIFY(write("/devices/0000:62:00.0/power/runtime_status", "active\n"));
        QVERIFY(write("/devices/0000:63:00.1/power/runtime_status", "active\n"));
        QVERIFY(device("drm/card1", "0000:62:00.0", "amdgpu"));
        QVERIFY(device("accel/accel0", "0000:63:00.1", "amdxdna"));
        DrmProbe probe(sys, "/nonexistent");
        auto npu = [&] {
            std::vector<GpuState> gpus;
            std::vector<NpuState> npus;
            probe.sample(gpus, npus);
            return npus.size() == 1 ? npus[0] : NpuState{};
        };
        QCOMPARE(*npu().usage, 42.0);
        QCOMPARE(*npu().watts, 1.25);
        QCOMPARE(*npu().mhz, 1500.0);
        QVERIFY(write("/devices/0000:63:00.1/power/runtime_status", "suspended\n"));
        QCOMPARE(*npu().usage, 0.0);
        QVERIFY(!npu().watts);
        // A sleeping GPU is asked nothing, so nothing is known of the NPU.
        QVERIFY(write("/devices/0000:62:00.0/power/runtime_status", "suspended\n"));
        QVERIFY(!npu().usage);
        // Another driver's NPU is not what an AMD SMU measures.
        QVERIFY(write("/devices/0000:62:00.0/power/runtime_status", "active\n"));
        QVERIFY(QFile::remove(QString::fromUtf8(sys + "/devices/0000:63:00.1/driver")));
        QVERIFY(QFile::link(QString::fromUtf8(sys + "/drivers/amdgpu"), QString::fromUtf8(sys + "/devices/0000:63:00.1/driver")));
        probe.setRoot(sys);
        QVERIFY(!npu().usage);
    }
};

QTEST_GUILESS_MAIN(TestDevices)
#include "test_devices.moc"
