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

class Worker : public QObject {
    Q_OBJECT
public:
    Worker();

    void sample(core::SampleOptions options);
    void signalAll(const QList<Target>& targets, int signal);

signals:
    void sampled(core::SnapshotPtr snapshot);
    // One line per target that was not signalled, for the user.
    void signalled(QStringList failures);

private:
    core::Sampler m_sampler;
    std::optional<core::DesktopIndex> m_desktop;
    QByteArray m_hyprland;
    uint m_user = 0;
};
