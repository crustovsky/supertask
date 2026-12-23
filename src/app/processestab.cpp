#include "processestab.h"

#include "bench.h"
#include "format.h"
#include "messagebar.h"
#include "core/services.h"
#include "processmodel.h"

#include <QAction>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <csignal>

namespace {

// Only filters. Sorting is the model's, which sorts by totals and keeps
// children inside their parent; a sort asked of the proxy is passed on.
class FilterProxy : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    void setNeedle(const QString& needle)
    {
        beginFilterChange();
        m_needle = needle;
        endFilterChange(QSortFilterProxyModel::Direction::Rows);
    }

    void sort(int column, Qt::SortOrder order) override { sourceModel()->sort(column, order); }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        if (m_needle.isEmpty())
            return true;
        const auto* model = static_cast<const ProcessModel*>(sourceModel());
        return model->matches(model->index(row, 0, parent), m_needle);
    }

private:
    QString m_needle;
};

} // namespace

ProcessesTab::ProcessesTab(QSettings& state, QWidget* parent)
    : QWidget(parent)
    , m_model(new ProcessModel(this))
    , m_proxy(new FilterProxy(this))
    , m_view(new QTreeView(this))
    , m_filter(new QLineEdit(this))
    , m_end(new QToolButton(this))
    , m_summary(new QLabel(this))
    , m_bar(new MessageBar(this))
{
    // A match keeps its ancestors, and an app that matches keeps its
    // processes.
    m_proxy->setRecursiveFilteringEnabled(true);
    m_proxy->setAutoAcceptChildRows(true);
    m_proxy->setSourceModel(m_model);

    m_view->setModel(m_proxy);
    m_view->setUniformRowHeights(true);
    m_view->setAllColumnsShowFocus(true);
    m_view->setSortingEnabled(true);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setFrameShape(QFrame::NoFrame);
    QHeaderView* header = m_view->header();
    header->setStretchLastSection(false);
    header->setSectionsMovable(true);
    header->setFirstSectionMovable(false);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    const QByteArray saved = state.value(QStringLiteral("processes/header3")).toByteArray();
    if (saved.isEmpty() || !header->restoreState(saved)) {
        m_view->setColumnWidth(ProcessModel::Name, 320);
        m_view->setColumnWidth(ProcessModel::CommandLine, 400);
        for (const int column : {ProcessModel::User, ProcessModel::Status, ProcessModel::Npu, ProcessModel::Priority,
                                 ProcessModel::CommandLine})
            m_view->setColumnHidden(column, true);
        m_view->sortByColumn(ProcessModel::Memory, Qt::DescendingOrder);
    } else {
        m_model->sort(header->sortIndicatorSection(), header->sortIndicatorOrder());
    }
    for (int row = 0; row < m_proxy->rowCount(); ++row)
        m_view->expand(m_proxy->index(row, 0));

    m_filter->setPlaceholderText(QStringLiteral("Filter by name, PID or command line"));
    m_filter->setClearButtonEnabled(true);

    m_endTask = new QAction(QStringLiteral("End task"), this);
    m_forceKill = new QAction(QStringLiteral("Force kill"), this);
    m_endTree = new QAction(QStringLiteral("End process tree"), this);
    m_suspend = new QAction(QStringLiteral("Suspend"), this);
    m_resume = new QAction(QStringLiteral("Resume"), this);
    m_service = new QAction(QStringLiteral("Go to service"), this);
    connect(m_service, &QAction::triggered, this, [this] {
        if (const auto service = core::serviceOf(m_model->cgroupOf(current())))
            emit goToService(service->name, service->user);
    });
    m_kernelThreads = new QAction(QStringLiteral("Kernel threads"), this);
    m_kernelThreads->setCheckable(true);
    m_kernelThreads->setChecked(state.value(QStringLiteral("processes/kernelThreads"), false).toBool());
    m_endTask->setShortcut(QKeySequence::Delete);
    m_endTask->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_view->addAction(m_endTask);

    auto* menu = new QMenu(m_end);
    menu->addActions({m_forceKill, m_endTree});
    menu->addSeparator();
    menu->addActions({m_suspend, m_resume});
    // Lowering a priority is anyone's right; raising it needs admin mode.
    m_priority = new QMenu(QStringLiteral("Priority"), this);
    const std::pair<const char*, int> levels[] = {{"High", -10},      {"Above normal", -5}, {"Normal", 0},
                                                  {"Below normal", 5}, {"Low", 10},          {"Lowest", 19}};
    for (const auto& [label, nice] : levels)
        connect(m_priority->addAction(QStringLiteral("%1 (%2)").arg(QLatin1String(label)).arg(nice)), &QAction::triggered,
                this, [this, nice] {
                    const QModelIndex index = current();
                    if (m_model->isProcess(index))
                        emit niceRequested(m_model->targets(index, m_model->isApp(index)), nice);
                });
    menu->addMenu(m_priority);
    m_end->setDefaultAction(m_endTask);
    m_end->setMenu(menu);
    m_end->setPopupMode(QToolButton::MenuButtonPopup);
    m_end->setToolButtonStyle(Qt::ToolButtonTextOnly);

    auto* top = new QHBoxLayout;
    top->setContentsMargins(8, 8, 8, 4);
    top->addWidget(m_filter, 1);
    top->addWidget(m_end);
    m_summary->setContentsMargins(8, 4, 8, 6);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top);
    layout->addWidget(m_bar);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_summary);

    connect(m_filter, &QLineEdit::textChanged, this,
            [this](const QString& text) { static_cast<FilterProxy*>(m_proxy)->setNeedle(text.trimmed()); });
    // A row the filter takes out loses its place in the view's list of
    // expanded rows without a word. When it comes back, the model still
    // knows; the view is told again.
    connect(m_proxy, &QAbstractItemModel::rowsInserted, this, &ProcessesTab::restoreExpansion);
    connect(m_view, &QTreeView::expanded, this,
            [this](const QModelIndex& index) { m_model->setExpanded(m_proxy->mapToSource(index), true); });
    connect(m_view, &QTreeView::collapsed, this,
            [this](const QModelIndex& index) { m_model->setExpanded(m_proxy->mapToSource(index), false); });
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, &ProcessesTab::updateActions);
    connect(m_view, &QWidget::customContextMenuRequested, this, &ProcessesTab::showRowMenu);
    connect(header, &QWidget::customContextMenuRequested, this, &ProcessesTab::showHeaderMenu);
    connect(m_endTask, &QAction::triggered, this, [this] { act(SIGTERM, App); });
    connect(m_forceKill, &QAction::triggered, this, [this] { act(SIGKILL, App); });
    connect(m_endTree, &QAction::triggered, this, [this] { act(SIGTERM, Tree); });
    connect(m_suspend, &QAction::triggered, this, [this] { act(SIGSTOP, App); });
    connect(m_resume, &QAction::triggered, this, [this] { act(SIGCONT, App); });
    connect(m_kernelThreads, &QAction::toggled, this, &ProcessesTab::optionsChanged);

    m_filter->installEventFilter(this);
    m_view->installEventFilter(this);
    m_view->viewport()->installEventFilter(this);
    m_view->setFocus();
    updateActions();
}

