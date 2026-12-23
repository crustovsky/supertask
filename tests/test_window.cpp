#include "app/config.h"
#include "app/graph.h"
#include "app/mainwindow.h"
#include "app/navrail.h"
#include "app/performancetab.h"
#include "core/wire.h"

#include <QAbstractButton>
#include <QAction>
#include <QLabel>
#include <QProcess>
#include <QSettings>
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
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void performanceTabFollowsTheDevices()
    {
        QTemporaryDir dir;
        QSettings state(dir.filePath("state.ini"), QSettings::IniFormat);
        state.setValue("performance/device", "disk:nvme0n1");
        core::SystemSampler sampler(FIXTURES "/proc-a", FIXTURES "/sys");
        core::PerfHistory history;
        history.push(sampler.sample(1'000'000'000, true));

        PerformanceTab tab(&history, 1000, state); // one sample: no rates yet
        tab.resize(900, 600);
        tab.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tab));
        const auto cards = [&] { return tab.findChildren<QAbstractButton*>(Qt::FindChildrenRecursively).size(); };
        QCOMPARE(cards(), 6); // CPU, memory, one drive, two interfaces, and the Cores toggle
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
        tab.refresh();
        tab.grab();
        QCOMPARE(cards(), 5);
        QCOMPARE(tab.findChild<QLabel*>(QStringLiteral("title"))->text(), QStringLiteral("CPU"));

        QSettings saved(dir.filePath("saved.ini"), QSettings::IniFormat);
        tab.saveState(saved);
        QCOMPARE(saved.value("performance/device").toString(), QStringLiteral("cpu"));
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
        QCOMPARE(buttons.size(), 3); // two pages and the admin switch
        QCOMPARE(buttons[1]->toolTip(), QStringLiteral("Performance")); // an icon has no text; the tooltip names it
        QTest::mouseClick(buttons[1], Qt::LeftButton);
        QCOMPARE(nav->current(), 1);
        QVERIFY(window.findChild<PerformanceTab*>());
        QVERIFY(window.findChild<PerformanceTab*>()->isVisible());
        QTest::qWait(600);
        window.grab();
        window.close();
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

        // A helper that cannot be had: the switch stays off and the window says why.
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
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
