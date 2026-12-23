#include "servicestab.h"

#include "core/systemdunit.h"
#include "format.h"
#include "messagebar.h"
#include "theme.h"

#include <QAction>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <bit>
#include <map>

namespace {

// What the State, Enabled and Scope choices offer. A service is in exactly
// one kind of each; the last of State and Enabled takes whatever is left
// (activating, masked, no unit file, ...).
struct Choice {
    const char* title;
    const char* key; // in the state file: a bit set per hidden kind
    std::vector<const char*> kinds;
};
const Choice choices[] = {
    {"State", "services/hideState", {"Running", "Exited", "Dead", "Failed", "Other"}},
    {"Enabled", "services/hideEnabled", {"Enabled", "Disabled", "Static", "Other"}},
    {"Scope", "services/hideScope", {"System", "User"}},
};

int kindOf(int choice, const core::Service& s)
{
    switch (choice) {
    case 0:
        return s.active == QLatin1String("failed") ? 3
               : s.sub == QLatin1String("running") ? 0
               : s.sub == QLatin1String("exited") ? 1
               : s.active == QLatin1String("inactive") ? 2
               : 4;
    case 1:
        return s.enabled.startsWith(QLatin1String("enabled")) ? 0
               : s.enabled == QLatin1String("disabled") ? 1
               : s.enabled == QLatin1String("static") ? 2
               : 3;
    default:
        return s.user ? 1 : 0;
    }
}

// Sorts numbers as numbers: the cells hold text with units. Hides the
// kinds of service that are switched off.
class ServiceProxy : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    quint32 hidden[std::size(choices)] = {};
    void setHidden(int choice, quint32 kinds)
    {
        beginFilterChange();
        hidden[choice] = kinds;
        endFilterChange(Direction::Rows);
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        const core::Service& service = static_cast<const ServiceModel*>(sourceModel())->at(row);
        for (int choice = 0; choice < int(std::size(choices)); ++choice)
            if (hidden[choice] & (1U << kindOf(choice, service)))
                return false;
        return QSortFilterProxyModel::filterAcceptsRow(row, parent);
    }

    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override
    {
        const QVariant a = left.data(Qt::UserRole), b = right.data(Qt::UserRole);
        if (a.isValid() || b.isValid())
            return a.toULongLong() < b.toULongLong();
        return QString::compare(left.data().toString(), right.data().toString(), Qt::CaseInsensitive) < 0;
    }
};

} // namespace

void ServiceModel::setServices(std::vector<core::Service> services)
{
    using Key = std::pair<bool, QString>;
    std::map<Key, size_t> incoming;
    for (size_t i = 0; i < services.size(); ++i)
        incoming.emplace(Key(services[i].user, services[i].name), i);

    std::vector<bool> used(services.size(), false);
    for (int row = int(m_services.size()) - 1; row >= 0; --row) {
        const auto it = incoming.find(Key(m_services[size_t(row)].user, m_services[size_t(row)].name));
        if (it == incoming.end()) {
            beginRemoveRows({}, row, row);
            m_services.erase(m_services.begin() + row);
            endRemoveRows();
        } else {
            m_services[size_t(row)] = services[it->second];
            used[it->second] = true;
        }
    }
    if (!m_services.empty())
        emit dataChanged(index(0, 0), index(int(m_services.size()) - 1, ColumnCount - 1));
    const int added = int(std::count(used.begin(), used.end(), false));
    if (added) {
        beginInsertRows({}, int(m_services.size()), int(m_services.size()) + added - 1);
        for (size_t i = 0; i < services.size(); ++i)
            if (!used[i])
                m_services.push_back(std::move(services[i]));
        endInsertRows();
    }
}

int ServiceModel::rowOf(const QString& name, bool user) const
{
    for (size_t row = 0; row < m_services.size(); ++row)
        if (m_services[row].user == user && m_services[row].name == name)
            return int(row);
    return -1;
}

int ServiceModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(m_services.size());
}

int ServiceModel::columnCount(const QModelIndex&) const
{
    return ColumnCount;
}

QVariant ServiceModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
        return {};
    const core::Service& s = m_services[size_t(index.row())];
    const int column = index.column();
    if (role == Qt::TextAlignmentRole)
        return column == Pid || column == Memory ? QVariant(Qt::AlignRight | Qt::AlignVCenter) : QVariant();
    if (role == Qt::ForegroundRole) {
        if (column == State && s.active == QLatin1String("failed"))
            return theme::color(theme::Danger);
        return s.active == QLatin1String("active") ? QVariant() : QVariant(theme::color(theme::Dim));
    }
    if (role == Qt::UserRole) { // what the column sorts by, when not its text
        if (column == Pid)
            return quint64(s.mainPid);
        if (column == Memory)
            return s.memory.value_or(0);
        return {};
    }
    if (role != Qt::DisplayRole)
        return {};
    switch (column) {
    case Name: return core::unitLabel((s.name.endsWith(QLatin1String(".service")) ? s.name.chopped(8) : s.name).toUtf8());
    case Description: return s.description;
    case State: return s.active == QLatin1String("active") || s.active == QLatin1String("inactive") ? s.sub
                                                                                                     : QStringLiteral("%1 (%2)").arg(s.active, s.sub);
    case Enabled: return s.enabled;
    case Scope: return s.user ? QStringLiteral("User") : QStringLiteral("System");
    case Pid: return s.mainPid ? QVariant(s.mainPid) : QVariant();
    case Memory: return s.memory ? QVariant(format::megabytes(*s.memory)) : QVariant();
    default: break;
    }
    return {};
}