core::SampleOptions ProcessesTab::sampleOptions() const
{
    core::SampleOptions options;
    options.kernelThreads = m_kernelThreads->isChecked();
    options.disk = !m_view->isColumnHidden(ProcessModel::Disk);
    options.network = !m_view->isColumnHidden(ProcessModel::Network);
    options.gpu = !m_view->isColumnHidden(ProcessModel::Gpu) || !m_view->isColumnHidden(ProcessModel::Npu);
    return options;
}

void ProcessesTab::saveState(QSettings& state) const
{
    state.setValue(QStringLiteral("processes/header3"), m_view->header()->saveState());
    state.setValue(QStringLiteral("processes/kernelThreads"), m_kernelThreads->isChecked());
}

void ProcessesTab::restoreExpansion(const QModelIndex& parent, int first, int last)
{
    for (int row = first; row <= last; ++row) {
        const QModelIndex index = m_proxy->index(row, 0, parent);
        if (!m_model->expanded(m_proxy->mapToSource(index)))
            continue;
        m_view->expand(index);
        restoreExpansion(index, 0, m_proxy->rowCount(index) - 1);
    }
}

void ProcessesTab::setSnapshot(const core::SnapshotPtr& snapshot)
{
    // When the selected row leaves, the view moves the selection to its
    // neighbour, and End task pressed once more would end that one. A
    // selection is of a process, not of a place in the list.
    const auto selected = m_model->idOf(current());
    m_model->setSnapshot(snapshot);
    if (selected.first != 0 && m_model->idOf(current()) != selected) {
        m_view->selectionModel()->clear();
        m_view->setCurrentIndex({});
    }
    QStringList parts{QStringLiteral("%1 processes").arg(m_model->processCount())};
    if (snapshot->system.cpu)
        parts << QStringLiteral("CPU %1").arg(format::percent(*snapshot->system.cpu));
    if (const auto& memory = snapshot->system.memory)
        parts << QStringLiteral("Memory %1 of %2")
                     .arg(format::gigabytes(memory->total - memory->available), format::gigabytes(memory->total));
    m_summary->setText(parts.join(QStringLiteral("  ·  ")));
    updateActions();
}

QModelIndex ProcessesTab::current() const
{
    return m_proxy->mapToSource(m_view->currentIndex());
}

void ProcessesTab::updateActions()
{
    const bool process = m_model->isProcess(current());
    for (QAction* action : {m_endTask, m_forceKill, m_endTree, m_suspend, m_resume, m_priority->menuAction()})
        action->setEnabled(process);
    m_service->setEnabled(core::serviceOf(m_model->cgroupOf(current())).has_value());
}

