#include "processmodel.h"

#include "format.h"

#include <QFileInfo>

#include <algorithm>

namespace {

const char* const groupNames[3] = {"Apps", "Background", "System"};

ProcessModel::Column numeric[] = {ProcessModel::Pid, ProcessModel::Cpu, ProcessModel::Memory, ProcessModel::Disk, ProcessModel::Network,
                                  ProcessModel::Gpu, ProcessModel::Npu,
                                  ProcessModel::Priority};

bool isNumeric(int column)
{
    return std::find(std::begin(numeric), std::end(numeric), column) != std::end(numeric);
}

} // namespace

void ProcessModel::Totals::add(const Totals& other)
{
    cpu += other.cpu;
    memory += other.memory;
    disk += other.disk;
    network += other.network;
    hasNetwork |= other.hasNetwork;
    gpu += other.gpu;
    npu += other.npu;
    hasGpu |= other.hasGpu;
    hasNpu |= other.hasNpu;
    hasCpu |= other.hasCpu;
    hasMemory |= other.hasMemory;
    hasDisk |= other.hasDisk;
}

ProcessModel::Totals ProcessModel::Totals::of(const core::Process& p)
{
    Totals own;
    own.cpu = p.cpu.value_or(0);
    own.memory = p.memory.value_or(0);
    own.disk = p.disk.value_or(0);
    own.network = p.network.value_or(0);
    own.hasCpu = p.cpu.has_value();
    own.hasMemory = p.memory.has_value();
    own.hasDisk = p.disk.has_value();
    own.hasNetwork = p.network.has_value();
    own.gpu = p.gpu.value_or(0);
    own.npu = p.npu.value_or(0);
    own.hasGpu = p.gpu.has_value();
    own.hasNpu = p.npu.has_value();
    return own;
}

ProcessModel::ProcessModel(QObject* parent)
    : QAbstractItemModel(parent)
{
    for (int i = 0; i < 3; ++i) {
        m_groups[i].parent = &m_root;
        m_groups[i].row = i;
        m_groups[i].group = i;
        m_groups[i].expanded = true;
        m_root.children.push_back(&m_groups[i]);
    }
}

ProcessModel::~ProcessModel() = default;

ProcessModel::Node* ProcessModel::nodeOf(const QModelIndex& index) const
{
    return index.isValid() ? static_cast<Node*>(index.internalPointer()) : const_cast<Node*>(&m_root);
}

QModelIndex ProcessModel::indexOf(const Node* node, int column) const
{
    return node == &m_root ? QModelIndex() : createIndex(node->row, column, const_cast<Node*>(node));
}

QModelIndex ProcessModel::index(int row, int column, const QModelIndex& parent) const
{
    const Node* above = nodeOf(parent);
    if (row < 0 || row >= int(above->children.size()) || column < 0 || column >= ColumnCount)
        return {};
    return createIndex(row, column, above->children[size_t(row)]);
}

QModelIndex ProcessModel::parent(const QModelIndex& child) const
{
    if (!child.isValid())
        return {};
    return indexOf(nodeOf(child)->parent);
}

int ProcessModel::rowCount(const QModelIndex& parent) const
{
    return parent.column() > 0 ? 0 : int(nodeOf(parent)->children.size());
}

int ProcessModel::columnCount(const QModelIndex&) const
{
    return ColumnCount;
}

// Takes a node out of its parent's list and renumbers the rows after it.
void ProcessModel::detach(Node* node)
{
    std::vector<Node*>& siblings = node->parent->children;
    siblings.erase(siblings.begin() + node->row);
    for (size_t i = size_t(node->row); i < siblings.size(); ++i)
        siblings[i]->row = int(i);
}

