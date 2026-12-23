// One graph: up to two lines over a history, newest at the right edge.
#pragma once

#include "core/history.h"
#include "theme.h"

#include <QWidget>

class Graph : public QWidget {
public:
    explicit Graph(theme::Color color, QWidget* parent = nullptr);

    void setColor(theme::Color color) { m_color = color; }
    // The second line is drawn dashed. The histories must outlive the next
    // paint; whoever owns them sets them again when they may have moved.
    void setSeries(const core::History* solid, const core::History* dashed = nullptr);
    // A fixed top (100 for percent), or 0 to fit the data, never below floor.
    void setTop(double fixed, double floor = 0);
    // No grid: for the small graphs of the device list and the core grid.
    void setCompact(bool compact);
    // A name in the corner, for a graph among several of a kind.
    void setCaption(const QString& caption);
    double top() const;

    QSize sizeHint() const override { return {300, 120}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    theme::Color m_color;
    const core::History* m_solid = nullptr;
    const core::History* m_dashed = nullptr;
    double m_fixed = 100;
    double m_floor = 0;
    bool m_compact = false;
    QString m_caption;
};
