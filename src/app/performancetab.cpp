#include "performancetab.h"

#include "format.h"
#include "graph.h"

#include <QAbstractButton>
#include <QGridLayout>
#include <QActionGroup>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QSettings>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

// A row of the device list. The graph and the text are children that let
// the mouse through, so the whole row is the button.
class CardButton : public QAbstractButton {
public:
    using QAbstractButton::QAbstractButton;
    QSize sizeHint() const override { return {230, 58}; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (!isChecked() && !underMouse())
            return;
        QPainter painter(this);
        QColor back = palette().color(QPalette::Highlight);
        back.setAlphaF(isChecked() ? 0.30f : 0.12f);
        painter.fillRect(rect(), back);
    }
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
};

// A label that gives way: its text is cut with an ellipsis when the window
// is narrower than it. A model name must not set the width of the window.
class ElidedLabel : public QLabel {
public:
    using QLabel::QLabel;
    QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.drawText(contentsRect(), int(alignment()), fontMetrics().elidedText(text(), Qt::ElideRight, contentsRect().width()));
    }
};

QString degrees(const std::optional<double>& value)
{
    return value ? QStringLiteral("%1 °C").arg(std::lround(*value)) : QString();
}

QString orBlank(const std::optional<double>& value, QString (*show)(double))
{
    return value ? show(*value) : QString();
}

} // namespace

PerformanceTab::PerformanceTab(core::PerfHistory* history, int refreshMs, QSettings& state, QWidget* parent)
    : QWidget(parent)
    , m_history(history)
    , m_selected(state.value(QStringLiteral("performance/device"), QStringLiteral("cpu")).toString())
    , m_shown(m_selected)
{
    auto* listHost = new QWidget;
    m_list = new QVBoxLayout(listHost);
    m_list->setContentsMargins(0, 0, 0, 0);
    m_list->setSpacing(0);
    m_list->addStretch(1);
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(listHost);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedWidth(250);

    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("title"));
    // Model names come from the hardware and are shown as they are.
    m_title->setTextFormat(Qt::PlainText);
    QFont big = m_title->font();
    big.setPointSizeF(big.pointSizeF() * 1.6);
    m_title->setFont(big);
    m_subtitle = new ElidedLabel(this);
    m_subtitle->setTextFormat(Qt::PlainText);
    m_subtitle->setAlignment(Qt::AlignRight | Qt::AlignBottom);
    // What the CPU graph shows, as on Windows: chosen from this button on
    // the line above the graph, or from a right-click on the graph itself.
    m_graphMenu = new QMenu(this);
    auto* choice = new QActionGroup(m_graphMenu);
    for (const bool cores : {false, true}) {
        QAction* action = m_graphMenu->addAction(cores ? QStringLiteral("Logical processors") : QStringLiteral("Overall utilisation"));
        action->setCheckable(true);
        choice->addAction(action);
        connect(action, &QAction::triggered, this, [this, cores] { setPerCore(cores); });
    }
    m_coreToggle = new QToolButton(this);
    m_coreToggle->setMenu(m_graphMenu);
    m_coreToggle->setPopupMode(QToolButton::InstantPopup);
    m_coreToggle->setAutoRaise(true);
    m_coreToggle->setToolTip(QStringLiteral("Change what the graph shows. Also on a right-click of the graph."));
    m_perCore = state.value(QStringLiteral("performance/cores"), true).toBool();
    m_scale = new QLabel(this);
    m_scale->setAlignment(Qt::AlignRight);
    m_span = new QLabel(QStringLiteral("%1 seconds").arg(core::History::Capacity * refreshMs / 1000), this);
    m_graph = new Graph(theme::GraphCpu, this);
    m_secondCaption = new QLabel(this);
    m_secondScale = new QLabel(this);
    m_secondScale->setAlignment(Qt::AlignRight);
    m_second = new Graph(theme::GraphDisk, this);
    m_second->setTop(0, 100 * 1024);
    m_coreBox = new QWidget(this);
    m_coreGrid = new QGridLayout(m_coreBox);
    m_coreGrid->setContentsMargins(0, 0, 0, 0);
    m_coreGrid->setSpacing(4);
    m_stats = new QLabel(this);
    m_stats->setTextFormat(Qt::RichText);
    m_stats->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_stats->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // As many figures to a line as fit (see setStats): the table never
    // asks for a width of its own.
    m_stats->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QPalette dim = palette();
    dim.setColor(QPalette::WindowText, theme::color(theme::Dim));
    for (QLabel* label : {m_subtitle, m_scale, m_span, m_secondCaption, m_secondScale})
        label->setPalette(dim);

    auto* head = new QHBoxLayout;
    head->addWidget(m_title);
    head->addWidget(m_subtitle, 1);
    auto* secondHead = new QHBoxLayout;
    secondHead->addWidget(m_secondCaption);
    secondHead->addWidget(m_secondScale, 1);
    auto* detail = new QVBoxLayout;
    detail->setContentsMargins(12, 10, 12, 10);
    detail->addLayout(head);
    auto* scaleRow = new QHBoxLayout;
    scaleRow->addWidget(m_coreToggle);
    scaleRow->addWidget(m_scale, 1);
    detail->addLayout(scaleRow);
    detail->addWidget(m_graph, 3);
    detail->addWidget(m_coreBox, 3);
    detail->addWidget(m_span);
    detail->addLayout(secondHead);
    detail->addWidget(m_second, 2);
    detail->addWidget(m_stats, 0);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(scroll);
    layout->addLayout(detail, 1);

    for (QWidget* graph : std::initializer_list<QWidget*>{m_graph, m_coreBox}) {
        graph->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(graph, &QWidget::customContextMenuRequested, this,
                [this, graph](const QPoint& at) { showGraphMenu(graph->mapToGlobal(at)); });
    }
    refresh();
    setPerCore(m_perCore);
}