void ProcessModel::setSnapshot(const core::SnapshotPtr& snapshot)
{
    const std::vector<core::Row>& rows = snapshot->rows;
    ++m_generation;

    // Parents before children: a row is placed only after the row above it
    // is where it belongs. A move then never aims into the moved row's own
    // subtree, since everything on the way up is already final.
    std::vector<int> depth(rows.size(), -1);
    std::vector<int> order(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        order[i] = int(i);
        int steps = 0;
        for (int at = int(i); at >= 0 && steps <= int(rows.size()); at = rows[size_t(at)].place.parent)
            ++steps;
        depth[i] = steps;
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return depth[size_t(a)] < depth[size_t(b)]; });

    std::vector<Node*> nodes(rows.size(), nullptr);
    for (const int i : order) {
        const core::Row& row = rows[size_t(i)];
        Node* above = row.place.parent >= 0 ? nodes[size_t(row.place.parent)] : &m_groups[int(row.place.group)];
        if (!above) // a parent that is its own ancestor: malformed input
            above = &m_groups[int(row.place.group)];
        std::unique_ptr<Node>& slot = m_nodes[Key(row.process.pid, row.process.startTime)];
        if (!slot) {
            slot = std::make_unique<Node>();
            Node* node = slot.get();
            const int at = int(above->children.size());
            beginInsertRows(indexOf(above), at, at);
            node->parent = above;
            node->row = at;
            above->children.push_back(node);
            endInsertRows();
        } else if (slot->parent != above) {
            Node* node = slot.get();
            const int at = int(above->children.size());
            if (beginMoveRows(indexOf(node->parent), node->row, node->row, indexOf(above), at)) {
                detach(node);
                node->parent = above;
                node->row = at;
                above->children.push_back(node);
                endMoveRows();
            }
        }
        slot->seen = m_generation;
        slot->data = row;
        nodes[size_t(i)] = slot.get();
    }

    // Every surviving row now hangs under a surviving row, so what is left
    // under a vanished row has vanished too and goes with it.
    for (auto& [key, node] : m_nodes) {
        if (node->seen == m_generation || (node->parent->group < 0 && node->parent->seen != m_generation))
            continue;
        beginRemoveRows(indexOf(node->parent), node->row, node->row);
        detach(node.get());
        endRemoveRows();
    }
    std::erase_if(m_nodes, [this](const auto& item) { return item.second->seen != m_generation; });

    for (Node& group : m_groups)
        group.total = Totals();
    for (Node* node : nodes)
        node->total = Totals::of(node->data.process);
    for (auto it = order.rbegin(); it != order.rend(); ++it)
        nodes[size_t(*it)]->parent->total.add(nodes[size_t(*it)]->total);

    resort();
    auto changed = [this](const Node* above) {
        if (!above->children.empty())
            emit dataChanged(indexOf(above->children.front()), indexOf(above->children.back(), ColumnCount - 1));
    };
    changed(&m_root);
    for (const Node& group : m_groups)
        changed(&group);
    for (const Node* node : nodes)
        changed(node);
}

bool ProcessModel::before(const Node* a, const Node* b) const
{
    const core::Process& pa = a->data.process;
    const core::Process& pb = b->data.process;
    auto compare = [&]() -> int {
        auto order = [](auto x, auto y) { return x < y ? -1 : y < x ? 1 : 0; };
        // A blank sorts below every number.
        auto number = [](bool has, double value) { return has ? value : -1.0; };
        switch (m_sortColumn) {
        case Pid: return order(pa.pid, pb.pid);
        case Cpu: return order(number(a->total.hasCpu, a->total.cpu), number(b->total.hasCpu, b->total.cpu));
        case Memory:
            return order(number(a->total.hasMemory, double(a->total.memory)),
                         number(b->total.hasMemory, double(b->total.memory)));
        case Disk: return order(number(a->total.hasDisk, a->total.disk), number(b->total.hasDisk, b->total.disk));
        case Network:
            return order(number(a->total.hasNetwork, a->total.network), number(b->total.hasNetwork, b->total.network));
        case Gpu: return order(number(a->total.hasGpu, a->total.gpu), number(b->total.hasGpu, b->total.gpu));
        case Npu: return order(number(a->total.hasNpu, double(a->total.npu)), number(b->total.hasNpu, double(b->total.npu)));
        case User: return QString::localeAwareCompare(pa.user, pb.user);
        case Status: return order(pa.state, pb.state);
        case Priority: return order(pa.nice, pb.nice);
        case CommandLine: return QString::compare(pa.cmdline, pb.cmdline);
        default: break;
        }
        const QString& na = a->data.appName.isEmpty() ? pa.name : a->data.appName;
        const QString& nb = b->data.appName.isEmpty() ? pb.name : b->data.appName;
        return QString::compare(na, nb, Qt::CaseInsensitive);
    };
    const int result = compare();
    if (result != 0)
        return m_sortOrder == Qt::AscendingOrder ? result < 0 : result > 0;
    return pa.pid < pb.pid; // equal rows keep one order from refresh to refresh
}