QVariant ServiceModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal)
        return {};
    if (role == Qt::TextAlignmentRole)
        return section == Pid || section == Memory ? QVariant(Qt::AlignRight | Qt::AlignVCenter) : QVariant();
    if (role == Qt::ToolTipRole && section == Memory)
        return QStringLiteral("Memory of every process in the unit, as systemd accounts it. Unlike the Processes "
                              "tab this counts the page cache the unit has filled.");
    if (role != Qt::DisplayRole)
        return {};
    static const char* const names[ColumnCount] = {"Name", "Description", "State", "Enabled", "Scope", "PID", "Memory"};
    return QLatin1String(names[section]);
}

ServicesTab::ServicesTab(QSettings& state, QWidget* parent)
    : QWidget(parent)
    , m_model(new ServiceModel(this))
    , m_proxy(new ServiceProxy(this))
    , m_view(new QTreeView(this))
    , m_filter(new QLineEdit(this))
    , m_summary(new QLabel(this))
    , m_bar(new MessageBar(this))
{
    m_proxy->setSourceModel(m_model);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setFilterKeyColumn(-1); // name or description
    m_view->setModel(m_proxy);
    m_view->setRootIsDecorated(false);
    m_view->setUniformRowHeights(true);
    m_view->setAllColumnsShowFocus(true);
    m_view->setSortingEnabled(true);
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->header()->setStretchLastSection(false);
    m_view->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    const QByteArray saved = state.value(QStringLiteral("services/header")).toByteArray();
    if (saved.isEmpty() || !m_view->header()->restoreState(saved)) {
        const int widths[ServiceModel::ColumnCount] = {220, 260, 80, 80, 70, 70, 90};
        for (int column = 0; column < ServiceModel::ColumnCount; ++column)
            m_view->setColumnWidth(column, widths[column]);
        m_view->sortByColumn(ServiceModel::Name, Qt::AscendingOrder);
    }
    m_filter->setPlaceholderText(QStringLiteral("Filter by name or description"));
    m_filter->setClearButtonEnabled(true);

    auto* top = new QHBoxLayout;
    top->setContentsMargins(8, 8, 8, 4);
    top->addWidget(m_filter, 1);
    auto action = [&](const char* label, const char* verb) {
        auto* made = new QAction(QLatin1String(label), this);
        connect(made, &QAction::triggered, this, [this, verb] {
            if (const core::Service* service = current())
                emit actionRequested(service->user, service->name, QLatin1String(verb));
        });
        auto* button = new QToolButton(this);
        button->setDefaultAction(made);
        top->addWidget(button);
        return made;
    };
    m_start = action("Start", "start");
    m_stop = action("Stop", "stop");
    m_restart = action("Restart", "restart");
    m_enable = action("Enable", "enable");
    m_disable = action("Disable", "disable");
    m_process = new QAction(QStringLiteral("Go to process"), this);
    connect(m_process, &QAction::triggered, this, [this] {
        if (const core::Service* service = current(); service && service->mainPid)
            emit goToProcess(int(service->mainPid));
    });

    // Made after the actions, which they switch on and off; placed before
    // them, beside the filter. One dropdown per column that sorts services into kinds, named as the
    // column is: untick a kind to hide it. The choice is kept.
    for (int choice = 0; choice < int(std::size(choices)); ++choice) {
        auto* button = new QToolButton(this);
        auto* menu = new QMenu(button);
        button->setMenu(menu);
        button->setPopupMode(QToolButton::InstantPopup);
        button->setToolTip(QStringLiteral("Which services are listed, by %1").arg(QString::fromLatin1(choices[choice].title).toLower()));
        const quint32 saved = state.value(QLatin1String(choices[choice].key), 0).toUInt();
        auto apply = [this, choice, button, menu] {
            quint32 hidden = 0;
            const QList<QAction*> kinds = menu->actions();
            for (int kind = 0; kind < kinds.size(); ++kind)
                hidden |= kinds.at(kind)->isChecked() ? 0U : 1U << kind;
            // A selected service that is hidden is no longer selected: the
            // view would pass the selection to its neighbour.
            const core::Service* before = current();
            static_cast<ServiceProxy*>(m_proxy)->setHidden(choice, hidden);
            if (before && current() != before) {
                m_view->selectionModel()->clear();
                m_view->setCurrentIndex({});
            }
            updateActions();
            const int shown = int(kinds.size()) - int(std::popcount(hidden));
            const QLatin1String title(choices[choice].title);
            button->setText(hidden ? QStringLiteral("%1: %2 of %3").arg(title).arg(shown).arg(kinds.size()) : QString(title));
            summarise();
        };
        for (size_t kind = 0; kind < choices[choice].kinds.size(); ++kind) {
            QAction* made = menu->addAction(QLatin1String(choices[choice].kinds[kind]));
            made->setCheckable(true);
            made->setChecked(!(saved & (1U << kind)));
            connect(made, &QAction::toggled, this, apply);
        }
        m_kinds[choice] = menu;
        apply();
        top->insertWidget(1 + choice, button);
    }
    top->insertSpacing(1 + int(std::size(choices)), 8);

    m_summary->setObjectName(QStringLiteral("summary"));
    m_summary->setContentsMargins(8, 4, 8, 6);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top);
    layout->addWidget(m_bar);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_summary);

    connect(m_filter, &QLineEdit::textChanged, m_proxy, &QSortFilterProxyModel::setFilterFixedString);
    connect(m_filter, &QLineEdit::textChanged, this, &ServicesTab::summarise);
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, &ServicesTab::updateActions);
    connect(m_view, &QWidget::customContextMenuRequested, this, &ServicesTab::showMenu);
    connect(m_view, &QTreeView::activated, m_process, &QAction::trigger);
    updateActions();
}