void PerformanceTab::saveState(QSettings& state) const
{
    state.setValue(QStringLiteral("performance/device"), m_selected);
    state.setValue(QStringLiteral("performance/cores"), m_perCore);
}

std::vector<PerformanceTab::Device> PerformanceTab::devices() const
{
    const core::Performance& now = m_history->latest;
    std::vector<Device> list;
    list.push_back({QStringLiteral("cpu"), QStringLiteral("CPU"), theme::GraphCpu, &m_history->cpu,
                    orBlank(now.cpu.usage, format::percent)});
    QString memory;
    if (const auto& m = now.memory.info)
        memory = QStringLiteral("%1 of %2").arg(format::bytes(m->total - m->available), format::bytes(m->total));
    list.push_back({QStringLiteral("memory"), QStringLiteral("Memory"), theme::GraphMemory, &m_history->memory, memory});
    for (const core::DiskState& disk : now.disks) {
        const auto it = m_history->disks.find(disk.name);
        if (it != m_history->disks.end())
            list.push_back({QStringLiteral("disk:") + disk.name, QStringLiteral("Disk (%1)").arg(disk.name),
                            theme::GraphDisk, &it->second.active, orBlank(disk.active, format::percent)});
    }
    for (const core::NetState& net : now.nets) {
        const auto it = m_history->nets.find(net.name);
        if (it == m_history->nets.end())
            continue;
        QString value;
        if (net.receive && net.send)
            value = QStringLiteral("↓ %1  ↑ %2").arg(format::bitRate(*net.receive), format::bitRate(*net.send));
        // A network card fits its own traffic, never finer than 100 Kbps.
        list.push_back({QStringLiteral("net:") + net.name, net.name, theme::GraphNetwork, &it->second.receive, value, 0, 12500});
    }
    for (size_t i = 0; i < now.gpus.size(); ++i) {
        const core::GpuState& gpu = now.gpus[i];
        const auto it = m_history->gpus.find(gpu.name);
        if (it == m_history->gpus.end())
            continue;
        const QString title = now.gpus.size() > 1 ? QStringLiteral("GPU %1").arg(i) : QStringLiteral("GPU");
        list.push_back({QStringLiteral("gpu:") + gpu.name, title, theme::GraphGpu, &it->second.busy,
                        gpu.sleeping ? QStringLiteral("Sleeping") : orBlank(gpu.busy, format::percent)});
    }
    for (const core::NpuState& npu : now.npus) {
        const auto it = m_history->npus.find(npu.name);
        if (it == m_history->npus.end())
            continue;
        const bool usage = it->second.usage.size() > 0;
        QString value = npu.usage && !npu.sleeping ? format::percent(*npu.usage)
                        : npu.memory ? format::bytes(*npu.memory) : QString();
        if (npu.sleeping)
            value = value.isEmpty() ? QStringLiteral("Sleeping") : QStringLiteral("Sleeping  ·  %1").arg(value);
        list.push_back({QStringLiteral("npu:") + npu.name, QStringLiteral("NPU"), theme::GraphGpu,
                        usage ? &it->second.usage : &it->second.memory, value, usage ? 100.0 : 0.0, 64.0 * 1024 * 1024});
    }
    // One entry for every sensor: it follows the hottest and names it, in
    // no more room than the list has.
    if (const auto hottest = std::ranges::max_element(now.temps, {}, &core::TempState::celsius); hottest != now.temps.end())
        list.push_back({QStringLiteral("temps"), QStringLiteral("Temperatures"), theme::GraphTemperature, &m_history->hottest,
                        fontMetrics().elidedText(QStringLiteral("%1  %2").arg(degrees(hottest->celsius), hottest->name), Qt::ElideRight, 130)});
    return list;
}

