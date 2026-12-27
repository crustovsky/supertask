#include "graph.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

Graph::Graph(theme::Color color, QWidget* parent)
    : QWidget(parent)
    , m_color(color)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void Graph::setSeries(const core::History* solid, const core::History* dashed)
{
    m_solid = solid;
    m_dashed = dashed;
    update();
}

void Graph::setTop(double fixed, double floor)
{
    m_fixed = fixed;
    m_floor = floor;
}

void Graph::setCompact(bool compact)
{
    m_compact = compact;
}

void Graph::setCaption(const QString& caption)
{
    m_caption = caption;
    update();
}

// 1, 2 or 5 times a power of ten: a top the eye can read the scale from.
double Graph::top() const
{
    if (m_fixed > 0)
        return m_fixed;
    double most = m_floor;
    for (const core::History* history : {m_solid, m_dashed})
        if (history)
            most = std::max(most, history->max());
    if (most <= 0)
        return 1;
    const double power = std::pow(10.0, std::floor(std::log10(most)));
    for (const double step : {1.0, 2.0, 5.0})
        if (step * power >= most)
            return step * power;
    return 10 * power;
}

void Graph::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const QColor line = theme::color(m_color);
    QColor faint = line;
    faint.setAlphaF(0.18f);
    painter.fillRect(area, palette().color(QPalette::Base));
    if (!m_compact) {
        painter.setPen(faint);
        for (int i = 1; i < 4; ++i) {
            const qreal y = area.top() + area.height() * i / 4;
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }
        for (int i = 1; i < 6; ++i) {
            const qreal x = area.left() + area.width() * i / 6;
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
    }

    const double topValue = top();
    const qreal step = area.width() / (core::History::Capacity - 1);
    auto path = [&](const core::History& history) {
        QPainterPath p;
        const int count = history.size();
        for (int i = 0; i < count; ++i) {
            const qreal x = area.right() - step * (count - 1 - i);
            const qreal y = area.bottom() - area.height() * std::clamp((history.at(i) - m_bottom) / (topValue - m_bottom), 0.0, 1.0);
            i == 0 ? p.moveTo(x, y) : p.lineTo(x, y);
        }
        return p;
    };
    painter.setRenderHint(QPainter::Antialiasing);
    if (m_solid && m_solid->size() > 1) {
        const QPainterPath p = path(*m_solid);
        QPainterPath filled = p;
        filled.lineTo(area.right(), area.bottom());
        filled.lineTo(area.right() - step * (m_solid->size() - 1), area.bottom());
        filled.closeSubpath();
        painter.fillPath(filled, faint);
        painter.setPen(QPen(line, 1.2));
        painter.drawPath(p);
    }
    if (m_dashed && m_dashed->size() > 1) {
        painter.setPen(QPen(line, 1.2, Qt::DashLine));
        painter.drawPath(path(*m_dashed));
    }
    painter.setRenderHint(QPainter::Antialiasing, false);
    if (!m_caption.isEmpty()) {
        painter.setPen(theme::color(theme::Dim));
        // Smaller than the figures around the graph, and cut where
        // the graph ends: a caption never runs into its neighbour.
        QFont small = font();
        small.setPointSizeF(small.pointSizeF() * SmallText);
        painter.setFont(small);
        const QRectF room = area.adjusted(6, 3, -6, -3);
        painter.drawText(room, Qt::AlignLeft | Qt::AlignTop,
                         painter.fontMetrics().elidedText(m_caption, Qt::ElideRight, int(room.width())));
    }
    painter.setPen(line);
    painter.drawRect(area);
}
