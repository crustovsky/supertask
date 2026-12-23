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
    enum Icon { Processes, Performance, Services, Admin };

    explicit NavRail(QWidget* parent = nullptr);

    // Pages are numbered in the order they are added.
    void addPage(Icon icon, const QString& name);
    void setCurrent(int page);
    int current() const;

    // The switch for admin mode, at the bottom, apart from the pages. While
    // it is on the whole rail takes the danger colour: nobody should have
    // to wonder whether the window can reach every process.
    void addAdminSwitch(const QString& name);
    void setAdmin(bool on);

signals:
    void selected(int page);
    void adminRequested(bool on);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVBoxLayout* m_layout;
    QList<QAbstractButton*> m_buttons;
    QAbstractButton* m_admin = nullptr;
};