void PerformanceTab::rebuildCards(const std::vector<Device>& devices)
{
    for (const Card& card : m_cards)
        delete card.button;
    m_cards.clear();
    for (const Device& device : devices) {
        auto* button = new CardButton(this);
        button->setCheckable(true);
        button->setAutoExclusive(true);
        auto* graph = new Graph(device.color, button);
        graph->setCompact(true);
        graph->setFixedSize(72, 42);
        graph->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* text = new QLabel(button);
        text->setTextFormat(Qt::RichText);
        text->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto* row = new QHBoxLayout(button);
        row->setContentsMargins(8, 8, 8, 8);
        row->addWidget(graph);
        row->addWidget(text, 1);
        m_list->insertWidget(m_list->count() - 1, button);
        connect(button, &QAbstractButton::clicked, this, [this, id = device.id] {
            m_selected = m_shown = id;
            showDetail();
        });
        m_cards.push_back({device.id, button, graph, text});
    }
}

void PerformanceTab::refresh()
{
    // Every graph is pointed anew below, so this is the one moment the
    // past of a device that left can go.
    for (const Card& card : m_cards)
        card.graph->setSeries(nullptr);
    for (Graph* graph : m_coreGraphs)
        graph->setSeries(nullptr);
    m_graph->setSeries(nullptr);
    m_second->setSeries(nullptr);
    m_history->prune();
    const std::vector<Device> list = devices();
    bool same = list.size() == m_cards.size();
    for (size_t i = 0; same && i < list.size(); ++i)
        same = list[i].id == m_cards[i].id;
    if (!same)
        rebuildCards(list);
    bool found = false;
    for (size_t i = 0; i < list.size(); ++i) {
        const Device& device = list[i];
        const Card& card = m_cards[i];
        card.graph->setTop(device.top, device.floor);
        card.graph->setSeries(device.history);
        card.text->setText(QStringLiteral("<b>%1</b><br><span style='color:%2'>%3</span>")
                               .arg(device.title.toHtmlEscaped(), theme::color(theme::Dim).name(),
                                    device.value.toHtmlEscaped()));
        card.button->setChecked(device.id == m_selected);
        found |= device.id == m_selected;
    }
    m_shown = m_selected;
    if (!found) {
        // The selected drive was unplugged. Or this is a sample from
        // before the tab opened, which lists no GPU: then the choice stands.
        m_shown = QStringLiteral("cpu");
        if (m_history->latest.detail)
            m_selected = m_shown;
        m_cards.front().button->setChecked(true);
    }
    showDetail();
}

