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
class QSettings;
class QToolButton;
class QVBoxLayout;

class PerformanceTab : public QWidget {
    Q_OBJECT
public:
    PerformanceTab(const core::PerfHistory* history, int refreshMs, QSettings& state, QWidget* parent = nullptr);

    // The history has a new sample.
    void refresh();
    void saveState(QSettings& state) const;

private:
    struct Device {
        QString id; // "cpu", "memory", "disk:nvme0n1", "net:wlan0"
        QString title;
        theme::Color color;
        const core::History* history;
        QString value;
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
    void showCores(bool grid);
    static QString stats(const QList<QPair<QString, QString>>& pairs);

    const core::PerfHistory* m_history;
    QString m_selected;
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
    QToolButton* m_coreToggle;
    QLabel* m_stats;
};
