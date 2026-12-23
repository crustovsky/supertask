// The process tree. Each snapshot is diffed against the tree by (PID, start
// time) and turned into row inserts, moves, removals and data changes. The
// model is never reset, so selection, scroll position and expanded rows
// survive every refresh and every re-sort.
#pragma once

#include "core/snapshot.h"
#include "worker.h"

#include <QAbstractItemModel>
#include <QHash>
#include <QIcon>

#include <map>
#include <memory>
#include <vector>

class ProcessModel : public QAbstractItemModel {
    Q_OBJECT
public:
    enum Column { Name, Pid, Cpu, Memory, Disk, Network, Gpu, User, Status, Npu, Priority, CommandLine, ColumnCount };

    explicit ProcessModel(QObject* parent = nullptr);
    ~ProcessModel() override;

    void setSnapshot(const core::SnapshotPtr& snapshot);
    // A collapsed row shows the total of its children, an expanded row its
    // own numbers. The view says which rows are which.
    void setExpanded(const QModelIndex& index, bool expanded);
    bool expanded(const QModelIndex& index) const;
    // What a row is, wherever it stands: a process by PID and start time,
    // a group by a negative number. {0, 0} for no row.
    std::pair<int, quint64> idOf(const QModelIndex& index) const;

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    // Sorts the children of every row by their totals. The three groups
    // keep their order.
    void sort(int column, Qt::SortOrder order) override;

    bool isProcess(const QModelIndex& index) const;
    bool isApp(const QModelIndex& index) const;
    QString nameOf(const QModelIndex& index) const;
    bool matches(const QModelIndex& index, const QString& needle) const;
    // The process of a row, or with tree set, it and everything under it.
    QList<Target> targets(const QModelIndex& index, bool tree) const;
    // The name of the first guarded process among the targets, or empty.
    QString guardedAmong(const QList<Target>& targets) const;
    bool alive(const Target& target) const;
    QModelIndex indexOfPid(int pid) const;
    QByteArray cgroupOf(const QModelIndex& index) const;
    int processCount() const { return int(m_nodes.size()); }

private:
    struct Totals {
        double cpu = 0;
        quint64 memory = 0;
        double disk = 0;
        double network = 0;
        double gpu = 0;
        quint64 npu = 0;
        bool hasCpu = false;
        bool hasMemory = false;
        bool hasDisk = false;
        bool hasNetwork = false;
        bool hasGpu = false;
        bool hasNpu = false;

        static Totals of(const core::Process& process);

        void add(const Totals& other);
    };
    struct Node {
        Node* parent = nullptr;
        std::vector<Node*> children;
        int row = 0;
        int group = -1; // 0 to 2 for the group rows, -1 for a process
        bool expanded = false;
        quint64 seen = 0;
        core::Row data;
        Totals total;
    };
    using Key = std::pair<int, quint64>;

    Node* nodeOf(const QModelIndex& index) const;
    QModelIndex indexOf(const Node* node, int column = 0) const;
    void detach(Node* node);
    void resort();
    bool before(const Node* a, const Node* b) const;
    const Totals& shown(const Node* node, Totals& own) const;
    QIcon iconOf(const QString& name) const;
    void collect(const Node* node, bool tree, QList<Target>& out) const;

    Node m_root;
    Node m_groups[3];
    std::map<Key, std::unique_ptr<Node>> m_nodes;
    quint64 m_generation = 0;
    int m_sortColumn = Name;
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;
    mutable QHash<QString, QIcon> m_icons;
};
