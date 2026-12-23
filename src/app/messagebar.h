// Confirmations and errors appear in a bar inside the window, never in a
// dialog of their own.
#pragma once

#include <QFrame>
#include <QList>

#include <functional>

class QHBoxLayout;
class QLabel;

class MessageBar : public QFrame {
    Q_OBJECT
public:
    struct Choice {
        QString label;
        std::function<void()> run;
    };

    explicit MessageBar(QWidget* parent = nullptr);

    // Replaces whatever the bar said. Every choice closes the bar; one more
    // button, labelled dismiss, only closes it.
    void say(const QString& text, const QList<Choice>& choices = {}, const QString& dismiss = QStringLiteral("Dismiss"));

private:
    QLabel* m_text;
    QHBoxLayout* m_buttons;
};
