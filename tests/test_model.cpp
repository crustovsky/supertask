#include "app/processmodel.h"

#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QTest>

#include <random>

using core::Group;

namespace {

core::Row row(int pid, Group group, int parent, double cpu, quint64 memory, const QString& name = {})
{
    core::Row r;
    r.process.pid = pid;
    r.process.startTime = quint64(pid) * 10;
    r.process.name = name.isEmpty() ? QStringLiteral("p%1").arg(pid) : name;
    r.process.cpu = cpu;
    r.process.memory = memory;
    r.place.group = group;
    r.place.parent = parent;
    r.place.appRoot = group == Group::Apps && parent < 0;
    return r;
}

core::SnapshotPtr snapshot(std::vector<core::Row> rows)
{
    auto s = std::make_shared<core::Snapshot>();
    s->rows = std::move(rows);
    return s;
}

QModelIndex find(const ProcessModel& model, int pid, const QModelIndex& parent = {})
{
    for (int r = 0; r < model.rowCount(parent); ++r) {
        const QModelIndex index = model.index(r, ProcessModel::Pid, parent);
        if (index.data().toInt() == pid && model.isProcess(index))
            return index.siblingAtColumn(0);
        const QModelIndex below = find(model, pid, index.siblingAtColumn(0));
        if (below.isValid())
            return below;
    }
    return {};
}

QString cell(const QModelIndex& index, int column)
{
    return index.siblingAtColumn(column).data().toString();
}

} // namespace

class TestModel : public QObject {
    Q_OBJECT
private slots:
    void refreshesInPlace()
    {
        ProcessModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QCOMPARE(model.rowCount(), 3);
        model.sort(ProcessModel::Memory, Qt::DescendingOrder);

        const quint64 mb = 1024 * 1024;
        // A child listed before its parent: the order of /proc is not the tree's.
        model.setSnapshot(snapshot({row(11, Group::Apps, 1, 1.0, 10 * mb), row(10, Group::Apps, -1, 2.0, 5 * mb),
                                    row(20, Group::Apps, -1, 0.0, 12 * mb), row(30, Group::Background, -1, 0.0, mb),
                                    row(40, Group::System, -1, 0.0, mb)}));
        QCOMPARE(model.processCount(), 5);
        const QModelIndex apps = model.index(0, 0);
        QCOMPARE(apps.data().toString(), QStringLiteral("Apps (2)"));
        QCOMPARE(cell(apps, ProcessModel::Memory), QStringLiteral("27.0 MB"));
        // Sorted by the total: 10 with its child (15 MB) before 20 (12 MB).
        QCOMPARE(model.index(0, ProcessModel::Pid, apps).data().toInt(), 10);
        QPersistentModelIndex app(find(model, 10));
        QPersistentModelIndex child(find(model, 11));
        QPersistentModelIndex other(find(model, 20));
        QCOMPARE(child.parent(), QModelIndex(app));

        // Collapsed shows the total, expanded the row's own numbers.
        QCOMPARE(cell(app, ProcessModel::Memory), QStringLiteral("15.0 MB"));
        QCOMPARE(cell(app, ProcessModel::Cpu), QStringLiteral("3.0%"));
        model.setExpanded(app, true);
        QCOMPARE(cell(app, ProcessModel::Memory), QStringLiteral("5.0 MB"));
        QCOMPARE(cell(app, ProcessModel::Cpu), QStringLiteral("2.0%"));

        // Numbers change so that the order flips; the indexes follow.
        model.setSnapshot(snapshot({row(10, Group::Apps, -1, 2.0, 5 * mb), row(11, Group::Apps, 0, 1.0, mb),
                                    row(20, Group::Apps, -1, 0.0, 12 * mb), row(30, Group::Background, -1, 0.0, mb),
                                    row(40, Group::System, -1, 0.0, mb)}));
        QCOMPARE(other.row(), 0);
        QCOMPARE(app.row(), 1);
        QCOMPARE(cell(child, ProcessModel::Pid), QStringLiteral("11"));

        // The parent exits, the child lives on under another row; one
        // process is new, one moves between groups.
        model.setSnapshot(snapshot({row(11, Group::Apps, 1, 1.0, mb), row(20, Group::Apps, -1, 0.0, 12 * mb),
                                    row(30, Group::System, -1, 0.0, mb), row(50, Group::Background, -1, 0.0, mb)}));
        QVERIFY(!app.isValid());
        QVERIFY(child.isValid());
        QCOMPARE(child.parent(), QModelIndex(other));
        QCOMPARE(find(model, 30).parent().row(), 2);
        QVERIFY(!find(model, 40).isValid());
        QCOMPARE(model.processCount(), 4);

        // The same PID with another start time is another row.
        core::Row reused = row(11, Group::Apps, -1, 0.0, mb);
        reused.process.startTime = 999;
        model.setSnapshot(snapshot({reused, row(20, Group::Apps, -1, 0.0, 12 * mb)}));
        QVERIFY(!child.isValid());
        QVERIFY(find(model, 11).isValid());

        model.setSnapshot(snapshot({}));
        QCOMPARE(model.processCount(), 0);
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(resets.count(), 0);
    }

