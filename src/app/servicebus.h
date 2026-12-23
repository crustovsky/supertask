// systemd over D-Bus, for the Services tab: the system's manager and the
// user's. Lives on the worker thread; listing blocks there. An action does
// not block: a system unit may wait on a polkit prompt for as long as the
// user takes, and sampling goes on meanwhile.
#pragma once

#include "core/services.h"

#include <QObject>

class QDBusConnection;

class ServiceBus : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    // Every service of both managers. Unit files change rarely and are
    // read on every tenth call only.
    std::vector<core::Service> list();

    // verb: start, stop, restart, enable or disable. acted() follows.
    void act(bool user, const QString& unit, const QString& verb);

signals:
    // Empty when it worked, else the reason in systemd's words.
    void acted(const QString& problem);

private:
    std::vector<core::Service> listOne(const QDBusConnection& bus, bool user, std::vector<core::UnitFile>& files);

    std::vector<core::UnitFile> m_systemFiles;
    std::vector<core::UnitFile> m_userFiles;
    int m_calls = 0;
};
