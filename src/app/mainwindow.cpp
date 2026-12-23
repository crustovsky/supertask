#include "mainwindow.h"

#include "bench.h"
#include "processestab.h"
#include "worker.h"

#include <QApplication>
#include <QCloseEvent>
#include <QTabWidget>
#include <QWindow>

MainWindow::MainWindow(const Config& config)
    : m_state(Config::statePath(), QSettings::IniFormat)
    , m_worker(new Worker)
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
        core::SampleOptions options;
        options.kernelThreads = kernelThreads;
        worker->sample(options);
    });

    // Only this tab is built at start. The others are built when opened.
    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    m_processes = new ProcessesTab(m_state, m_tabs);
    m_tabs->addTab(m_processes, QStringLiteral("Processes"));
    setCentralWidget(m_tabs);
    resize(m_state.value(QStringLiteral("window/size"), QSize(1000, 720)).toSize());

    connect(m_worker, &Worker::signalled, m_processes, &ProcessesTab::signalsFailed);
    connect(m_processes, &ProcessesTab::signalRequested, m_worker, &Worker::signalAll);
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
    return QGuiApplication::keyboardModifiers() & Qt::ControlModifier;
}

void MainWindow::requestSample()
{
    if (m_pending || paused())
        return;
    m_pending = true;
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, options = m_processes->sampleOptions()] {
        worker->sample(options);
    });
}

void MainWindow::onSampled(const core::SnapshotPtr& snapshot)
{
    m_pending = false;
    if (!paused())
        m_processes->setSnapshot(snapshot);
    // The first sample has no rates. The second follows quickly so the
    // CPU and disk cells do not stay blank for a whole interval.
    if (++m_samples == 1)
        QTimer::singleShot(250, this, &MainWindow::requestSample);
    // Development aids. SUPERTASK_GRAB=file.png saves the window once it
    // has rates and names; with QT_QPA_PLATFORM=offscreen that needs no
    // display. SUPERTASK_BENCH_EXIT quits at the same point.
    if (m_samples == 2) {
        const QString grabTo = qEnvironmentVariable("SUPERTASK_GRAB");
        if (!grabTo.isEmpty())
            grab().save(grabTo);
        if (!grabTo.isEmpty() || qEnvironmentVariableIsSet("SUPERTASK_BENCH_EXIT"))
            QCoreApplication::quit();
    }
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
    m_processes->say(message);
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
    m_processes->saveState(m_state);
    QMainWindow::closeEvent(event);
}