void PerformanceTab::setStats(const QList<QPair<QString, QString>>& pairs)
{
    m_statPairs = pairs;
    layoutStats();
}

void PerformanceTab::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    layoutStats();
}

void PerformanceTab::layoutStats()
{
    // Name above value, up to four to a line and fewer in a narrow window.
    // A value that could not be read leaves its cell out.
    constexpr int Gap = 20;
    QFont large = m_stats->font();
    large.setPointSizeF(large.pointSizeF() * 1.2); // "font-size:large"
    const QFontMetrics small(m_stats->font()), big(large);
    std::vector<int> widths;
    for (const auto& [name, value] : m_statPairs)
        if (!value.isEmpty())
            widths.push_back(std::max(small.horizontalAdvance(name), big.horizontalAdvance(value)) + Gap);
    // Columns take the width of their widest cell, so the widest cells
    // decide how many fit.
    std::ranges::sort(widths, std::greater<>());
    int columns = 0;
    for (int used = 0; columns < 4 && columns < int(widths.size()); ++columns) {
        used += widths[size_t(columns)];
        if (columns && used > m_stats->width())
            break;
    }
    columns = std::max(1, columns);

    QString html = QStringLiteral("<table cellspacing='0' cellpadding='0'><tr>");
    int column = 0;
    for (const auto& [name, value] : m_statPairs) {
        if (value.isEmpty())
            continue;
        if (column && column % columns == 0)
            html += QStringLiteral("</tr><tr>");
        html += QStringLiteral("<td style='padding:5px %1px 5px 0'><span style='color:%2'>%3</span><br>"
                               "<span style='font-size:large'>%4</span></td>")
                    .arg(Gap)
                    .arg(theme::color(theme::Dim).name(), name.toHtmlEscaped(), value.toHtmlEscaped());
        ++column;
    }
    html += QStringLiteral("</tr></table>");
    if (html != m_stats->text())
        m_stats->setText(html);
}

void PerformanceTab::showGrid(const std::vector<std::pair<QString, const core::History*>>& graphs, theme::Color color,
                              bool captions)
{
    m_coreBox->setVisible(!graphs.empty());
    if (m_coreGraphs.size() != graphs.size() || m_gridCaptions != captions) {
        qDeleteAll(m_coreGraphs);
        m_coreGraphs.clear();
        m_gridCaptions = captions;
        // Engines and sensors stand side by side, four to a line at most
        // and the lines even; cores fill a block.
        const int count = int(graphs.size()), lines = (count + 3) / 4;
        const int columns = captions ? (count + lines - 1) / std::max(1, lines)
                                     : std::max(1, int(std::ceil(std::sqrt(double(count) * 1.6))));
        for (size_t i = 0; i < graphs.size(); ++i) {
            auto* graph = new Graph(color, m_coreBox);
            graph->setCompact(true);
            graph->setTop(100);
            m_coreGrid->addWidget(graph, int(i) / columns, int(i) % columns);
            m_coreGraphs.push_back(graph);
        }
    }
    for (size_t i = 0; i < graphs.size(); ++i) {
        m_coreGraphs[i]->setColor(color);
        m_coreGraphs[i]->setSeries(graphs[i].second);
        m_coreGraphs[i]->setToolTip(QStringLiteral("<qt>%1</qt>").arg(graphs[i].first.toHtmlEscaped()));
        m_coreGraphs[i]->setCaption(captions ? graphs[i].first : QString());
    }
}

