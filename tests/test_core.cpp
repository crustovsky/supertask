#include "core/desktop.h"
#include "core/grouping.h"
#include "core/drm.h"
#include "core/gpu.h"
#include "core/hyprland.h"
#include "core/netdiag.h"
#include "core/procfs.h"
#include "core/sampler.h"
#include "core/services.h"
#include "core/signal.h"
#include "core/snapshot.h"
#include "core/history.h"
#include "core/system.h"
#include "core/systemdunit.h"
#include "core/wire.h"

#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>

#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sock_diag.h>
#include <linux/tcp.h>
#include <unistd.h>

using namespace core;

namespace {

const char statLine[] = "4242 (Web Content (x)) S 100 4242 4242 0 -1 4194304 1 2 3 4 60 55 0 0 20 -5 9 0 2000 "
                        "1000000 3500 18446744073709551615 0 0 0 0 0 0 0 0 0 0 0 0 17 3 0 0 0 0 0\n";

Process process(int pid, int ppid, uint uid, const QByteArray& cgroup, quint64 start = 0)
{
    Process p;
    p.pid = pid;
    p.ppid = ppid;
    p.uid = uid;
    p.cgroup = cgroup;
    p.startTime = start ? start : quint64(pid);
    p.name = QStringLiteral("p%1").arg(pid);
    return p;
}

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

const QByteArray user = "/user.slice/user-1000.slice/user@1000.service";

} // namespace

class TestCore : public QObject {
    Q_OBJECT
private slots:
    void statLineIsParsed()
    {
        const auto s = parseStat(statLine);
        QVERIFY(s);
        QCOMPARE(s->pid, 4242);
        QCOMPARE(s->comm, QByteArray("Web Content (x)"));
        QCOMPARE(s->state, 'S');
        QCOMPARE(s->ppid, 100);
        QCOMPARE(s->utime, 60u);
        QCOMPARE(s->stime, 55u);
        QCOMPARE(s->priority, 20);
        QCOMPARE(s->nice, -5);
        QCOMPARE(s->startTime, 2000u);
        QVERIFY(!s->kernelThread());
        QVERIFY(parseStat("2 (kthreadd) S 0 0 0 0 -1 2129984 0 0 0 0 0 5 0 0 20 0 1 0 2 0 0\n")->kernelThread());
    }

    void statLineCutShortIsRefused()
    {
        const QByteArray whole(statLine);
        // Cut anywhere up to and inside the start time: never a value.
        const qsizetype startTimeEnd = whole.indexOf(" 2000 ") + 5;
        for (qsizetype length = 0; length < startTimeEnd; ++length)
            QVERIFY2(!parseStat(QByteArrayView(whole).first(length)), qPrintable(QString::number(length)));
        QVERIFY(!parseStat(""));
        QVERIFY(!parseStat("garbage"));
        QVERIFY(!parseStat("12 (a) S x 1 1 0 -1 0 0 0 0 0 1 1 0 0 20 0 1 0 5 0 0\n"));
        QVERIFY(!parseStat(") 12 ( S 1 1 1 0 -1 0 0 0 0 0 1 1 0 0 20 0 1 0 5 0 0\n"));
    }

    void statmIsParsed()
    {
        const auto m = parseStatm("250000 3500 1000 100 0 5000 0\n");
        QVERIFY(m);
        QCOMPARE(m->resident, 3500u);
        QCOMPARE(m->shared, 1000u);
        QVERIFY(!parseStatm(""));
        QVERIFY(!parseStatm("250000 3500 10")); // shared may be cut
        QVERIFY(!parseStatm("250000 x 1000 100 0 5000 0\n"));
        QVERIFY(!parseStatm("250000 10 1000 100 0 5000 0\n")); // more shared than resident
    }

    void ioIsParsed()
    {
        const QByteArray text = "rchar: 1\nwchar: 2\nsyscr: 3\nsyscw: 4\nread_bytes: 1501000\nwrite_bytes: 502000\n"
                                "cancelled_write_bytes: 77\n";
        const auto io = parseIo(text);
        QVERIFY(io);
        QCOMPARE(io->readBytes, 1501000u);
        QCOMPARE(io->writeBytes, 502000u); // not the cancelled ones
        QVERIFY(!parseIo(text.first(text.indexOf("write_bytes: 502") + 16))); // cut inside the number
        QVERIFY(!parseIo("read_bytes: many\nwrite_bytes: 1\n"));
        QVERIFY(!parseIo(""));
    }

