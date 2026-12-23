// Everything that reads /proc or talks to the compositor runs here, on a
// thread of its own. The window only ever sees finished snapshots.
#pragma once

#include "core/sampler.h"
#include "core/snapshot.h"

#include <QList>
#include <QObject>
#include <QStringList>

#include <optional>

struct Target {
    int pid = 0;
    quint64 startTime = 0;
    QString name;
};

// What one sample must hold: only what is on screen is read.
struct Request {
    bool processes = true;
    core::SampleOptions options;
    bool detail = false; // the Performance tab shows: read /sys too
};

class Worker : public QObject {
    Q_OBJECT
public:
    Worker();

    void sample(const Request& request);
    void signalAll(const QList<Target>& targets, int signal);

signals:
    void sampled(core::SnapshotPtr snapshot);
    // One line per target that was not signalled, for the user.
    void signalled(QStringList failures);

private:
    core::Sampler m_sampler;
    core::SystemSampler m_system;
    std::optional<core::DesktopIndex> m_desktop;
    QByteArray m_hyprland;
    uint m_user = 0;
};
