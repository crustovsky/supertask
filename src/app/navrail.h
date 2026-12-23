// The pages of the window, chosen from a narrow rail on the left: icons
// only, the name in a tooltip, as in the Windows task manager. The icons
// are drawn here in the text colour, so they follow the theme and need no
// icon theme to be installed.
#pragma once

#include <QWidget>

class QAbstractButton;
class QVBoxLayout;

class NavRail : public QWidget {
    Q_OBJECT
public:
    enum Icon { Processes, Performance };

    explicit NavRail(QWidget* parent = nullptr);

    // Pages are numbered in the order they are added.
    void addPage(Icon icon, const QString& name);
    void setCurrent(int page);
    int current() const;

signals:
    void selected(int page);

private:
    QVBoxLayout* m_layout;
    QList<QAbstractButton*> m_buttons;
};