    void cpuTotalIsParsed()
    {
        const auto t = parseCpuTotal("cpu  300 0 200 1300 200 0 0 0 50 60\ncpu0 1 2 3 4\n");
        QVERIFY(t);
        QCOMPARE(t->total, 2000u); // guest time is inside user already
        QCOMPARE(t->idle, 1500u);  // idle and iowait
        QVERIFY(!parseCpuTotal("cpu  300 0 200 13")); // no newline: maybe cut
        QVERIFY(!parseCpuTotal("cpu  300 0\n"));
        QVERIFY(!parseCpuTotal("cpu0 1 2 3 4 5\n"));
        QVERIFY(!parseCpuTotal("cpu  1 2 x 4\n"));
    }

    void memInfoIsParsed()
    {
        const auto m = parseMemInfo("MemTotal:       16000000 kB\nMemFree: 5 kB\nMemAvailable:   10000000 kB\n");
        QVERIFY(m);
        QCOMPARE(m->total, 16000000ull * 1024);
        QCOMPARE(m->available, 10000000ull * 1024);
        QVERIFY(!parseMemInfo("MemTotal:       16000000 kB\nMemFree: 5 kB\nMemAvailable:   100"));
        QVERIFY(!parseMemInfo("MemTotal: 1 kB\nMemAvailable: 2 kB\n"));
        QVERIFY(!parseMemInfo(""));
    }

    void cgroupAndCmdLine()
    {
        QCOMPARE(parseCgroup("0::/user.slice/a.scope\n"), QByteArray("/user.slice/a.scope"));
        QCOMPARE(parseCgroup("1:name=systemd:/x\n0::/y\n"), QByteArray("/y"));
        QCOMPARE(parseCgroup("0::/cut"), QByteArray());
        QCOMPARE(parseCgroup(""), QByteArray());

        const CmdLine c = parseCmdLine(QByteArrayView("/usr/bin/kitty\0--single-instance\0", 33));
        QCOMPARE(c.text, QStringLiteral("/usr/bin/kitty --single-instance"));
        QCOMPARE(c.program, QStringLiteral("kitty"));
        QCOMPARE(parseCmdLine("").text, QString());
        QCOMPARE(parseCmdLine("bash").program, QStringLiteral("bash"));
    }

    void units()
    {
        const QByteArray scope = user + "/app.slice/app-graphical.slice/app-Hyprland-kitty-abc123.scope";
        QCOMPARE(unitOf(scope), QByteArray("app-Hyprland-kitty-abc123.scope"));
        QVERIFY(inAppSlice(scope));
        QVERIFY(isAppUnit(scope));
        QCOMPARE(appIdOf(scope), QStringLiteral("kitty"));
        QCOMPARE(appIdOf(user + "/app.slice/app-arch\\x2dupdate\\x2dtray@autostart.service"),
                 QStringLiteral("arch-update-tray"));
        QCOMPARE(appIdOf(user + "/app.slice/app-org.kde.dolphin@12ab.service"), QStringLiteral("org.kde.dolphin"));
        QCOMPARE(appIdOf(user + "/app.slice/app-firefox.service"), QStringLiteral("firefox"));

        const QByteArray plain = user + "/app.slice/syncthing.service";
        QVERIFY(inAppSlice(plain));
        QVERIFY(!isAppUnit(plain));
        QCOMPARE(appIdOf(plain), QString());
        QVERIFY(!inAppSlice(user + "/session.slice/pipewire.service"));
        QVERIFY(!inAppSlice(user + "/app.slice"));
        QVERIFY(isManager(user + "/init.scope"));
        QVERIFY(isManager("/init.scope"));
        QVERIFY(!isManager(scope));
        QCOMPARE(unitLabel("app-arch\\x2dupdate\\x2dtray@autostart"), QStringLiteral("app-arch-update-tray@autostart"));
        QCOMPARE(unitLabel("plain\\x"), QStringLiteral("plain\\x")); // a cut escape is left as it is
        QCOMPARE(unitOf("/"), QByteArray());
        QCOMPARE(unitOf(""), QByteArray());
    }

