#include "worker.h"

#include "bench.h"
#include "core/signal.h"

#include <QElapsedTimer>

#include <ctime>

#include <unistd.h>

Worker::Worker()
    : m_hyprland(core::hyprlandSocket())
    , m_user(getuid())
{
    m_helper.setParent(this); // so that it moves to the worker thread with this
    m_services.setParent(this);
    connect(&m_services, &ServiceBus::acted, this, &Worker::unitActed);
    connect(&m_helper, &HelperClient::ready, this, [this] { emit adminChanged(true, {}); });
    connect(&m_helper, &HelperClient::failed, this, [this](const QString& why) { emit adminChanged(false, why); });
}

void Worker::setAdmin(bool on)
{
    if (on) {
        m_helper.start();
    } else {
        m_helper.stop();
        emit adminChanged(false, {});
    }
}

void Worker::sample(const Request& request)
{
    QElapsedTimer timer;
    timer.start();
    timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    const qint64 now = time.tv_sec * 1000000000LL + time.tv_nsec;

    auto snapshot = std::make_shared<core::Snapshot>();
    core::Performance performance = m_system.sample(now, request.detail);
    // What a GPU's engines do is only known per process, so with a GPU or
    // an NPU to graph, the processes are read on the Performance tab too.
    const bool engines = request.detail && (!performance.gpus.empty() || !performance.npus.empty());
    if (request.processes || engines) {
        core::SampleOptions options = request.options;
        options.gpu |= engines;
        // In admin mode the helper reads /proc as root; the same collector,
        // so the rows are the same rows with fewer blanks.
        std::optional<core::Sample> fromHelper;
        if (m_helper.isReady())
            fromHelper = m_helper.sample(options);
        core::Sample sample = fromHelper ? std::move(*fromHelper) : m_sampler.sample(now, options);
        bench::value("sample-us", timer.nsecsElapsed() / 1000);
        core::attachDrm(performance.gpus, performance.npus, sample.drm);
        if (request.processes) {
            const core::Windows windows = core::queryWindows(m_hyprland);
            *snapshot = core::buildSnapshot(std::move(sample), windows, m_user, m_desktop ? &*m_desktop : nullptr);
            bench::value("processes", (long long)snapshot->rows.size());
        }
    }
    snapshot->hasProcesses = request.processes;
    snapshot->performance = std::move(performance);
    if (request.services) {
        snapshot->services = m_services.list();
        snapshot->hasServices = true;
    }
    bench::value("snapshot-us", timer.nsecsElapsed() / 1000);
    emit sampled(std::move(snapshot));

    // Names and icons are read after the first rows are on their way.
    if (!m_desktop) {
        timer.restart();
        m_desktop = core::DesktopIndex::load(core::DesktopIndex::defaultDirs());
        bench::value("desktop-us", timer.nsecsElapsed() / 1000);
    }
}

void Worker::unitAction(bool user, const QString& unit, const QString& verb)
{
    m_services.act(user, unit, verb);
}

void Worker::actOnAll(const QList<Target>& targets, core::HelperRequest::Kind kind, int value)
{
    QStringList failures;
    for (const Target& target : targets) {
        std::optional<core::SignalResult> result;
        if (m_helper.isReady())
            result = m_helper.act(kind, target.pid, target.startTime, value);
        if (!result)
            result = kind == core::HelperRequest::Signal ? core::sendSignal("/proc", target.pid, target.startTime, value)
                                                         : core::setNice("/proc", target.pid, target.startTime, value);
        // A process that exited by itself is what was wanted anyway.
        if (*result == core::SignalResult::Denied || *result == core::SignalResult::Failed)
            failures << QStringLiteral("%1 (%2): %3").arg(target.name).arg(target.pid).arg(core::describe(*result));
    }
    emit signalled(failures);
}

void Worker::signalAll(const QList<Target>& targets, int signal)
{
    actOnAll(targets, core::HelperRequest::Signal, signal);
}

void Worker::niceAll(const QList<Target>& targets, int nice)
{
    actOnAll(targets, core::HelperRequest::Nice, nice);
}
