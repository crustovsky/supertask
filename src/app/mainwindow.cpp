#include "mainwindow.h"

#include "bench.h"
#include "messagebar.h"
#include "navrail.h"
#include "performancetab.h"
#include "processestab.h"
#include "servicestab.h"

#include <QApplication>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWindow>

MainWindow::MainWindow(const Config& config)
    : m_state(Config::statePath(), QSettings::IniFormat)
    , m_worker(new Worker)
    , m_refreshMs(config.refreshMs)
{
    qRegisterMetaType<core::SnapshotPtr>("core::SnapshotPtr");
    setWindowTitle(QStringLiteral("supertask"));

    // The worker starts before any widget is built, so the first sample is
    // read while the window is being made.
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &Worker::sampled, this, &MainWindow::onSampled);
    m_thread.start();
    m_pending = true;
    const bool kernelThreads = m_state.value(QStringLiteral("processes/kernelThreads"), false).toBool();
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, kernelThreads] {
        // The window does not exist yet to say which columns show. Network
        // is left for the second sample, which needs a first look anyway.
        Request first;
        first.options.kernelThreads = kernelThreads;
        worker->sample(first);
    });

    // Only the Processes page is built at start. The others are built when
    // opened; until then an empty widget holds their place.
    auto* central = new QWidget(this);
    m_nav = new NavRail(central);
    m_pages = new QStackedWidget(central);
    m_processes = new ProcessesTab(m_state, m_pages);
    m_nav->addPage(NavRail::Processes, QStringLiteral("Processes"));
    m_pages->addWidget(m_processes);
    m_nav->addPage(NavRail::Performance, QStringLiteral("Performance"));
    m_pages->addWidget(new QWidget(m_pages));
    m_nav->addPage(NavRail::Services, QStringLiteral("Services"));
    m_pages->addWidget(new QWidget(m_pages));
    m_nav->addAdminSwitch(QStringLiteral("Admin mode: see and act on every process (asks for your password)"));
    m_bar = new MessageBar(central);
    auto* right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(0);
    right->addWidget(m_bar);
    right->addWidget(m_pages, 1);
    auto* layout = new QHBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_nav);
    layout->addLayout(right, 1);
    setCentralWidget(central);
    connect(m_nav, &NavRail::selected, this, &MainWindow::openPage);
    resize(m_state.value(QStringLiteral("window/size"), QSize(1000, 720)).toSize());

    connect(m_worker, &Worker::signalled, m_processes, &ProcessesTab::signalsFailed);
    connect(m_processes, &ProcessesTab::signalRequested, m_worker, &Worker::signalAll);
    connect(m_processes, &ProcessesTab::niceRequested, m_worker, &Worker::niceAll);
    connect(m_processes, &ProcessesTab::goToService, this, [this](const QString& unit, bool user) {
        m_wantedService = {unit, user};
        m_nav->setCurrent(2);
    });
    connect(m_worker, &Worker::unitActed, this, [this](const QString& problem) {
        if (m_services && !problem.isEmpty())
            m_services->say(problem);
        requestSample();
    });
    connect(m_nav, &NavRail::adminRequested, m_worker, &Worker::setAdmin);
    connect(m_worker, &Worker::adminChanged, this, &MainWindow::onAdminChanged);
    connect(m_processes, &ProcessesTab::optionsChanged, this, &MainWindow::requestSample);
    m_timer.setInterval(config.refreshMs);
    connect(&m_timer, &QTimer::timeout, this, &MainWindow::requestSample);
}

MainWindow::~MainWindow()
{
    m_thread.quit();
    m_thread.wait();
}

bool MainWindow::paused() const
{
    // Only while this window has the keyboard: the modifiers are those of
    // the last event it saw, and a Ctrl released over another window is
    // never seen here.
    return isActiveWindow() && (QGuiApplication::keyboardModifiers() & Qt::ControlModifier);
}

void MainWindow::requestSample()
{
    if (m_pending || paused())
        return;
    m_pending = true;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, request = request()] { worker->sample(request); });
}

Request MainWindow::request() const
{
    Request request;
    request.processes = m_pages->currentWidget() == m_processes;
    request.options = m_processes->sampleOptions();
    request.detail = m_performance && m_pages->currentWidget() == m_performance;
    request.services = m_services && m_pages->currentWidget() == m_services;
    return request;
}

void MainWindow::openPage(int page)
{
    if (page == 1 && !m_performance) {
        // The history has been kept since start, so the graphs open with a past.
        m_performance = new PerformanceTab(&m_history, m_refreshMs, m_state, m_pages);
        QWidget* placeholder = m_pages->widget(1);
        m_pages->removeWidget(placeholder);
        m_pages->insertWidget(1, m_performance);
        delete placeholder;
    }
    if (page == 2 && !m_services) {
        m_services = new ServicesTab(m_state, m_pages);
        QWidget* placeholder = m_pages->widget(2);
        m_pages->removeWidget(placeholder);
        m_pages->insertWidget(2, m_services);
        delete placeholder;
        connect(m_services, &ServicesTab::actionRequested, m_worker, &Worker::unitAction);
        connect(m_services, &ServicesTab::goToProcess, this, [this](int pid) {
            m_wantedPid = pid;
            m_nav->setCurrent(0);
        });
    }
    m_pages->setCurrentIndex(page);
    requestSample(); // what this page needs is not what the last sample held
}