    void blanksStayBlank()
    {
        ProcessModel model;
        core::Row unknown = row(1, Group::System, -1, 0, 0);
        unknown.process.cpu.reset();
        unknown.process.memory.reset();
        model.setSnapshot(snapshot({unknown}));
        const QModelIndex index = find(model, 1);
        QCOMPARE(cell(index, ProcessModel::Cpu), QString());
        QCOMPARE(cell(index, ProcessModel::Memory), QString());
        QCOMPARE(cell(index, ProcessModel::Disk), QString());
        QCOMPARE(cell(index.parent(), ProcessModel::Cpu), QString()); // a group of blanks is blank
    }

    void targetsAndGuards()
    {
        ProcessModel model;
        core::Row init = row(1, Group::System, -1, 0, 0, QStringLiteral("systemd"));
        init.guarded = true;
        model.setSnapshot(snapshot({row(10, Group::Apps, -1, 0, 0), row(11, Group::Apps, 0, 0, 0),
                                    row(12, Group::Apps, 1, 0, 0), init}));
        const QModelIndex app = find(model, 10);
        QVERIFY(model.isApp(app));
        QVERIFY(!model.isApp(find(model, 11)));
        QVERIFY(!model.isProcess(model.index(0, 0)));
        QCOMPARE(model.targets(app, false).size(), 1);
        QCOMPARE(model.targets(app, true).size(), 3);
        QCOMPARE(model.targets(find(model, 11), true).size(), 2);
        QVERIFY(model.targets(model.index(0, 0), true).isEmpty()); // a group is not a target
        QCOMPARE(model.guardedAmong(model.targets(find(model, 1), false)), QStringLiteral("systemd"));
        QVERIFY(model.guardedAmong(model.targets(app, true)).isEmpty());
        QVERIFY(model.alive({10, 100, {}}));
        QVERIFY(!model.alive({10, 101, {}}));
        QVERIFY(model.matches(app, QStringLiteral("P10")));
        QVERIFY(model.matches(app, QStringLiteral("10")));
        QVERIFY(!model.matches(app, QStringLiteral("7")));
    }

    // Random trees, one after another: whatever the diff has to do, the
    // model tester must find the model consistent and nothing may reset.
    void survivesRandomChurn()
    {
        ProcessModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        std::mt19937 random(7);
        for (int round = 0; round < 300; ++round) {
            std::vector<core::Row> rows;
            const int count = int(random() % 40);
            for (int i = 0; i < count; ++i) {
                const int pid = 1 + int(random() % 60);
                bool taken = false;
                for (const core::Row& r : rows)
                    taken |= r.process.pid == pid;
                if (taken)
                    continue;
                // A parent is any earlier row, which keeps the tree a tree.
                const int parent = rows.empty() || random() % 3 == 0 ? -1 : int(random() % rows.size());
                const Group group = parent >= 0 ? rows[size_t(parent)].place.group : Group(random() % 3);
                rows.push_back(row(pid, group, parent, double(random() % 50), random() % 1000));
            }
            std::shuffle(rows.begin(), rows.end(), random); // breaks the indexes on purpose...
            for (core::Row& r : rows)
                r.place.parent = -1;                        // ...so flatten, then nest again
            for (size_t i = 1; i < rows.size(); ++i)
                if (random() % 2 && rows[i - 1].place.group == rows[i].place.group)
                    rows[i].place.parent = int(random() % i) ;
            for (size_t i = 1; i < rows.size(); ++i)
                if (rows[i].place.parent >= 0)
                    rows[i].place.group = rows[size_t(rows[i].place.parent)].place.group;
            const size_t expected = rows.size();
            model.setSnapshot(snapshot(std::move(rows)));
            QCOMPARE(size_t(model.processCount()), expected);
            if (round % 7 == 0)
                model.sort(int(random() % ProcessModel::ColumnCount), random() % 2 ? Qt::AscendingOrder : Qt::DescendingOrder);
        }
        QCOMPARE(resets.count(), 0);
    }
};

QTEST_MAIN(TestModel)
#include "test_model.moc"