void PerformanceTab::showGraphMenu(const QPoint& globalAt)
{
    if (m_shown == QLatin1String("cpu"))
        m_graphMenu->exec(globalAt);
}

void PerformanceTab::setPerCore(bool perCore)
{
    m_perCore = perCore;
    const QList<QAction*> choices = m_graphMenu->actions();
    choices.at(0)->setChecked(!perCore);
    choices.at(1)->setChecked(perCore);
    m_coreToggle->setText(choices.at(perCore ? 1 : 0)->text());
    showDetail();
}

void PerformanceTab::showGpu(const QString& name)
{
    const core::Performance& now = m_history->latest;
    const auto history = m_history->gpus.find(name);
    for (const core::GpuState& g : now.gpus) {
        if (g.name != name)
            continue;
        const qsizetype index = &g - now.gpus.data();
        m_title->setText(now.gpus.size() > 1 ? QStringLiteral("GPU %1").arg(index) : QStringLiteral("GPU"));
        m_subtitle->setText(g.model.isEmpty() ? g.driver : g.model);
        if (history != m_history->gpus.end()) {
            m_graph->setSeries(&history->second.busy);
            std::vector<std::pair<QString, const core::History*>> engines;
            if (!g.sleeping)
                for (const auto& [engine, past] : history->second.engines)
                    engines.emplace_back(engine, &past);
            showGrid(engines, theme::GraphGpu, true);
        }
        if (g.sleeping) {
            // Asking a sleeping GPU anything wakes it, so nothing is asked.
            m_scale->setText(QStringLiteral("Sleeping"));
            setStats({{QStringLiteral("State"), QStringLiteral("Sleeping")}, {QStringLiteral("Driver"), g.driver}});
            return;
        }
        auto of = [](const std::optional<quint64>& used, const std::optional<quint64>& total) {
            return used && total ? QStringLiteral("%1 of %2").arg(format::bytes(*used), format::bytes(*total)) : QString();
        };
        QString watts, clock;
        if (const std::optional<double> power = g.watts)
            watts = QStringLiteral("%1 W").arg(*power, 0, 'f', 1);
        if (const std::optional<double> mhz = g.mhz)
            clock = QStringLiteral("%1 MHz").arg(std::lround(*mhz));
        m_scale->setText(QStringLiteral("% utilisation, and below it each engine  100%"));
        setStats({{QStringLiteral("Utilisation"), orBlank(g.busy, format::percent)},
                                {QStringLiteral("Dedicated memory"), of(g.vramUsed, g.vramTotal)},
                                {QStringLiteral("Shared memory"), of(g.sharedUsed, g.sharedTotal)},
                                {QStringLiteral("Temperature"), degrees(g.temperature)},
                                {QStringLiteral("Power"), watts},
                                {QStringLiteral("Clock"), clock},
                                {QStringLiteral("Driver"), g.driver}});
    }
}

void PerformanceTab::showNpu(const QString& name)
{
    const core::Performance& now = m_history->latest;
    const auto history = m_history->npus.find(name);
    for (const core::NpuState& n : now.npus) {
        if (n.name != name)
            continue;
        m_title->setText(QStringLiteral("NPU"));
        m_subtitle->setText(n.model);
        // Utilisation where there is a figure for it (the SMU's on an AMD
        // APU, or a driver's engine time); otherwise the memory held.
        const bool usage = history != m_history->npus.end() && history->second.usage.size() > 0;
        if (history != m_history->npus.end()) {
            // Memory comes in powers of two; so does the top of its graph.
            double top = 64.0 * 1024 * 1024;
            while (top < history->second.memory.max())
                top *= 2;
            m_graph->setTop(usage ? 100 : top);
            m_graph->setSeries(usage ? &history->second.usage : &history->second.memory);
        }
        m_scale->setText(usage ? QStringLiteral("% utilisation  100%")
                               : QStringLiteral("Memory held by its clients  %1").arg(format::bytes(quint64(m_graph->top()))));
        QString held, watts, clock;
        if (const std::optional<quint64> memory = n.memory)
            held = format::bytes(*memory);
        if (const std::optional<double> power = n.watts)
            watts = QStringLiteral("%1 W").arg(*power, 0, 'f', 1);
        if (const std::optional<double> mhz = n.mhz)
            clock = QStringLiteral("%1 MHz").arg(std::lround(*mhz));
        setStats({{QStringLiteral("State"), n.sleeping ? QStringLiteral("Sleeping") : QStringLiteral("Active")},
                                {QStringLiteral("Utilisation"), orBlank(n.usage, format::percent)},
                                {QStringLiteral("Memory in use"), held},
                                {QStringLiteral("Power"), watts},
                                {QStringLiteral("Clock"), clock}});
    }
}