void MainWindow::onSampled(const core::SnapshotPtr& snapshot)
{
    m_pending = false;
    // The history takes every sample, paused or not: a graph with a hole
    // in it would lie about time.
    m_history.push(snapshot->performance);
    if (!paused()) {
        if (snapshot->hasProcesses) {
            m_processes->setSnapshot(snapshot);
            // "Go to process" lands here: the tree is fresh again.
            if (m_wantedPid && !m_processes->select(m_wantedPid))
                m_processes->say(QStringLiteral("Process %1 is not listed. If it belongs to the system, it may be a "
                                                "kernel thread or need admin mode.").arg(m_wantedPid));
            m_wantedPid = 0;
        }
        if (m_services && snapshot->hasServices) {
            m_services->setServices(snapshot->services);
            if (!m_wantedService.first.isEmpty() && !m_services->select(m_wantedService.first, m_wantedService.second))
                m_services->say(QStringLiteral("%1 is not among the services.").arg(m_wantedService.first));
            m_wantedService.first.clear();
        }
        // A sample asked for before the tab opened has none of its detail.
        if (m_performance && m_pages->currentWidget() == m_performance && snapshot->performance.detail)
            m_performance->refresh();
    }
    // The first sample has no rates. The second follows quickly so the
    // CPU and disk cells do not stay blank for a whole interval.
    if (++m_samples == 1)
        QTimer::singleShot(250, this, &MainWindow::requestSample);
    // Development aids. SUPERTASK_GRAB=file.png saves the window once it
    // has rates and names; with QT_QPA_PLATFORM=offscreen that needs no
    // display. SUPERTASK_TAB=performance or services opens that tab first, and
    // SUPERTASK_GRAB_AFTER=n waits for n samples, for graphs with a past.
    // SUPERTASK_BENCH_EXIT quits at the same point.
    // The tab open at the last close comes back, but after the first rows:
    // only the Processes tab is built before the first frame.
    if (m_samples == 1) {
        const QString asked = qEnvironmentVariable("SUPERTASK_TAB");
        const int page = asked == QLatin1String("performance") ? 1 : asked == QLatin1String("services") ? 2
            : asked.isEmpty() ? m_state.value(QStringLiteral("window/page"), 0).toInt() : 0;
        if (page == 1 || page == 2)
            m_nav->setCurrent(page);
    }
    const int after = qEnvironmentVariableIsSet("SUPERTASK_GRAB_AFTER") ? qEnvironmentVariableIntValue("SUPERTASK_GRAB_AFTER") : 2;
    if (m_samples == after) {
        const QString grabTo = qEnvironmentVariable("SUPERTASK_GRAB");
        if (!grabTo.isEmpty())
            grab().save(grabTo);
        if (!grabTo.isEmpty() || qEnvironmentVariableIsSet("SUPERTASK_BENCH_EXIT"))
            QCoreApplication::quit();
    }
}

// Admin mode changes what the rows hold, not the rows: the page, the
// selection and the scroll position stay where they are.
void MainWindow::onAdminChanged(bool on, const QString& problem)
{
    m_nav->setAdmin(on);
    m_processes->setAdmin(on);
    setWindowTitle(on ? QStringLiteral("supertask (admin)") : QStringLiteral("supertask"));
    if (!problem.isEmpty())
        say(problem);
    requestSample();
}

void MainWindow::comeForward()
{
    show();
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
}

void MainWindow::say(const QString& message)
{
    m_bar->say(message);
}

void MainWindow::paintEvent(QPaintEvent* event)
{
    QMainWindow::paintEvent(event);
    if (m_painted)
        return;
    m_painted = true;
    QTimer::singleShot(0, this, [] { bench::mark("first-frame"); });
    // Sampling follows the window: it stops when the compositor says the
    // window is not shown, and starts again with a fresh sample.
    windowHandle()->installEventFilter(this);
    m_timer.start();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == windowHandle() && event->type() == QEvent::Expose) {
        const bool exposed = windowHandle()->isExposed();
        if (exposed && !m_timer.isActive()) {
            m_timer.start();
            requestSample();
        } else if (!exposed) {
            m_timer.stop();
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    m_state.setValue(QStringLiteral("window/size"), size());
    m_state.setValue(QStringLiteral("window/page"), m_pages->currentIndex());
    m_processes->saveState(m_state);
    if (m_performance)
        m_performance->saveState(m_state);
    if (m_services)
        m_services->saveState(m_state);
    QMainWindow::closeEvent(event);
}
