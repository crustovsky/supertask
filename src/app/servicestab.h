// The Services tab: every systemd service of the system and of the user,
// with what it is doing, and the five things one does to a service.
#pragma once

#include "core/services.h"

#include <QAbstractTableModel>
#include <QWidget>

class MessageBar;
class QAction;
class QLabel;
class QLineEdit;
class QMenu;
class QSettings;
class QSortFilterProxyModel;
class QTreeView;

// Refreshed in place by (scope, name), like the process tree: rows are
// added, removed and changed, and the selection stays where it is.
class ServiceModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Name, Description, State, Enabled, Scope, Pid, Memory, ColumnCount };
    using QAbstractTableModel::QAbstractTableModel;

    void setServices(std::vector<core::Service> services);
    const core::Service& at(int row) const { return m_services[size_t(row)]; }
    int rowOf(const QString& name, bool user) const;

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    std::vector<core::Service> m_services;
};

class ServicesTab : public QWidget {
    Q_OBJECT
public:
    explicit ServicesTab(QSettings& state, QWidget* parent = nullptr);

    void setServices(const std::vector<core::Service>& services);
    void saveState(QSettings& state) const;
    void say(const QString& message);
    // False when there is no such service.
    bool select(const QString& name, bool user);

signals:
    void actionRequested(bool user, const QString& unit, const QString& verb);
    void goToProcess(int pid);

private:
    const core::Service* current() const;
    void updateActions();
    void showMenu(const QPoint& at);
    void summarise();

    ServiceModel* m_model;
    QSortFilterProxyModel* m_proxy;
    QTreeView* m_view;
    QLineEdit* m_filter;
    QLabel* m_summary;
    QMenu* m_kinds[3] = {}; // State, Enabled, Scope: a checkable action per kind
    MessageBar* m_bar;
    QAction* m_start;
    QAction* m_stop;
    QAction* m_restart;
    QAction* m_enable;
    QAction* m_disable;
    QAction* m_process;
};