void ProcessModel::resort()
{
    auto less = [this](const Node* a, const Node* b) { return before(a, b); };
    std::vector<Node*> unsorted;
    auto check = [&](Node* above) {
        if (!std::is_sorted(above->children.begin(), above->children.end(), less))
            unsorted.push_back(above);
    };
    for (Node& group : m_groups)
        check(&group);
    for (const auto& [key, node] : m_nodes)
        check(node.get());
    if (unsorted.empty())
        return;

    emit layoutAboutToBeChanged({}, QAbstractItemModel::VerticalSortHint);
    for (Node* above : unsorted) {
        std::sort(above->children.begin(), above->children.end(), less);
        for (size_t i = 0; i < above->children.size(); ++i)
            above->children[i]->row = int(i);
    }
    const QModelIndexList old = persistentIndexList();
    QModelIndexList now;
    now.reserve(old.size());
    for (const QModelIndex& index : old)
        now << indexOf(nodeOf(index), index.column());
    changePersistentIndexList(old, now);
    emit layoutChanged({}, QAbstractItemModel::VerticalSortHint);
}

void ProcessModel::sort(int column, Qt::SortOrder order)
{
    if (column < 0 || column >= ColumnCount)
        return;
    m_sortColumn = column;
    m_sortOrder = order;
    resort();
}

bool ProcessModel::expanded(const QModelIndex& index) const
{
    return index.isValid() && nodeOf(index)->expanded;
}

std::pair<int, quint64> ProcessModel::idOf(const QModelIndex& index) const
{
    if (!index.isValid())
        return {0, 0};
    const Node* node = nodeOf(index);
    return node->group >= 0 ? std::pair<int, quint64>(-1 - node->group, 0)
                            : std::pair<int, quint64>(node->data.process.pid, node->data.process.startTime);
}

void ProcessModel::setExpanded(const QModelIndex& index, bool expanded)
{
    Node* node = nodeOf(index);
    if (!index.isValid() || node->expanded == expanded)
        return;
    node->expanded = expanded;
    emit dataChanged(indexOf(node), indexOf(node, ColumnCount - 1));
}

const ProcessModel::Totals& ProcessModel::shown(const Node* node, Totals& own) const
{
    if (node->group >= 0 || !node->expanded || node->children.empty())
        return node->total;
    own = Totals::of(node->data.process);
    return own;
}

QIcon ProcessModel::iconOf(const QString& name) const
{
    const auto it = m_icons.constFind(name);
    if (it != m_icons.constEnd())
        return *it;
    const QIcon icon = QFileInfo(name).isAbsolute() ? QIcon(name) : QIcon::fromTheme(name);
    m_icons.insert(name, icon);
    return icon;
}

QVariant ProcessModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
        return {};
    const Node* node = nodeOf(index);
    const core::Process& p = node->data.process;
    const int column = index.column();

    if (role == Qt::TextAlignmentRole)
        return isNumeric(column) ? QVariant(Qt::AlignRight | Qt::AlignVCenter) : QVariant();
    if (role == Qt::DecorationRole)
        return column == Name && !node->data.icon.isEmpty() ? QVariant(iconOf(node->data.icon)) : QVariant();
    if (role == Qt::ToolTipRole)
        // Escaped: a tooltip that looks like markup is rendered as markup,
        // and a command line may hold anything, an <img> of a FIFO included.
        return column == Name && node->group < 0 && !p.cmdline.isEmpty()
            ? QVariant(QStringLiteral("<qt>%1</qt>").arg(p.cmdline.toHtmlEscaped()))
            : QVariant();
    if (role != Qt::DisplayRole)
        return {};

    Totals own;
    const Totals& total = shown(node, own);
    switch (column) {
    case Name:
        if (node->group >= 0)
            return QStringLiteral("%1 (%2)").arg(QLatin1String(groupNames[node->group])).arg(node->children.size());
        return node->data.appName.isEmpty() ? p.name : node->data.appName;
    case Cpu: return total.hasCpu ? QVariant(format::percent(total.cpu)) : QVariant();
    case Memory: return total.hasMemory ? QVariant(format::megabytes(total.memory)) : QVariant();
    case Disk: return total.hasDisk ? QVariant(format::megabytesPerSecond(total.disk)) : QVariant();
    case Network: return total.hasNetwork ? QVariant(format::megabits(total.network)) : QVariant();
    // Processes of one app may keep different engines busy, so their sum
    // can pass what any one engine can do.
    case Gpu: return total.hasGpu ? QVariant(format::percent(std::min(100.0, total.gpu))) : QVariant();
    case Npu: return total.hasNpu ? QVariant(format::megabytes(total.npu)) : QVariant();
    default: break;
    }
    if (node->group >= 0)
        return {};
    switch (column) {
    case Pid: return p.pid;
    case User: return p.user;
    case Status: return format::state(p.state);
    case Priority: return p.nice;
    case CommandLine: return p.cmdline;
    default: break;
    }
    return {};
}