    void services()
    {
        std::vector<Service> loaded(3);
        loaded[0].name = QStringLiteral("sshd.service");
        loaded[0].active = QStringLiteral("active");
        loaded[1].name = QStringLiteral("getty@tty1.service");
        loaded[2].name = QStringLiteral("transient.service");
        const std::vector<UnitFile> files = {{QStringLiteral("sshd.service"), QStringLiteral("enabled")},
                                             {QStringLiteral("getty@.service"), QStringLiteral("static")},
                                             {QStringLiteral("cups.service"), QStringLiteral("disabled")},
                                             {QStringLiteral("odd.socket"), QStringLiteral("enabled")}};
        const auto merged = mergeUnits(loaded, files, true);
        QCOMPARE(merged.size(), size_t(4)); // the three, and cups; no template, no socket
        QCOMPARE(merged[0].enabled, QStringLiteral("enabled"));
        QCOMPARE(merged[1].enabled, QStringLiteral("static")); // from its template
        QCOMPARE(merged[2].enabled, QString());                // no file says
        QCOMPARE(merged[3].name, QStringLiteral("cups.service"));
        QCOMPARE(merged[3].active, QStringLiteral("inactive"));
        QVERIFY(merged[3].user);
        QVERIFY(mergeUnits({}, {}, false).empty());

        QCOMPARE(serviceOf("/system.slice/sshd.service")->name, QStringLiteral("sshd.service"));
        QVERIFY(!serviceOf("/system.slice/sshd.service")->user);
        QVERIFY(serviceOf(user + "/session.slice/pipewire.service")->user);
        QVERIFY(!serviceOf("/user.slice/user-1000.slice/user@1000.service")->user); // the manager is a system unit
        QVERIFY(!serviceOf(user + "/app.slice/app-x-kitty-1.scope"));
        QVERIFY(!serviceOf("/"));
        QVERIFY(!serviceOf(""));
    }

