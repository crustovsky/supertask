// The one toplevel window. It owns the worker thread and decides when a
// sample is taken: never while hidden, never while Ctrl is held.
#pragma once

#include "config.h"
#include "core/history.h"
#include "core/snapshot.h"
#include "worker.h"

#include <QMainWindow>
#include <QSettings>
#include <QThread>
#include <QTimer>

class MessageBar;
class PerformanceTab;
class ProcessesTab;
class ServicesTab;
class NavRail;
class QStackedWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const Config& config);
    ~MainWindow() override;

    void comeForward();
    // What concerns the window and not one tab: it shows above every tab.
    void say(const QString& message);

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void requestSample();
    void onSampled(const core::SnapshotPtr& snapshot);
    bool paused() const;
    Request request() const;
    void openPage(int page);
    void onAdminChanged(bool on, const QString& problem);

    QSettings m_state;
    QThread m_thread;
    Worker* m_worker;
    NavRail* m_nav;
    QStackedWidget* m_pages;
    MessageBar* m_bar;
    ProcessesTab* m_processes;
    PerformanceTab* m_performance = nullptr;
    ServicesTab* m_services = nullptr;
    std::pair<QString, bool> m_wantedService; // to select once the list has it
    int m_wantedPid = 0;
    core::PerfHistory m_history;
    int m_refreshMs;
    QTimer m_timer;
    int m_samples = 0;
    bool m_pending = false;
    bool m_painted = false;
};
