// The pages of the Performance tab that are a device's own: a GPU, the
// NPU, the temperature sensors. The rest of the tab is performancetab.cpp.
#include "performancetab.h"

#include "format.h"
#include "graph.h"

#include <QLabel>
#include <QMenu>

#include <algorithm>
#include <cmath>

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
        setStats({{QStringLiteral("Utilisation"), format::orBlank(g.busy, format::percent)},
                                {QStringLiteral("Dedicated memory"), of(g.vramUsed, g.vramTotal)},
                                {QStringLiteral("Shared memory"), of(g.sharedUsed, g.sharedTotal)},
                                {QStringLiteral("Temperature"), format::degrees(g.temperature)},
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
                                {QStringLiteral("Utilisation"), format::orBlank(n.usage, format::percent)},
                                {QStringLiteral("Memory in use"), held},
                                {QStringLiteral("Power"), watts},
                                {QStringLiteral("Clock"), clock}});
    }
}

void PerformanceTab::showTemperatures()
{
    m_title->setText(QStringLiteral("Temperatures"));
    m_subtitle->clear();
    // A graph for each sensor that is switched on, its reading first in
    // the caption: what is cut in a narrow graph is the end of the name.
    // One that was not read this time (its device sleeps) keeps its past
    // and says so.
    std::vector<std::pair<QString, const core::History*>> sensors;
    for (const auto& [name, past] : m_history->temps) {
        if (m_hiddenSensors.contains(name))
            continue;
        const auto& now = m_history->latest.temps;
        const auto read = std::ranges::find(now, name, &core::TempState::name);
        sensors.emplace_back(QStringLiteral("%1  %2").arg(read != now.end() ? format::degrees(read->celsius) : QStringLiteral("Sleeping"), name),
                             &past);
    }
    m_scale->setText(sensors.empty() ? QStringLiteral("Every sensor is switched off")
                                     : QStringLiteral("Every graph runs from 20 to 100 °C"));
    showGrid(sensors, theme::GraphTemperature, true, 20);
    setStats({});
}

void PerformanceTab::fillSensorMenu()
{
    // Made when it opens: the sensors are known only once a sample has them.
    m_sensorMenu->clear();
    for (const auto& [name, past] : m_history->temps) {
        QAction* action = m_sensorMenu->addAction(QString(name).replace(QLatin1Char('&'), QLatin1String("&&")));
        action->setCheckable(true);
        action->setChecked(!m_hiddenSensors.contains(name));
        connect(action, &QAction::toggled, this, [this, name](bool on) {
            m_hiddenSensors.removeAll(name);
            if (!on)
                m_hiddenSensors.append(name);
            refresh();
        });
    }
}
