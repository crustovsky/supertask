#include "messagebar.h"

#include "theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

MessageBar::MessageBar(QWidget* parent)
    : QFrame(parent)
    , m_text(new QLabel(this))
    , m_buttons(new QHBoxLayout)
{
    QPalette p = palette();
    p.setColor(QPalette::Window, theme::color(theme::Bar));
    p.setColor(QPalette::WindowText, theme::color(theme::BarText));
    setPalette(p);
    setAutoFillBackground(true);
    // Process and unit names end up here. They are words, never markup.
    m_text->setTextFormat(Qt::PlainText);
    m_text->setWordWrap(true);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 6, 10, 6);
    layout->addWidget(m_text, 1);
    layout->addLayout(m_buttons);
    hide();
}

void MessageBar::say(const QString& text, const QList<Choice>& choices, const QString& dismiss)
{
    while (QLayoutItem* item = m_buttons->takeAt(0)) {
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }
    m_text->setText(text);
    for (const Choice& choice : choices) {
        auto* button = new QPushButton(choice.label, this);
        connect(button, &QPushButton::clicked, this, [this, run = choice.run] {
            hide();
            run();
        });
        m_buttons->addWidget(button);
    }
    auto* close = new QPushButton(dismiss, this);
    connect(close, &QPushButton::clicked, this, &QWidget::hide);
    m_buttons->addWidget(close);
    show();
}
