// The Processes tab: filter, tree, the End task button and its bar.
#pragma once

#include "core/sampler.h"
#include "core/snapshot.h"
#include "worker.h"

#include <QWidget>

class MessageBar;
class ProcessModel;
class QAction;
class QLabel;
class QLineEdit;
class QMenu;
class QSettings;
class QSortFilterProxyModel;
class QToolButton;
class QTreeView;

class ProcessesTab : public QWidget {
    Q_OBJECT
public:
    explicit ProcessesTab(QSettings& state, QWidget* parent = nullptr);

    void setSnapshot(const core::SnapshotPtr& snapshot);
    core::SampleOptions sampleOptions() const;
    void saveState(QSettings& state) const;
    void say(const QString& message);
    void signalsFailed(const QStringList& failures);
    void setAdmin(bool on) { m_admin = on; }
    void restoreExpansion(const QModelIndex& parent, int first, int last);
    // False when no such process is listed.
    bool select(int pid);

signals:
    void signalRequested(const QList<Target>& targets, int signal);
    void niceRequested(const QList<Target>& targets, int nice);
    void goToService(const QString& unit, bool user);
    // What a sample must hold has changed: take one now.
    void optionsChanged();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum Scope { Row, App, Tree };

    QModelIndex current() const;
    void act(int signal, Scope scope);
    void send(const QList<Target>& targets, int signal);
    void checkEnded(const QList<Target>& targets);
    void updateActions();
    void showHeaderMenu(const QPoint& at);
    void showRowMenu(const QPoint& at);

    ProcessModel* m_model;
    QSortFilterProxyModel* m_proxy;
    QTreeView* m_view;
    QLineEdit* m_filter;
    QToolButton* m_end;
    QLabel* m_summary;
    MessageBar* m_bar;
    QAction* m_endTask;
    QAction* m_forceKill;
    QAction* m_endTree;
    QAction* m_suspend;
    QAction* m_resume;
    QAction* m_kernelThreads;
    QAction* m_service;
    QMenu* m_priority;
    bool m_admin = false;
    bool m_firstRows = true;
};