bool ProcessesTab::select(int pid)
{
    const QModelIndex source = m_model->indexOfPid(pid);
    if (!source.isValid())
        return false;
    m_filter->clear();
    const QModelIndex index = m_proxy->mapFromSource(source);
    m_view->setCurrentIndex(index);
    m_view->scrollTo(index, QAbstractItemView::PositionAtCenter); // expands what is above it
    m_view->setFocus();
    return true;
}

void ProcessesTab::act(int signal, Scope scope)
{
    const QModelIndex index = current();
    if (!m_model->isProcess(index))
        return;
    // On an app, a task is every process in it.
    const bool tree = scope == Tree || (scope == App && m_model->isApp(index));
    const QList<Target> targets = m_model->targets(index, tree);
    const QString guarded = signal == SIGCONT ? QString() : m_model->guardedAmong(targets);
    if (guarded.isEmpty()) {
        send(targets, signal);
        return;
    }
    const QString verb = signal == SIGSTOP ? QStringLiteral("Suspend") : QStringLiteral("End");
    m_bar->say(QStringLiteral("%1 %2? The session or the whole system depends on it and may go down with it.")
                   .arg(verb, guarded),
               {{QStringLiteral("%1 %2").arg(verb, guarded), [this, targets, signal] { send(targets, signal); }}},
               QStringLiteral("Cancel"));
}

void ProcessesTab::send(const QList<Target>& targets, int signal)
{
    emit signalRequested(targets, signal);
    if (signal == SIGTERM)
        QTimer::singleShot(5000, this, [this, targets] { checkEnded(targets); });
}

// End task asks; a process may decline. After five seconds the bar offers
// what cannot be declined.
void ProcessesTab::checkEnded(const QList<Target>& targets)
{
    QList<Target> left;
    for (const Target& target : targets)
        if (m_model->alive(target))
            left << target;
    if (left.isEmpty())
        return;
    const QString what = left.size() == 1
        ? QStringLiteral("%1 (%2) is").arg(left.first().name).arg(left.first().pid)
        : QStringLiteral("%1 and %2 more are").arg(left.first().name).arg(left.size() - 1);
    m_bar->say(QStringLiteral("%1 still running after End task.").arg(what),
               {{QStringLiteral("Force kill"), [this, left] { send(left, SIGKILL); }}});
}

void ProcessesTab::say(const QString& message)
{
    m_bar->say(message);
}

void ProcessesTab::signalsFailed(const QStringList& failures)
{
    if (failures.isEmpty())
        return;
    const QString more = failures.size() > 1 ? QStringLiteral(" (and %1 more)").arg(failures.size() - 1) : QString();
    const QString hint = m_admin ? QString() : QStringLiteral(" Other users' processes, and raising a priority, need admin mode.");
    m_bar->say(QStringLiteral("Not done: %1%2.%3").arg(failures.first(), more, hint));
}

void ProcessesTab::showRowMenu(const QPoint& at)
{
    if (!m_model->isProcess(current()))
        return;
    QMenu menu(this);
    menu.addActions({m_endTask, m_forceKill, m_endTree});
    menu.addSeparator();
    menu.addActions({m_suspend, m_resume});
    menu.addMenu(m_priority);
    menu.addSeparator();
    menu.addAction(m_service);
    menu.exec(m_view->viewport()->mapToGlobal(at));
}

void ProcessesTab::showHeaderMenu(const QPoint& at)
{
    QMenu menu(this);
    for (int column = 1; column < ProcessModel::ColumnCount; ++column) {
        QAction* action = menu.addAction(m_model->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString());
        action->setCheckable(true);
        action->setChecked(!m_view->isColumnHidden(column));
        connect(action, &QAction::toggled, this, [this, column](bool shown) {
            m_view->setColumnHidden(column, !shown);
            if (column == ProcessModel::Disk || column == ProcessModel::Network || column == ProcessModel::Gpu
                || column == ProcessModel::Npu)
                emit optionsChanged();
        });
    }
    menu.addSeparator();
    menu.addAction(m_kernelThreads);
    menu.exec(m_view->header()->mapToGlobal(at));
}

bool ProcessesTab::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (watched == m_filter && key->key() == Qt::Key_Escape) {
            m_filter->clear();
            m_view->setFocus();
            return true;
        }
        if (watched == m_filter && (key->key() == Qt::Key_Down || key->key() == Qt::Key_Return)) {
            m_view->setFocus();
            return true;
        }
        // Typing in the tree starts a filter.
        if (watched == m_view && !key->text().isEmpty() && key->text().at(0).isPrint()
            && !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
            && key->key() != Qt::Key_Space) {
            m_filter->setFocus();
            m_filter->setText(m_filter->text() + key->text());
            return true;
        }
    }
    if (m_firstRows && watched == m_view->viewport() && event->type() == QEvent::Paint && m_model->processCount() > 0) {
        m_firstRows = false;
        QTimer::singleShot(0, this, [] { bench::mark("rows"); });
    }
    return QWidget::eventFilter(watched, event);
}
