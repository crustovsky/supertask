#include "navrail.h"

#include "theme.h"

#include <QAbstractButton>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>

#include <cmath>

namespace {

class NavButton : public QAbstractButton {
public:
    NavButton(NavRail::Icon icon, QWidget* parent)
        : QAbstractButton(parent)
        , m_icon(icon)
    {
        setCheckable(true);
        setAutoExclusive(icon != NavRail::Admin);
        setFocusPolicy(Qt::TabFocus);
    }
    QSize sizeHint() const override { return {48, 44}; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor accent = palette().color(QPalette::Highlight);
        if (isChecked() || underMouse() || hasFocus()) {
            QColor back = accent;
            back.setAlphaF(isChecked() ? 0.25f : 0.12f);
            painter.setPen(Qt::NoPen);
            painter.setBrush(back);
            painter.drawRoundedRect(QRectF(rect()).adjusted(4, 2, -4, -2), 5, 5);
        }
        if (isChecked()) { // the mark of the open page
            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            painter.drawRoundedRect(QRectF(4, height() / 2.0 - 8, 3, 16), 1.5, 1.5);
        }

        // Every icon is drawn in a 20 by 20 box in the middle.
        painter.translate(width() / 2.0 - 10, height() / 2.0 - 10);
        painter.setPen(QPen(palette().color(QPalette::WindowText), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        switch (m_icon) {
        case NavRail::Processes: // four tiles: apps
            for (const QPointF corner : {QPointF(2, 2), QPointF(11, 2), QPointF(2, 11), QPointF(11, 11)})
                painter.drawRoundedRect(QRectF(corner, QSizeF(7, 7)), 1.5, 1.5);
            break;
        case NavRail::Performance: { // a graph in its frame
            painter.drawRoundedRect(QRectF(1.5, 2.5, 17, 15), 2, 2);
            QPainterPath pulse(QPointF(1.5, 11));
            for (const QPointF point : {QPointF(6, 11), QPointF(8, 6.5), QPointF(11, 14), QPointF(13, 10), QPointF(18.5, 10)})
                pulse.lineTo(point);
            painter.drawPath(pulse);
            break;
        }
        case NavRail::Services: { // a cog
            painter.drawEllipse(QPointF(10, 10), 2.6, 2.6);
            QPainterPath cog;
            for (int tooth = 0; tooth < 8; ++tooth) {
                const qreal angle = tooth * 0.785398;
                for (const auto& [radius, turn] : {std::pair(5.4, -0.22), std::pair(8.0, -0.14), std::pair(8.0, 0.14), std::pair(5.4, 0.22)}) {
                    const QPointF point(10 + radius * std::cos(angle + turn), 10 + radius * std::sin(angle + turn));
                    cog.elementCount() ? cog.lineTo(point) : cog.moveTo(point);
                }
            }
            cog.closeSubpath();
            painter.drawPath(cog);
            break;
        }
        case NavRail::Admin: { // a shield, filled while admin mode is on
            QPainterPath shield(QPointF(10, 1.5));
            shield.lineTo(17, 4.5);
            shield.lineTo(17, 9.5);
            shield.cubicTo(17, 14, 14, 17, 10, 18.5);
            shield.cubicTo(6, 17, 3, 14, 3, 9.5);
            shield.lineTo(3, 4.5);
            shield.closeSubpath();
            if (isChecked())
                painter.setBrush(theme::color(theme::Danger));
            painter.drawPath(shield);
            break;
        }
        }
    }
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }

private:
    NavRail::Icon m_icon;
};

} // namespace

NavRail::NavRail(QWidget* parent)
    : QWidget(parent)
    , m_layout(new QVBoxLayout(this))
{
    m_layout->setContentsMargins(0, 6, 0, 6);
    m_layout->setSpacing(2);
    m_layout->addStretch(1);
    setFixedWidth(48);
}

void NavRail::addPage(Icon icon, const QString& name)
{
    auto* button = new NavButton(icon, this);
    button->setToolTip(name);
    button->setAccessibleName(name);
    const int page = int(m_buttons.size());
    m_buttons << button;
    m_layout->insertWidget(page, button);
    connect(button, &QAbstractButton::clicked, this, [this, page] { emit selected(page); });
    if (page == 0)
        button->setChecked(true);
}

void NavRail::setCurrent(int page)
{
    if (page < 0 || page >= m_buttons.size() || page == current())
        return;
    m_buttons[page]->setChecked(true);
    emit selected(page);
}

int NavRail::current() const
{
    for (int page = 0; page < m_buttons.size(); ++page)
        if (m_buttons[page]->isChecked())
            return page;
    return 0;
}

void NavRail::addAdminSwitch(const QString& name)
{
    m_admin = new NavButton(Admin, this);
    m_admin->setToolTip(name);
    m_admin->setAccessibleName(name);
    m_layout->addWidget(m_admin);
    // The button shows what is, not what was asked for: it turns on when
    // the helper answers, which may be a password prompt later, or never.
    connect(m_admin, &QAbstractButton::clicked, this, [this](bool on) {
        m_admin->setChecked(!on);
        emit adminRequested(on);
    });
}

void NavRail::setAdmin(bool on)
{
    if (m_admin)
        m_admin->setChecked(on);
    update();
}

void NavRail::paintEvent(QPaintEvent*)
{
    if (!m_admin || !m_admin->isChecked())
        return;
    QPainter painter(this);
    QColor tint = theme::color(theme::Danger);
    tint.setAlphaF(0.22f);
    painter.fillRect(rect(), tint);
    painter.fillRect(QRect(width() - 2, 0, 2, height()), theme::color(theme::Danger));
}
