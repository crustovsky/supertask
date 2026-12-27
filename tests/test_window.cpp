#include "app/config.h"
#include "app/graph.h"
#include "app/mainwindow.h"
#include "app/navrail.h"
#include "app/performancetab.h"
#include "app/servicestab.h"
#include "core/wire.h"

#include <QAbstractButton>
#include <QAbstractItemModelTester>
#include <QAction>
#include <QFile>
#include <QLabel>
#include <QMenu>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>

#include <csignal>

namespace {

QModelIndex findPid(const QAbstractItemModel* model, qint64 pid, const QModelIndex& parent = {})
{
    for (int row = 0; row < model->rowCount(parent); ++row) {
        const QModelIndex name = model->index(row, 0, parent);
        if (parent.isValid() && model->index(row, 1, parent).data().toLongLong() == pid)
            return name;
        const QModelIndex below = findPid(model, pid, name);
        if (below.isValid())
            return below;
    }
    return {};
}

} // namespace

class TestWindow : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QLocale::setDefault(QLocale::c()); // numbers are compared as text
        QFile::remove(Config::statePath()); // what an earlier run left open is not this run's start
    }
    void cleanup() { QFile::remove(Config::statePath()); }

    void performanceTabFollowsTheDevices()
    {
        QTemporaryDir dir;
        QSettings state(dir.filePath("state.ini"), QSettings::IniFormat);
        state.setValue("performance/device", "disk:nvme0n1");
        core::SystemSampler sampler(FIXTURES "/proc-a", FIXTURES "/sys", FIXTURES "/pci.ids");
        core::PerfHistory history;
        history.push(sampler.sample(1'000'000'000, true));

        PerformanceTab tab(&history, 1000, state); // one sample: no rates yet
        tab.resize(900, 600);
        tab.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tab));
        const auto cards = [&] { return tab.findChildren<QAbstractButton*>(Qt::FindChildrenRecursively).size(); };
        // CPU, memory, one drive, two interfaces, two GPUs, an NPU, the
        // temperatures, and the Cores toggle
        QCOMPARE(cards(), 10);
        QCOMPARE(tab.findChild<QLabel*>(QStringLiteral("title"))->text(), QStringLiteral("Disk (nvme0n1)"));

        sampler.setRoots(FIXTURES "/proc-b", FIXTURES "/sys");
        history.push(sampler.sample(3'000'000'000, true));
        tab.refresh();
        tab.grab(); // paints every graph once
        QString all;
        for (const QLabel* label : tab.findChildren<QLabel*>())
            all += label->text() + QLatin1Char('\n');
        QVERIFY2(all.contains(QStringLiteral("Test Drive 1TB")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("50.0%")), qPrintable(all)); // active time
        QVERIFY2(all.contains(QStringLiteral("39 °C")), qPrintable(all));

        // The drive is unplugged while it is the one on show.
        core::Performance without = history.latest;
        without.disks.clear();
        history.push(without);
        // The sample arrives while another tab shows: nothing refreshes
        // this one, and it is painted as it stands when the user returns.
        tab.grab();
        QCOMPARE(history.disks.size(), size_t(1));
        tab.refresh();
        QCOMPARE(history.disks.size(), size_t(0));
        tab.grab();
        QCOMPARE(cards(), 9);
        QCOMPARE(tab.findChild<QLabel*>(QStringLiteral("title"))->text(), QStringLiteral("CPU"));

        QSettings saved(dir.filePath("saved.ini"), QSettings::IniFormat);
        tab.saveState(saved);
        QCOMPARE(saved.value("performance/device").toString(), QStringLiteral("cpu"));
    }

    void performanceTabFitsANarrowWindow()
    {
        QTemporaryDir dir;
        QSettings state(dir.filePath("state.ini"), QSettings::IniFormat);
        core::SystemSampler sampler(FIXTURES "/proc-a", FIXTURES "/sys", FIXTURES "/pci.ids");
        core::PerfHistory history;
        history.push(sampler.sample(1'000'000'000, true));
        history.push(sampler.sample(2'000'000'000, true));
        PerformanceTab tab(&history, 1000, state);
        const QLabel* stats = nullptr;
        for (const QLabel* label : tab.findChildren<QLabel*>())
            if (label->text().startsWith(QLatin1String("<table")))
                stats = label;
        QVERIFY(stats);
        auto lines = [&] { return stats->text().count(QLatin1String("<tr>")); };

        // The model name and the figures do not set the width: what is
        // left of the minimum is the device list and the short captions.
        tab.resize(1200, 600);
        tab.grab();
        const int wide = lines();
        const int list = 250, margins = 24;
        QVERIFY2(tab.minimumSizeHint().width() < list + margins + stats->sizeHint().width(),
                 qPrintable(QString::number(tab.minimumSizeHint().width())));
        tab.resize(tab.minimumSizeHint().width(), 600);
        tab.grab();
        QVERIFY2(lines() > wide, qPrintable(stats->text()));
        QVERIFY2(stats->text().contains(QLatin1String("Up time")), qPrintable(stats->text()));
    }

    void configReadsTheFont()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("supertask.ini");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[font]\nfamily=\"Iosevka\"\nsize=9.5\n");
        file.close();
        const Config config = Config::load(path);
        QCOMPARE(config.fontFamily, QStringLiteral("Iosevka"));
        QCOMPARE(config.fontSize, 9.5);
        // Nothing asked: the platform's font stays.
        QCOMPARE(Config().fontSize, 0.0);
        QVERIFY(Config().fontFamily.isEmpty());

        QFile small(path);
        QVERIFY(small.open(QIODevice::WriteOnly | QIODevice::Truncate));
        small.write("[font]\nsize=1\n");
        small.close();
        QCOMPARE(Config::load(path).fontSize, 6.0); // still readable
    }

    void performanceTabShowsGpusAndTheNpu()
    {
        QTemporaryDir dir;
        core::SystemSampler sampler(FIXTURES "/proc-a", FIXTURES "/sys", FIXTURES "/pci.ids");
        core::PerfHistory history;
        auto labels = [](const PerformanceTab& tab) {
            QString all;
            for (const QLabel* label : tab.findChildren<QLabel*>())
                all += label->text() + QLatin1Char('\n');
            return all;
        };
        auto open = [&](const char* device) {
            QSettings state(dir.filePath("state.ini"), QSettings::IniFormat);
            state.setValue("performance/device", QLatin1String(device));
            auto tab = std::make_unique<PerformanceTab>(&history, 1000, state);
            tab->resize(900, 600);
            tab->grab();
            return tab;
        };

        // The tab opens on a sample taken for the Processes tab, which has
        // no GPU in it. The CPU shows, and the choice is kept.
        history.push(sampler.sample(1'000'000'000, false));
        auto early = open("gpu:0000:62:00.0");
        QCOMPARE(early->findChild<QLabel*>(QStringLiteral("title"))->text(), QStringLiteral("CPU"));
        QSettings kept(dir.filePath("kept.ini"), QSettings::IniFormat);
        early->saveState(kept);
        QCOMPARE(kept.value("performance/device").toString(), QStringLiteral("gpu:0000:62:00.0"));

        for (qint64 second = 2; second <= 4; ++second) {
            core::Performance now = sampler.sample(second * 1'000'000'000, true);
            core::attachDrm(now.gpus, now.npus,
                            {core::DrmDevice{"0000:62:00.0", false, true, {{"gfx", 30.0}, {"enc", 57.0}}, 0},
                             core::DrmDevice{"0000:63:00.1", true, true, {}, quint64(64) << 20}});
            history.push(now);
        }
        early->refresh();
        early->grab();
        QCOMPARE(early->findChild<QLabel*>(QStringLiteral("title"))->text(), QStringLiteral("GPU 1"));
        QString all = labels(*early);
        QVERIFY2(all.contains(QStringLiteral("Radeon Made Up 880M")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("57.0%")), qPrintable(all)); // the encoder, not the driver's 14
        QVERIFY2(all.contains(QStringLiteral("43 °C")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("7.5 W")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("1240 MHz")), qPrintable(all));
        QCOMPARE(history.gpus.at(QStringLiteral("0000:62:00.0")).engines.size(), size_t(2));
        QCOMPARE(history.gpus.at(QStringLiteral("0000:62:00.0")).engines.at(QStringLiteral("enc")).size(), 3);

        const auto asleep = open("gpu:0000:01:00.0");
        QCOMPARE(asleep->findChild<QLabel*>(QStringLiteral("title"))->text(), QStringLiteral("GPU 0"));
        all = labels(*asleep);
        QVERIFY2(all.contains(QStringLiteral("Sleeping")), qPrintable(all));
        QVERIFY2(!all.contains(QStringLiteral("99")), qPrintable(all)); // what its files would have said
        QCOMPARE(history.gpus.at(QStringLiteral("0000:01:00.0")).busy.size(), 0); // asleep is not a 0% point

        const auto npu = open("npu:0000:63:00.1");
        QCOMPARE(npu->findChild<QLabel*>(QStringLiteral("title"))->text(), QStringLiteral("NPU"));
        all = labels(*npu);
        QVERIFY2(all.contains(QStringLiteral("NPU Made Up")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("Sleeping")), qPrintable(all));
        // The SMU's figure makes it a utilisation graph; the memory is a figure below.
        QVERIFY2(all.contains(QStringLiteral("% utilisation")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("64.0 MB")), qPrintable(all));
        QCOMPARE(history.npus.at(QStringLiteral("0000:63:00.1")).usage.size(), 3);

        // Every sensor on one page, the hottest on the list at the left.
        const auto temps = open("temps");
        QCOMPARE(temps->findChild<QLabel*>(QStringLiteral("title"))->text(), QStringLiteral("Temperatures"));
        all = labels(*temps);
        QVERIFY2(all.contains(QStringLiteral("45 °C  CPU Tctl")), qPrintable(all)); // the hottest, on the list
        QVERIFY2(!all.contains(QStringLiteral("99")), qPrintable(all));  // the sleeping GPU's sensor
        QCOMPARE(history.temps.size(), size_t(6));
        QCOMPARE(history.temps.at(QStringLiteral("CPU Tctl")).size(), 3);

        // The menu lists every sensor. One switched off leaves the page and
        // the list, which then names the next hottest; the choice is saved
        // and comes back with the next start.
        auto* menu = temps->findChild<QMenu*>(QStringLiteral("sensors"));
        emit menu->aboutToShow();
        QCOMPARE(menu->actions().size(), 6);
        const auto action = [&](const QString& name) {
            const QList<QAction*> actions = menu->actions();
            return *std::ranges::find(actions, name, &QAction::text);
        };
        QVERIFY(action(QStringLiteral("CPU Tctl"))->isChecked());
        action(QStringLiteral("CPU Tctl"))->trigger();
        all = labels(*temps);
        QVERIFY2(!all.contains(QStringLiteral("CPU Tctl")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("44 °C  Wi-Fi")), qPrintable(all));
        {
            QSettings state(dir.filePath("state.ini"), QSettings::IniFormat);
            temps->saveState(state);
        }
        const auto again = open("temps");
        all = labels(*again);
        QVERIFY2(all.contains(QStringLiteral("44 °C  Wi-Fi")), qPrintable(all));
        menu = again->findChild<QMenu*>(QStringLiteral("sensors"));
        emit menu->aboutToShow();
        QVERIFY(!action(QStringLiteral("CPU Tctl"))->isChecked());
        // Every one of them off: the page says so, the entry stays.
        for (QAction* each : menu->actions())
            each->setChecked(false);
        all = labels(*again);
        QVERIFY2(all.contains(QStringLiteral("Every sensor is switched off")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("Temperatures")), qPrintable(all));
        action(QStringLiteral("CPU Tctl"))->setChecked(true);
        QVERIFY2(labels(*again).contains(QStringLiteral("45 °C  CPU Tctl")), qPrintable(labels(*again)));

        // The encoding process exits: its engine is idle from then on, not
        // stopped at 57%.
        core::Performance after = sampler.sample(4'500'000'000, true);
        core::attachDrm(after.gpus, after.npus, {core::DrmDevice{"0000:62:00.0", false, true, {{"gfx", 10.0}}, 0}});
        history.push(after);
        const core::History& enc = history.gpus.at(QStringLiteral("0000:62:00.0")).engines.at(QStringLiteral("enc"));
        QCOMPARE(enc.size(), 4);
        QCOMPARE(enc.at(3), 0.0);
        // A sample without engine rates says nothing about any engine.
        history.push(sampler.sample(4'700'000'000, true));
        QCOMPARE(enc.size(), 4);

        // A sample for another tab says nothing about the GPUs: their past stays.
        history.push(sampler.sample(5'000'000'000, false));
        QCOMPARE(history.gpus.size(), size_t(2));
        QCOMPARE(history.npus.at(QStringLiteral("0000:63:00.1")).memory.size(), 3);
    }

    void graphScalesToWhatItShows()
    {
        Graph graph(theme::GraphNetwork);
        core::History history;
        graph.setTop(0, 12500);
        graph.setSeries(&history);
        QCOMPARE(graph.top(), 20000.0); // the floor, rounded up to 1, 2 or 5
        history.push(130000);
        QCOMPARE(graph.top(), 200000.0);
        history.push(700000);
        QCOMPARE(graph.top(), 1000000.0);
        graph.setTop(100);
        QCOMPARE(graph.top(), 100.0);
        graph.resize(200, 100);
        graph.grab();
    }

    // From the button to the signal: the window against the real /proc and
    // a child process of the test's own.
    void endTaskEndsTheProcess()
    {
        QProcess child;
        child.start(QStringLiteral("sleep"), {QStringLiteral("600")});
        QVERIFY(child.waitForStarted());

        MainWindow window{Config()};
        window.show();
        auto* view = window.findChild<QTreeView*>();
        QVERIFY(view);
        QModelIndex row;
        QTRY_VERIFY_WITH_TIMEOUT((row = findPid(view->model(), child.processId())).isValid(), 5000);
        QCOMPARE(row.data().toString(), QStringLiteral("sleep"));

        QAction* endTask = nullptr;
        for (QAction* action : window.findChildren<QAction*>())
            if (action->text() == QLatin1String("End task"))
                endTask = action;
        QVERIFY(endTask);
        QVERIFY(!endTask->isEnabled()); // nothing is selected yet
        view->setCurrentIndex(row);
        QVERIFY(endTask->isEnabled());
        endTask->trigger();
        QVERIFY(child.waitForFinished(5000));
        QCOMPARE(child.exitStatus(), QProcess::CrashExit); // ended by the signal
        // The row leaves without the selection or the model being reset.
        QTRY_VERIFY_WITH_TIMEOUT(!findPid(view->model(), child.processId()).isValid(), 5000);

        // The Performance tab is built when opened and gets detail from then on.
        auto* nav = window.findChild<NavRail*>();
        QVERIFY(!window.findChild<PerformanceTab*>());
        QCOMPARE(nav->current(), 0);
        const auto buttons = nav->findChildren<QAbstractButton*>();
        QCOMPARE(buttons.size(), 4); // three pages and the admin switch
        QCOMPARE(buttons[1]->toolTip(), QStringLiteral("Performance")); // an icon has no text; the tooltip names it
        QTest::mouseClick(buttons[1], Qt::LeftButton);
        QCOMPARE(nav->current(), 1);
        QVERIFY(window.findChild<PerformanceTab*>());
        QVERIFY(window.findChild<PerformanceTab*>()->isVisible());
        QTest::qWait(600);
        window.grab();
        window.close();

        // The next start opens on the tab this one closed on, once the
        // first rows are in: Processes is still what is built first.
        MainWindow again{Config()};
        QCOMPARE(again.findChild<NavRail*>()->current(), 0);
        QVERIFY(!again.findChild<PerformanceTab*>());
        again.show();
        QTRY_COMPARE_WITH_TIMEOUT(again.findChild<NavRail*>()->current(), 1, 5000);
        QVERIFY(again.findChild<PerformanceTab*>()->isVisible());
    }

    void servicesRefreshInPlace()
    {
        auto service = [](const char* name, const char* active, const char* sub, const char* enabled, bool user, quint32 pid) {
            core::Service s;
            s.name = QLatin1String(name);
            s.active = QLatin1String(active);
            s.sub = QLatin1String(sub);
            s.enabled = QLatin1String(enabled);
            s.user = user;
            s.mainPid = pid;
            return s;
        };
        QTemporaryDir dir;
        QSettings state(dir.filePath("state.ini"), QSettings::IniFormat);
        ServicesTab tab(state);
        auto* model = tab.findChild<ServiceModel*>();
        QAbstractItemModelTester tester(model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy resets(model, &QAbstractItemModel::modelReset);
        QSignalSpy asked(&tab, &ServicesTab::actionRequested);
        QSignalSpy gone(&tab, &ServicesTab::goToProcess);
        auto action = [&](const char* text) -> QAction* {
            for (QAction* a : tab.findChildren<QAction*>())
                if (a->text() == QLatin1String(text))
                    return a;
            return nullptr;
        };

        tab.setServices({service("sshd.service", "active", "running", "enabled", false, 77),
                         service("cups.service", "inactive", "dead", "disabled", false, 0),
                         service("sshd.service", "active", "running", "static", true, 88)});
        QCOMPARE(model->rowCount(), 3);
        QVERIFY(!action("Stop")->isEnabled()); // nothing selected
        QVERIFY(tab.select(QStringLiteral("sshd.service"), true)); // the user's, not the system's of the same name
        auto* view = tab.findChild<QTreeView*>();
        const QPersistentModelIndex selected(view->currentIndex());
        QCOMPARE(QModelIndex(selected).siblingAtColumn(ServiceModel::Pid).data().toInt(), 88);
        QVERIFY(action("Stop")->isEnabled());
        QVERIFY(!action("Start")->isEnabled());
        QVERIFY(!action("Enable")->isEnabled()); // static: nothing to enable
        QVERIFY(!action("Disable")->isEnabled());
        action("Restart")->trigger();
        QCOMPARE(asked.last().at(0).toBool(), true);
        QCOMPARE(asked.last().at(1).toString(), QStringLiteral("sshd.service"));
        QCOMPARE(asked.last().at(2).toString(), QStringLiteral("restart"));
        action("Go to process")->trigger();
        QCOMPARE(gone.last().at(0).toInt(), 88);

        // One service goes, one comes, one stops: the selection holds.
        tab.setServices({service("new.service", "failed", "failed", "enabled", false, 0),
                         service("sshd.service", "inactive", "dead", "static", true, 0),
                         service("cups.service", "inactive", "dead", "disabled", false, 0)});
        QCOMPARE(model->rowCount(), 3);
        QVERIFY(selected.isValid());
        QCOMPARE(view->currentIndex(), QModelIndex(selected));
        QCOMPARE(QModelIndex(selected).siblingAtColumn(ServiceModel::State).data().toString(), QStringLiteral("dead"));
        QVERIFY(action("Start")->isEnabled());
        QVERIFY(!action("Go to process")->isEnabled());
        QVERIFY(tab.select(QStringLiteral("cups.service"), false));
        QVERIFY(action("Enable")->isEnabled());
        QVERIFY(!tab.select(QStringLiteral("nothing.service"), false));
        QCOMPARE(model->index(model->rowOf(QStringLiteral("new.service"), false), ServiceModel::State).data().toString(),
                 QStringLiteral("failed (failed)"));

        // Kinds are hidden by unticking them, the choice is kept, and a
        // service asked for by name is shown whatever the choice.
        QCOMPARE(view->model()->rowCount(), 3);
        action("Dead")->setChecked(false);
        QCOMPARE(view->model()->rowCount(), 1); // the failed one
        QVERIFY(!view->currentIndex().isValid()); // cups was selected, and is hidden
        QVERIFY(!action("Enable")->isEnabled());
        QCOMPARE(tab.findChild<QLabel*>(QStringLiteral("summary"))->text(), QStringLiteral("3 services  ·  1 listed  ·  0 running  ·  1 failed"));
        tab.saveState(state);
        {
            ServicesTab again(state);
            again.setServices({service("a.service", "inactive", "dead", "disabled", false, 0),
                               service("b.service", "active", "running", "enabled", true, 5)});
            QCOMPARE(again.findChild<QTreeView*>()->model()->rowCount(), 1);
        }
        action("Dead")->setChecked(true);
        action("User")->setChecked(false);
        action("Disabled")->setChecked(false);
        QCOMPARE(view->model()->rowCount(), 1); // new.service: system, enabled
        QVERIFY(tab.select(QStringLiteral("sshd.service"), true));
        QCOMPARE(view->model()->rowCount(), 3);
        QVERIFY(action("User")->isChecked());

        tab.setServices({});
        QCOMPARE(model->rowCount(), 0);
        QCOMPARE(resets.count(), 0);
    }

    // The helper as a stranger meets it: run as the user, no pkexec.
    void helperTakesItsRequestsAndNothingElse()
    {
        auto start = [](QProcess& helper) {
            helper.start(QStringLiteral(HELPER), QStringList());
            QVERIFY(helper.waitForStarted());
        };
        auto reply = [](QProcess& helper, QByteArray& buffer, quint32 max = core::MaxReply) -> std::optional<QByteArray> {
            QByteArray payload;
            for (;;) {
                if (core::takeFrame(buffer, payload, max) == core::Frame::Ready)
                    return payload;
                if (!helper.waitForReadyRead(5000))
                    return std::nullopt;
                buffer += helper.readAllStandardOutput();
            }
        };
        {
            QProcess helper;
            QByteArray buffer;
            start(helper);
            QCOMPARE(*reply(helper, buffer), QByteArray(core::HelperHello));

            QProcess child;
            child.start(QStringLiteral("sleep"), {QStringLiteral("600")});
            QVERIFY(child.waitForStarted());
            helper.write(core::frame(core::encode(core::HelperRequest())));
            const auto sample = core::decodeSample(*reply(helper, buffer));
            QVERIFY(sample);
            quint64 startTime = 0;
            for (const core::Process& p : sample->processes)
                if (p.pid == child.processId())
                    startTime = p.startTime;
            QVERIFY(startTime);

            core::HelperRequest end;
            end.kind = core::HelperRequest::Signal;
            end.pid = int(child.processId());
            end.startTime = startTime + 1;
            end.value = SIGTERM;
            helper.write(core::frame(core::encode(end)));
            QCOMPARE(*core::decodeResult(*reply(helper, buffer)), core::SignalResult::Reused);
            end.startTime = startTime;
            helper.write(core::frame(core::encode(end)));
            QCOMPARE(*core::decodeResult(*reply(helper, buffer)), core::SignalResult::Sent);
            QVERIFY(child.waitForFinished(5000));

            helper.closeWriteChannel(); // the window goes away
            QVERIFY(helper.waitForFinished(5000));
            QCOMPARE(helper.exitCode(), 0);
        }
        const QByteArray hostile[] = {
            core::frame("rm -rf /"),
            core::frame(QByteArray(1, 9)),
            QByteArray::fromHex("7fffffff"),                // a frame of two gigabytes
            core::frame(QByteArray(core::MaxRequest + 1, 1)),
            core::frame(QByteArray()),
        };
        for (const QByteArray& bytes : hostile) {
            QProcess helper;
            QByteArray buffer;
            start(helper);
            QVERIFY(reply(helper, buffer));
            helper.write(bytes);
            QVERIFY(helper.waitForFinished(5000));
            QCOMPARE(helper.exitCode(), 2); // it stops; it does not guess
            QVERIFY(helper.readAllStandardOutput().isEmpty());
        }
    }

    // Admin mode from the switch on the rail, with the build tree's helper
    // standing in for the one pkexec would start.
    void adminModeGoesThroughTheHelper()
    {
        qputenv("SUPERTASK_HELPER", HELPER);
        QProcess child;
        child.start(QStringLiteral("sleep"), {QStringLiteral("600")});
        QVERIFY(child.waitForStarted());

        MainWindow window{Config()};
        window.show();
        auto* view = window.findChild<QTreeView*>();
        QModelIndex row;
        QTRY_VERIFY_WITH_TIMEOUT((row = findPid(view->model(), child.processId())).isValid(), 5000);
        view->setCurrentIndex(row);
        const QPersistentModelIndex kept(row);

        QAbstractButton* admin = window.findChild<NavRail*>()->findChildren<QAbstractButton*>().last();
        QVERIFY(admin->toolTip().startsWith(QLatin1String("Admin mode")));
        QTest::mouseClick(admin, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(window.windowTitle(), QStringLiteral("supertask (admin)"), 5000);
        QVERIFY(admin->isChecked());
        QTest::qWait(400); // a sample or two from the helper
        QVERIFY(kept.isValid()); // the same row, still selected
        QCOMPARE(view->currentIndex(), QModelIndex(kept));

        for (QAction* action : window.findChildren<QAction*>())
            if (action->text() == QLatin1String("End task"))
                action->trigger();
        QVERIFY(child.waitForFinished(5000));

        QTest::mouseClick(admin, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(window.windowTitle(), QStringLiteral("supertask"), 5000);
        QVERIFY(!admin->isChecked());

        // A helper that cannot be had: the switch stays off and the window
        // says why, whichever tab is open.
        QTest::mouseClick(window.findChild<NavRail*>()->findChildren<QAbstractButton*>().at(1), Qt::LeftButton);
        qputenv("SUPERTASK_HELPER", "/bin/false");
        QTest::mouseClick(admin, Qt::LeftButton);
        QString said;
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
            for (const QLabel* label : window.findChildren<QLabel*>())
                if (label->isVisible() && label->text().contains(QLatin1String("helper")))
                    said = label->text();
            return !said.isEmpty();
        })(), 5000);
        QVERIFY(!admin->isChecked());
        QCOMPARE(window.windowTitle(), QStringLiteral("supertask"));
        qunsetenv("SUPERTASK_HELPER");
    }

    // Last: the theme and its font stay on the application from here on.
    void theFontOfTheConfigOutlastsThePlatformThemes()
    {
        Config config;
        config.fontSize = 9.5;
        QVERIFY(theme::apply(config).isEmpty());
        QCOMPARE(QApplication::font().pointSizeF(), 9.5);
        // What qt6ct does once the event loop runs, and on every change of
        // its settings: its own font, over the config's.
        QFont platform = QApplication::font();
        platform.setPointSizeF(12);
        QApplication::setFont(platform);
        QCOMPARE(QApplication::font().pointSizeF(), 12.0);
        QTRY_COMPARE(QApplication::font().pointSizeF(), 9.5);
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