    void hyprlandClients()
    {
        const auto windows = parseClients(R"([
            {"address":"0x1","mapped":true,"class":"kitty","title":"a","pid":200,"xwayland":false},
            {"address":"0x2","mapped":false,"class":"ghost","pid":7},
            {"address":"0x3","mapped":true,"class":"nopid","pid":-1},
            {"address":"0x4","class":"firefox","pid":300}])");
        QVERIFY(windows);
        QCOMPARE(windows->size(), size_t(2));
        QCOMPARE(windows->at(0).pid, 200);
        QCOMPARE(windows->at(0).windowClass, QStringLiteral("kitty"));
        QCOMPARE(windows->at(1).pid, 300);
        QVERIFY(parseClients("[]"));
        QVERIFY(!parseClients(""));
        QVERIFY(!parseClients("unknown request"));
        QVERIFY(!parseClients("[{\"pid\":200,\"class\":\"ki"));
        QVERIFY(!queryWindows("/nonexistent/socket").known);
        QVERIFY(!queryWindows("").known);
    }

    void desktopEntries()
    {
        const auto entry = parseDesktopEntry("# comment\n[Desktop Entry]\nType=Application\nName=Firefox\n"
                                             "Name[pl]=Lis\nIcon=firefox\nExec=/usr/lib/firefox/firefox %u\n"
                                             "StartupWMClass=Navigator\n\n[Desktop Action new]\nName=New Window\n");
        QVERIFY(entry);
        QCOMPARE(entry->name, QStringLiteral("Firefox"));
        QCOMPARE(entry->icon, QStringLiteral("firefox"));
        QCOMPARE(entry->wmClass, QStringLiteral("Navigator"));
        QCOMPARE(entry->program, QStringLiteral("firefox"));
        QVERIFY(!parseDesktopEntry("[Desktop Entry]\nType=Link\nName=Somewhere\n"));
        QVERIFY(!parseDesktopEntry("[Desktop Entry]\nType=Application\n"));
        QVERIFY(!parseDesktopEntry("Name=Loose\nType=Application\n"));
        QVERIFY(!parseDesktopEntry(""));
        QVERIFY(!parseDesktopEntry("[Desktop Entry]\nType=Applica"));

        QTemporaryDir home, system;
        auto write = [](const QString& path, const QByteArray& text) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        };
        write(system.filePath("org.kde.dolphin.desktop"), "[Desktop Entry]\nType=Application\nName=Dolphin\nExec=dolphin\n");
        write(system.filePath("kitty.desktop"), "[Desktop Entry]\nType=Application\nName=kitty\nIcon=kitty\nExec=kitty\n");
        write(home.filePath("kitty.desktop"), "[Desktop Entry]\nType=Application\nName=My Kitty\nExec=env kitty\n");
        write(system.filePath("wrapper.desktop"), "[Desktop Entry]\nType=Application\nName=Wrapped\nExec=kitty -e top\n");
        write(system.filePath("broken.desktop"), "\x01\x02 not an entry");
        const DesktopIndex index = DesktopIndex::load({home.path(), system.path(), QStringLiteral("/nonexistent")});
        QCOMPARE(index.find(QStringLiteral("kitty"))->name, QStringLiteral("My Kitty")); // the user's wins
        QCOMPARE(index.find(QStringLiteral("KITTY"))->name, QStringLiteral("My Kitty"));
        QCOMPARE(index.find(QStringLiteral("org.kde.dolphin"))->name, QStringLiteral("Dolphin"));
        QCOMPARE(index.find(QStringLiteral("dolphin"))->name, QStringLiteral("Dolphin"));
        QVERIFY(!index.find(QStringLiteral("nothing")));
        QVERIFY(!index.find(QString()));
    }

    void samplerTurnsTwoReadsIntoRates()
    {
        Sampler sampler(FIXTURES "/proc-a");
        SampleOptions options;
        const Sample first = sampler.sample(1'000'000'000, options);
        QCOMPARE(first.processes.size(), size_t(6)); // kthreadd is left out
        QVERIFY(!find(first, 2));
        QVERIFY(!first.system.cpu); // one read has no rates
        QCOMPARE(first.system.memory->total - first.system.memory->available, 4000000ull * 1024);
        const Process* kitty = find(first, 200);
        QVERIFY(kitty);
        QVERIFY(!kitty->cpu);
        QVERIFY(!kitty->disk);
        QCOMPARE(*kitty->memory, 2000ull * quint64(sysconf(_SC_PAGESIZE)));
        QCOMPARE(kitty->cmdline, QStringLiteral("/usr/bin/kitty --single-instance"));
        QCOMPARE(kitty->uid, uint(getuid()));
        QCOMPARE(find(first, 300)->name, QStringLiteral("Web Content (x)"));
        // 15 bytes of name that are the head of the program's name.
        QCOMPARE(find(first, 400)->name, QStringLiteral("xdg-desktop-portal-hyprland"));

        sampler.setRoot(FIXTURES "/proc-b");
        const Sample second = sampler.sample(3'000'000'000, options); // two seconds later
        QCOMPARE(*second.system.cpu, 30.0);
        kitty = find(second, 200);
        QCOMPARE(*kitty->cpu, 10.0);         // 100 of the machine's 1000 ticks
        QCOMPARE(*kitty->disk, 1'000'000.0); // 2,000,000 bytes in two seconds
        QCOMPARE(*kitty->memory, 2500ull * quint64(sysconf(_SC_PAGESIZE)));
        QCOMPARE(*find(second, 1)->cpu, 0.0);
        QVERIFY(!find(second, 1)->disk); // no io file: blank, not 0
        // PID 201 is another process now: no rate across the two.
        QCOMPARE(find(second, 201)->name, QStringLiteral("sleep"));
        QVERIFY(!find(second, 201)->cpu);
        QVERIFY(!find(second, 500)->cpu);
        QVERIFY(!find(second, 600)); // vanished mid-read

        // Without the disk column the file is not read, and turning the
        // column back on starts from a blank.
        options.disk = false;
        QVERIFY(!find(sampler.sample(4'000'000'000, options), 200)->disk);
        options.disk = true;
        QVERIFY(!find(sampler.sample(5'000'000'000, options), 200)->disk);
        QCOMPARE(*find(sampler.sample(6'000'000'000, options), 200)->disk, 0.0);

        options.kernelThreads = true;
        const Sample all = sampler.sample(7'000'000'000, options);
        QVERIFY(find(all, 2)->kernelThread);
        QVERIFY(!find(all, 2)->memory);

        QVERIFY(Sampler("/nonexistent").sample(1, options).processes.empty());
    }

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

        // The kernel itself: this test's own connection must be in the dump.
        const auto live = querySockets();
        QVERIFY(live.has_value());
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
        QVERIFY(!now.npus[0].usage); // this driver counts no engine time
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

    void placing()
    {
        const QByteArray kittyScope = user + "/app.slice/app-graphical.slice/app-Hyprland-kitty-1.scope";
        const std::vector<Process> ps = {
            process(1, 0, 0, "/init.scope"),                         // 0
            process(100, 1, 1000, user + "/init.scope"),             // 1 systemd --user
            process(200, 100, 1000, kittyScope),                     // 2 kitty, has a window
            process(201, 200, 1000, kittyScope),                     // 3 bash
            process(202, 201, 1000, kittyScope),                     // 4 a GUI app started in the terminal
            process(203, 202, 1000, kittyScope),                     // 5 its child
            process(204, 100, 1000, kittyScope),                     // 6 reparented to systemd, same unit
            process(300, 100, 1000, user + "/session.slice/a.service"), // 7 background
            process(301, 300, 1000, user + "/session.slice/a.service"), // 8 its child
            process(400, 1, 0, "/system.slice/sshd.service"),        // 9 system
            process(401, 400, 0, "/system.slice/sshd.service"),      // 10
            process(402, 401, 1000, "/user.slice/user-1000.slice/session-2.scope"), // 11 the user's shell under sshd
            process(500, 100, 1000, user + "/app.slice/app-Hyprland-sunsetr-9.scope"), // 12 app unit, no window
        };
        Windows windows;
        windows.known = true;
        windows.list = {{200, QStringLiteral("kitty")}, {202, QStringLiteral("gimp")}, {200, QStringLiteral("kitty")},
                        {99999, QStringLiteral("gone")}};
        const auto placed = place(ps, windows, 1000);

        QCOMPARE(placed[2].group, Group::Apps);
        QVERIFY(placed[2].appRoot);
        QCOMPARE(placed[2].parent, -1);
        QCOMPARE(placed[2].windowClass, QStringLiteral("kitty"));
        QCOMPARE(placed[3].parent, 2);
        // The nearest ancestor with a window: its own app, not kitty's.
        QVERIFY(placed[4].appRoot);
        QCOMPARE(placed[4].parent, -1);
        QCOMPARE(placed[5].parent, 4);
        // No ancestor with a window, but the unit has one: the oldest.
        QCOMPARE(placed[6].group, Group::Apps);
        QCOMPARE(placed[6].parent, 2);
        QVERIFY(!placed[6].appRoot);

        QCOMPARE(placed[1].group, Group::Background);
        QCOMPARE(placed[7].group, Group::Background);
        QCOMPARE(placed[7].parent, -1); // not nested under the manager
        QCOMPARE(placed[8].parent, 7);
        QCOMPARE(placed[0].group, Group::System);
        QCOMPARE(placed[9].parent, -1); // not nested under PID 1
        QCOMPARE(placed[10].parent, 9);
        QCOMPARE(placed[11].group, Group::Background);
        QCOMPARE(placed[11].parent, -1); // its parent is in another group
        // An app unit without a window is not an app while windows are known.
        QCOMPARE(placed[12].group, Group::Background);

        // Without a window list, app units are the apps.
        const auto blind = place(ps, Windows(), 1000);
        QVERIFY(blind[2].appRoot);
        QCOMPARE(blind[4].parent, 3);
        QCOMPARE(blind[6].parent, 2);
        QVERIFY(blind[12].appRoot);
        QCOMPARE(blind[7].group, Group::Background);

        // Parents that point at each other must not hang the walk.
        const std::vector<Process> loop = {process(10, 11, 1000, "/"), process(11, 10, 1000, "/"), process(12, 12, 1000, "/")};
        QCOMPARE(place(loop, windows, 1000).size(), size_t(3));
        QVERIFY(place({}, windows, 1000).empty());
    }

    void snapshotNamesAndGuards()
    {
        Sample sample;
        sample.processes = {process(1, 0, 0, "/init.scope"), process(100, 1, 1000, user + "/init.scope"),
                            process(150, 100, 1000, user + "/session.slice/wm.service"),
                            process(200, 100, 1000, user + "/app.slice/app-x-kitty-1.scope"),
                            process(201, 200, 1000, user + "/app.slice/app-x-kitty-1.scope")};
        Windows windows;
        windows.known = true;
        windows.compositorPid = 150;
        windows.list = {{200, QStringLiteral("KittyClass")}};
        DesktopIndex index;
        index.add(QStringLiteral("kitty"), {QStringLiteral("Kitty Terminal"), QStringLiteral("kitty-icon"), {}, {}});

        const Snapshot bare = buildSnapshot(sample, windows, 1000, nullptr);
        QVERIFY(bare.rows[3].appName.isEmpty());
        const Snapshot named = buildSnapshot(sample, windows, 1000, &index);
        // The class is unknown; the unit's app id finds the entry.
        QCOMPARE(named.rows[3].appName, QStringLiteral("Kitty Terminal"));
        QCOMPARE(named.rows[3].icon, QStringLiteral("kitty-icon"));
        QVERIFY(named.rows[4].appName.isEmpty());
        QVERIFY(named.rows[0].guarded);
        QVERIFY(named.rows[1].guarded);
        QVERIFY(named.rows[2].guarded);
        QVERIFY(!named.rows[3].guarded);
    }

    void wireCarriesRequestsAndRefusesTheRest()
    {
        HelperRequest sample;
        sample.options.kernelThreads = true;
        sample.options.disk = false;
        const auto sampleBack = decodeRequest(encode(sample));
        QVERIFY(sampleBack);
        QCOMPARE(sampleBack->kind, HelperRequest::Sample);
        QVERIFY(sampleBack->options.kernelThreads);
        QVERIFY(!sampleBack->options.disk);

        HelperRequest kill;
        kill.kind = HelperRequest::Signal;
        kill.pid = 4242;
        kill.startTime = 123456789012ull;
        kill.value = SIGKILL;
        const auto killBack = decodeRequest(encode(kill));
        QVERIFY(killBack);
        QCOMPARE(killBack->pid, 4242);
        QCOMPARE(killBack->startTime, 123456789012ull);
        QCOMPARE(killBack->value, int(SIGKILL));

        // Every field is checked: no other signal, no PID that means a
        // group or everyone, no nice value out of range, no unknown kind.
        auto refused = [](HelperRequest request) { return !decodeRequest(encode(request)); };
        HelperRequest bad = kill;
        bad.value = SIGHUP;
        QVERIFY(refused(bad));
        bad.value = 0;
        QVERIFY(refused(bad));
        bad = kill;
        bad.pid = 0;
        QVERIFY(refused(bad));
        bad.pid = -1;
        QVERIFY(refused(bad));
        bad = kill;
        bad.kind = HelperRequest::Nice;
        bad.value = 20;
        QVERIFY(refused(bad));
        bad.value = -21;
        QVERIFY(refused(bad));
        bad.value = -20;
        QVERIFY(!refused(bad));
        bad.kind = HelperRequest::Kind(9);
        QVERIFY(refused(bad));

        const QByteArray good = encode(kill);
        QVERIFY(!decodeRequest(good + '\0'));     // a byte too many
        QVERIFY(!decodeRequest(good.chopped(1)));  // a byte too few
        QVERIFY(!decodeRequest(QByteArray()));
        QVERIFY(!decodeRequest(QByteArray(200, '\1')));
        for (int byte = 0; byte < 256; ++byte)    // no single byte is a request
            QVERIFY(!decodeRequest(QByteArray(1, char(byte))));

        Sampler sampler(FIXTURES "/proc-a", FIXTURES "/sys");
        SampleOptions everything;
        everything.gpu = true;
        sampler.sample(1'000'000'000, everything);
        sampler.setRoot(FIXTURES "/proc-b");
        const Sample original = sampler.sample(3'000'000'000, everything);
        const QByteArray wire = encode(original);
        const auto back = decodeSample(wire);
        QVERIFY(back);
        QCOMPARE(back->processes.size(), original.processes.size());
        QCOMPARE(*back->system.cpu, 30.0);
        QCOMPARE(back->system.memory->available, original.system.memory->available);
        const Process* kitty = find(*back, 200);
        QCOMPARE(*kitty->cpu, 10.0);
        QCOMPARE(*kitty->disk, 1'000'000.0);
        QCOMPARE(kitty->cmdline, QStringLiteral("/usr/bin/kitty --single-instance"));
        QCOMPARE(kitty->cgroup, find(original, 200)->cgroup);
        QVERIFY(!find(*back, 1)->disk); // a blank crosses the wire as a blank
        QVERIFY(!kitty->network);
        QCOMPARE(*kitty->gpu, *find(original, 200)->gpu);
        QCOMPARE(*find(*back, 400)->npu, quint64(64) << 20);
        QVERIFY(!find(*back, 1)->gpu);
        QCOMPARE(back->drm.size(), size_t(2));
        for (size_t i = 0; i < 2; ++i) {
            QCOMPARE(back->drm[i].pdev, original.drm[i].pdev);
            QCOMPARE(back->drm[i].accel, original.drm[i].accel);
            QCOMPARE(back->drm[i].rates, true);
            QCOMPARE(back->drm[i].memory, original.drm[i].memory);
            QVERIFY(back->drm[i].engines == original.drm[i].engines);
        }
        // Cut anywhere, it is not a sample; nor is a count nothing backs.
        for (qsizetype length = 0; length < wire.size(); length += 7)
            QVERIFY(!decodeSample(wire.first(length)));
        QVERIFY(!decodeSample(wire + 'x'));
        QVERIFY(!decodeSample(QByteArray::fromHex("0000ffffffff")));

        QCOMPARE(*decodeResult(encode(SignalResult::Denied)), SignalResult::Denied);
        QVERIFY(!decodeResult(QByteArray(1, 77)));
        QVERIFY(!decodeResult(QByteArray()));

        QByteArray stream = frame("one") + frame("") + frame("three").first(6);
        QByteArray payload;
        QCOMPARE(takeFrame(stream, payload, 64), Frame::Ready);
        QCOMPARE(payload, QByteArray("one"));
        QCOMPARE(takeFrame(stream, payload, 64), Frame::Ready);
        QCOMPARE(payload, QByteArray());
        QCOMPARE(takeFrame(stream, payload, 64), Frame::Incomplete);
        stream += "ree";
        QCOMPARE(takeFrame(stream, payload, 64), Frame::Ready);
        QCOMPARE(payload, QByteArray("three"));
        QVERIFY(stream.isEmpty());
        stream = QByteArray::fromHex("7fffffff");
        QCOMPARE(takeFrame(stream, payload, 64), Frame::TooLarge);
    }

    void niceIsSetOnTheProcessMeant()
    {
        QProcess child;
        child.start(QStringLiteral("sleep"), {QStringLiteral("60")});
        QVERIFY(child.waitForStarted());
        const int pid = int(child.processId());
        auto stat = [pid] {
            QFile file(QStringLiteral("/proc/%1/stat").arg(pid));
            return file.open(QIODevice::ReadOnly) ? parseStat(file.readAll()) : std::nullopt;
        };
        const quint64 start = stat()->startTime;
        QCOMPARE(setNice("/proc", pid, start + 1, 5), SignalResult::Reused);
        QCOMPARE(stat()->nice, 0);
        QCOMPARE(setNice("/proc", pid, start, 5), SignalResult::Sent);
        QCOMPARE(stat()->nice, 5);
        if (getuid() != 0) // raising it back is root's
            QCOMPARE(setNice("/proc", pid, start, -5), SignalResult::Denied);
        child.kill();
        QVERIFY(child.waitForFinished());
        QCOMPARE(setNice("/proc", pid, start, 5), SignalResult::Gone);
    }

    void signalsHitOnlyTheProcessMeant()
    {
        QProcess child;
        child.start(QStringLiteral("sleep"), {QStringLiteral("60")});
        QVERIFY(child.waitForStarted());
        const int pid = int(child.processId());
        QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
        QVERIFY(stat.open(QIODevice::ReadOnly));
        const quint64 start = parseStat(stat.readAll())->startTime;

        QCOMPARE(sendSignal("/proc", pid, start + 1, SIGTERM), SignalResult::Reused);
        QVERIFY(!child.waitForFinished(200)); // nothing was sent
        QCOMPARE(sendSignal("/proc", pid, start, SIGTERM), SignalResult::Sent);
        QVERIFY(child.waitForFinished(5000));
        QCOMPARE(sendSignal("/proc", pid, start, SIGTERM), SignalResult::Gone);
        QCOMPARE(sendSignal("/proc", 1, 0, 0), SignalResult::Reused);
        if (getuid() != 0) {
            QFile init(QStringLiteral("/proc/1/stat"));
            QVERIFY(init.open(QIODevice::ReadOnly));
            QCOMPARE(sendSignal("/proc", 1, parseStat(init.readAll())->startTime, SIGCONT), SignalResult::Denied);
        }
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