void ServicesTab::saveState(QSettings& state) const
{
    state.setValue(QStringLiteral("services/header"), m_view->header()->saveState());
    for (int choice = 0; choice < int(std::size(choices)); ++choice)
        state.setValue(QLatin1String(choices[choice].key), static_cast<const ServiceProxy*>(m_proxy)->hidden[choice]);
}

void ServicesTab::setServices(const std::vector<core::Service>& services)
{
    // As in the process tree: when the selected unit leaves the list, the
    // selection does not slide onto its neighbour.
    const core::Service* before = current();
    const std::pair<bool, QString> selected = before ? std::pair(before->user, before->name) : std::pair(false, QString());
    m_model->setServices(services);
    const core::Service* after = current();
    if (before && (!after || std::pair(after->user, after->name) != selected)) {
        m_view->selectionModel()->clear();
        m_view->setCurrentIndex({});
    }
    summarise();
    updateActions();
}

void ServicesTab::summarise()
{
    // Counts are of all services, whatever is listed: a failed one that the
    // choices hide is still worth knowing about.
    const int all = m_model->rowCount();
    int running = 0, failed = 0;
    for (int row = 0; row < all; ++row) {
        running += m_model->at(row).sub == QLatin1String("running");
        failed += m_model->at(row).active == QLatin1String("failed");
    }
    QString text = QStringLiteral("%1 services").arg(all);
    if (m_proxy->rowCount() != all)
        text += QStringLiteral("  ·  %1 listed").arg(m_proxy->rowCount());
    text += QStringLiteral("  ·  %1 running").arg(running);
    if (failed)
        text += QStringLiteral("  ·  %1 failed").arg(failed);
    m_summary->setText(text);
}

const core::Service* ServicesTab::current() const
{
    const QModelIndex index = m_proxy->mapToSource(m_view->currentIndex());
    return index.isValid() ? &m_model->at(index.row()) : nullptr;
}

void ServicesTab::updateActions()
{
    const core::Service* s = current();
    const bool active = s && (s->active == QLatin1String("active") || s->active == QLatin1String("activating"));
    m_start->setEnabled(s && !active);
    m_stop->setEnabled(active);
    m_restart->setEnabled(active);
    // A static or generated unit has nothing to enable.
    m_enable->setEnabled(s && s->enabled == QLatin1String("disabled"));
    m_disable->setEnabled(s && s->enabled.startsWith(QLatin1String("enabled")));
    m_process->setEnabled(s && s->mainPid);
}

void ServicesTab::showMenu(const QPoint& at)
{
    if (!current())
        return;
    QMenu menu(this);
    menu.addActions({m_start, m_stop, m_restart});
    menu.addSeparator();
    menu.addActions({m_enable, m_disable});
    menu.addSeparator();
    menu.addAction(m_process);
    menu.exec(m_view->viewport()->mapToGlobal(at));
}

void ServicesTab::say(const QString& message)
{
    m_bar->say(message);
}

bool ServicesTab::select(const QString& name, bool user)
{
    const int row = m_model->rowOf(name, user);
    if (row < 0)
        return false;
    m_filter->clear();
    QModelIndex index = m_proxy->mapFromSource(m_model->index(row, 0));
    if (!index.isValid()) {
        // Asked for by name, hidden by kind: the kinds give way.
        for (QMenu* menu : m_kinds)
            for (QAction* kind : menu->actions())
                kind->setChecked(true);
        index = m_proxy->mapFromSource(m_model->index(row, 0));
    }
    m_view->setCurrentIndex(index);
    m_view->scrollTo(index, QAbstractItemView::PositionAtCenter);
    m_view->setFocus();
    return true;
}
