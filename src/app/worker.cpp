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
}

void Worker::sample(const Request& request)
{
    QElapsedTimer timer;
    timer.start();
    timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    const qint64 now = time.tv_sec * 1000000000LL + time.tv_nsec;

    auto snapshot = std::make_shared<core::Snapshot>();
    if (request.processes) {
        core::Sample sample = m_sampler.sample(now, request.options);
        bench::value("sample-us", timer.nsecsElapsed() / 1000);
        const core::Windows windows = core::queryWindows(m_hyprland);
        *snapshot = core::buildSnapshot(std::move(sample), windows, m_user, m_desktop ? &*m_desktop : nullptr);
        bench::value("processes", (long long)snapshot->rows.size());
    }
    snapshot->hasProcesses = request.processes;
    snapshot->performance = m_system.sample(now, request.detail);
    bench::value("snapshot-us", timer.nsecsElapsed() / 1000);
    emit sampled(std::move(snapshot));

    // Names and icons are read after the first rows are on their way.
    if (!m_desktop) {
        timer.restart();
        m_desktop = core::DesktopIndex::load(core::DesktopIndex::defaultDirs());
        bench::value("desktop-us", timer.nsecsElapsed() / 1000);
    }
}

void Worker::signalAll(const QList<Target>& targets, int signal)
{
    QStringList failures;
    for (const Target& target : targets) {
        const core::SignalResult result = core::sendSignal("/proc", target.pid, target.startTime, signal);
        // A process that exited by itself is what was wanted anyway.
        if (result == core::SignalResult::Denied || result == core::SignalResult::Failed)
            failures << QStringLiteral("%1 (%2): %3").arg(target.name).arg(target.pid).arg(core::describe(result));
    }
    emit signalled(failures);
}
