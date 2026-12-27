// The Performance tab: a list of devices with small graphs on the left, the
// selected one large on the right. It owns no numbers; it draws the
// history the window keeps.
#pragma once

#include "core/history.h"
#include "theme.h"

#include <QWidget>

#include <vector>

class Graph;
class QAbstractButton;
class QGridLayout;
class QLabel;
class QMenu;
class QScrollArea;
class QSettings;
class QToolButton;
class QVBoxLayout;

class PerformanceTab : public QWidget {
    Q_OBJECT
public:
    PerformanceTab(core::PerfHistory* history, int refreshMs, QSettings& state, QWidget* parent = nullptr);

    // The history has a new sample.
    void refresh();
    void saveState(QSettings& state) const;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    struct Device {
        QString id; // "cpu", "memory", "disk:nvme0n1", "net:wlan0", "temps"
        QString title;
        theme::Color color;
        const core::History* history;
        QString value;
        double top = 100; // 0 fits the data, never below floor
        double floor = 0;
        double bottom = 0; // what the lower edge stands for
    };
    struct Card {
        QString id;
        QAbstractButton* button;
        Graph* graph;
        QLabel* text;
    };

    std::vector<Device> devices() const;
    void rebuildCards(const std::vector<Device>& devices);
    void showDetail();
    // A grid of small graphs below or in place of the large one: the
    // cores of the CPU, the engines of a GPU, the temperature sensors.
    void showGrid(const std::vector<std::pair<QString, const core::History*>>& graphs, theme::Color color, bool captions,
                  double bottom = 0);
    void showGraphMenu(const QPoint& globalAt);
    void setPerCore(bool perCore);
    void showGpu(const QString& name);
    void showNpu(const QString& name);
    void showTemperatures();
    void fillSensorMenu();
    // The figures below the graphs, as names and values.
    void setStats(const QList<QPair<QString, QString>>& pairs);
    void layoutStats();

    core::PerfHistory* m_history;
    QString m_selected;
    QString m_shown; // m_selected, or the CPU while that device is not listed
    bool m_gridCaptions = false;
    std::vector<Card> m_cards;
    QVBoxLayout* m_list;
    QLabel* m_title;
    QLabel* m_subtitle;
    QLabel* m_scale;
    QLabel* m_span;
    Graph* m_graph;
    QLabel* m_secondCaption;
    QLabel* m_secondScale;
    Graph* m_second;
    QWidget* m_coreBox;
    QGridLayout* m_coreGrid;
    std::vector<Graph*> m_coreGraphs;
    QToolButton* m_coreToggle; // names the choice and opens m_graphMenu
    QMenu* m_graphMenu;
    bool m_perCore = true;
    QMenu* m_sensorMenu;
    QFont m_small; // SmallText of the window's font
    int m_cardText = 0; // the widest text the list has shown
    QScrollArea* m_scroll;
    QStringList m_hiddenSensors; // by name; a sensor not yet seen is on
    QLabel* m_stats;
    QList<QPair<QString, QString>> m_statPairs;
};