QVariant ProcessModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal)
        return {};
    if (role == Qt::TextAlignmentRole)
        return isNumeric(section) ? QVariant(Qt::AlignRight | Qt::AlignVCenter) : QVariant();
    if (role == Qt::ToolTipRole) {
        switch (section) {
        case Cpu: return QStringLiteral("Share of the whole machine: 100% is every core busy.");
        case Memory:
            return QStringLiteral("Private resident memory: what the process alone holds in RAM. "
                                  "Pages shared with other processes are not counted.");
        case Disk:
            return QStringLiteral("Bytes read from and written to storage per second. "
                                  "Blank for processes of other users.");
        case Network:
            return QStringLiteral("TCP traffic, sent plus received. UDP is not counted, so neither is QUIC or "
                                  "HTTP/3, and a very short connection can be missed. Blank for processes of "
                                  "other users.");
        case Gpu:
            return QStringLiteral("Time on the busiest GPU engine: 100% is that engine working without pause. "
                                  "Blank for processes of other users.");
        case Npu:
            return QStringLiteral("Memory held on the NPU. The driver counts no working time per process, so "
                                  "there is no percentage to show.");
        case Priority: return QStringLiteral("Nice value: -20 is the highest priority, 19 the lowest.");
        default: break;
        }
        return {};
    }
    if (role != Qt::DisplayRole)
        return {};
    switch (section) {
    case Name: return QStringLiteral("Name");
    case Pid: return QStringLiteral("PID");
    case Cpu: return QStringLiteral("CPU");
    case Memory: return QStringLiteral("Memory");
    case Disk: return QStringLiteral("Disk");
    case Network: return QStringLiteral("Network");
    case Gpu: return QStringLiteral("GPU");
    case Npu: return QStringLiteral("NPU");
    case User: return QStringLiteral("User");
    case Status: return QStringLiteral("Status");
    case Priority: return QStringLiteral("Priority");
    case CommandLine: return QStringLiteral("Command line");
    default: break;
    }
    return {};
}

bool ProcessModel::isProcess(const QModelIndex& index) const
{
    return index.isValid() && nodeOf(index)->group < 0;
}

bool ProcessModel::isApp(const QModelIndex& index) const
{
    return isProcess(index) && nodeOf(index)->data.place.appRoot;
}

QString ProcessModel::nameOf(const QModelIndex& index) const
{
    return index.isValid() ? index.siblingAtColumn(Name).data().toString() : QString();
}

bool ProcessModel::matches(const QModelIndex& index, const QString& needle) const
{
    if (!isProcess(index))
        return false;
    const core::Row& row = nodeOf(index)->data;
    return row.process.name.contains(needle, Qt::CaseInsensitive) || row.appName.contains(needle, Qt::CaseInsensitive)
        || row.process.cmdline.contains(needle, Qt::CaseInsensitive) || QString::number(row.process.pid) == needle;
}

void ProcessModel::collect(const Node* node, bool tree, QList<Target>& out) const
{
    const core::Process& p = node->data.process;
    out.append({p.pid, p.startTime, p.name});
    if (tree)
        for (const Node* child : node->children)
            collect(child, true, out);
}

QList<Target> ProcessModel::targets(const QModelIndex& index, bool tree) const
{
    QList<Target> out;
    if (isProcess(index))
        collect(nodeOf(index), tree, out);
    return out;
}

QString ProcessModel::guardedAmong(const QList<Target>& targets) const
{
    for (const Target& target : targets) {
        const auto it = m_nodes.find(Key(target.pid, target.startTime));
        if (it != m_nodes.end() && it->second->data.guarded)
            return target.name;
    }
    return {};
}

bool ProcessModel::alive(const Target& target) const
{
    const auto it = m_nodes.find(Key(target.pid, target.startTime));
    return it != m_nodes.end() && it->second->data.process.state != 'Z';
}

QModelIndex ProcessModel::indexOfPid(int pid) const
{
    const auto it = m_nodes.lower_bound(Key(pid, 0));
    return it != m_nodes.end() && it->first.first == pid ? indexOf(it->second.get()) : QModelIndex();
}

QByteArray ProcessModel::cgroupOf(const QModelIndex& index) const
{
    return isProcess(index) ? nodeOf(index)->data.process.cgroup : QByteArray();
}