void PerformanceTab::showTemperatures()
{
    m_title->setText(QStringLiteral("Temperatures"));
    m_subtitle->clear();
    m_scale->setText(QStringLiteral("Every graph runs from 0 to 100 °C"));
    // A graph for each sensor, its reading first in the caption: what is
    // cut in a narrow graph is the end of the name. One that was not read
    // this time (its device sleeps) keeps its past and says so.
    std::vector<std::pair<QString, const core::History*>> sensors;
    for (const auto& [name, past] : m_history->temps) {
        const auto& now = m_history->latest.temps;
        const auto read = std::ranges::find(now, name, &core::TempState::name);
        sensors.emplace_back(QStringLiteral("%1  %2").arg(read != now.end() ? degrees(read->celsius) : QStringLiteral("Sleeping"), name),
                             &past);
    }
    showGrid(sensors, theme::GraphTemperature, true);
    setStats({});
}

void PerformanceTab::showDetail()
{
    const core::Performance& now = m_history->latest;
    const bool cpu = m_shown == QLatin1String("cpu");
    const bool disk = m_shown.startsWith(QLatin1String("disk:"));
    const bool net = m_shown.startsWith(QLatin1String("net:"));
    const bool gpu = m_shown.startsWith(QLatin1String("gpu:"));
    const bool npu = m_shown.startsWith(QLatin1String("npu:"));
    const bool temps = m_shown == QLatin1String("temps");
    const QString name = m_shown.section(QLatin1Char(':'), 1, -1); // a PCI address has colons of its own
    m_coreToggle->setVisible(cpu);
    std::vector<std::pair<QString, const core::History*>> cores;
    if (cpu && m_perCore)
        for (size_t i = 0; i < m_history->cores.size(); ++i)
            cores.emplace_back(QStringLiteral("CPU %1").arg(i), &m_history->cores[i]);
    m_graph->setVisible(cores.empty() && !temps);
    if (!gpu && !temps)
        showGrid(cores, theme::GraphCpu, false);
    for (QWidget* widget : std::initializer_list<QWidget*>{m_secondCaption, m_secondScale, m_second})
        widget->setVisible(disk);
    m_graph->setTop(100);
    m_graph->setColor(cpu ? theme::GraphCpu : disk ? theme::GraphDisk : net ? theme::GraphNetwork
                          : gpu || npu ? theme::GraphGpu : theme::GraphMemory);

    if (cpu) {
        const core::CpuState& c = now.cpu;
        m_title->setText(QStringLiteral("CPU"));
        m_subtitle->setText(c.model);
        m_scale->setText(QStringLiteral("% utilisation  100%"));
        m_graph->setSeries(&m_history->cpu);
        setStats({
            {QStringLiteral("Utilisation"), orBlank(c.usage, format::percent)},
            {QStringLiteral("Speed"), c.mhz ? QStringLiteral("%1 GHz").arg(*c.mhz / 1000.0, 0, 'f', 2) : QString()},
            {QStringLiteral("Temperature"), degrees(c.temperature)},
            {QStringLiteral("Logical processors"), c.cores.empty() ? QString() : QString::number(c.cores.size())},
            {QStringLiteral("Load (1, 5, 15 min)"),
             c.load ? QStringLiteral("%1  %2  %3").arg(c.load->one, 0, 'f', 2).arg(c.load->five, 0, 'f', 2).arg(c.load->fifteen, 0, 'f', 2)
                    : QString()},
            {QStringLiteral("Up time"), c.uptime ? format::duration(*c.uptime) : QString()},
        });
    } else if (m_shown == QLatin1String("memory")) {
        m_title->setText(QStringLiteral("Memory"));
        m_graph->setSeries(&m_history->memory);
        m_scale->setText(QStringLiteral("In use  100%"));
        QList<QPair<QString, QString>> pairs;
        if (const auto& m = now.memory.info) {
            m_subtitle->setText(format::bytes(m->total));
            pairs = {{QStringLiteral("In use"), format::bytes(m->total - m->available)},
                     {QStringLiteral("Available"), format::bytes(m->available)},
                     {QStringLiteral("Cached"), format::bytes(m->cached)},
                     {QStringLiteral("Swap"), m->swapTotal ? QStringLiteral("%1 of %2").arg(format::bytes(m->swapTotal - m->swapFree),
                                                                                             format::bytes(m->swapTotal))
                                                           : QString()}};
        }
        if (const auto& z = now.memory.zram; z && z->stored)
            pairs << qMakePair(QStringLiteral("Zram"), QStringLiteral("%1 held in %2").arg(format::bytes(z->stored), format::bytes(z->used)));
        setStats(pairs);
    } else if (disk || net) {
        m_title->setText(disk ? QStringLiteral("Disk (%1)").arg(name) : name);
    } else if (gpu || npu) {
        gpu ? showGpu(name) : showNpu(name);
    } else if (temps) {
        showTemperatures();
    }
    m_graph->update();

    if (disk) {
        const auto history = m_history->disks.find(name);
        if (history == m_history->disks.end())
            return;
        m_graph->setSeries(&history->second.active);
        m_second->setSeries(&history->second.read, &history->second.write);
        m_scale->setText(QStringLiteral("Active time  100%"));
        m_secondCaption->setText(QStringLiteral("Transfer rate: read (solid), write (dashed)"));
        m_secondScale->setText(format::byteRate(m_second->top()));
        for (const core::DiskState& d : now.disks) {
            if (d.name != name)
                continue;
            m_subtitle->setText(d.model);
            setStats({{QStringLiteral("Active time"), orBlank(d.active, format::percent)},
                                    {QStringLiteral("Read"), orBlank(d.read, format::byteRate)},
                                    {QStringLiteral("Write"), orBlank(d.write, format::byteRate)},
                                    {QStringLiteral("Temperature"), degrees(d.temperature)},
                                    {QStringLiteral("Capacity"), d.size ? format::bytes(d.size) : QString()}});
        }
    } else if (net) {
        const auto history = m_history->nets.find(name);
        if (history == m_history->nets.end())
            return;
        m_graph->setTop(0, 12500); // never finer than 100 Kbps
        m_graph->setSeries(&history->second.receive, &history->second.send);
        m_scale->setText(QStringLiteral("Receive (solid), send (dashed)  %1").arg(format::bitRate(m_graph->top())));
        for (const core::NetState& n : now.nets) {
            if (n.name != name)
                continue;
            m_subtitle->setText(n.state == QLatin1String("unknown") ? QString() : n.state);
            setStats({{QStringLiteral("Receive"), orBlank(n.receive, format::bitRate)},
                                    {QStringLiteral("Send"), orBlank(n.send, format::bitRate)},
                                    {QStringLiteral("Link speed"), n.mbps ? QStringLiteral("%1 Mbps").arg(*n.mbps) : QString()}});
        }
    }
}
