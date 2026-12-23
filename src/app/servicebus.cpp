#include "servicebus.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>

namespace {

const QString service = QStringLiteral("org.freedesktop.systemd1");
const QString path = QStringLiteral("/org/freedesktop/systemd1");
const QString manager = QStringLiteral("org.freedesktop.systemd1.Manager");

QDBusMessage call(const QString& method, const QVariantList& arguments = {})
{
    QDBusMessage message = QDBusMessage::createMethodCall(service, path, manager, method);
    message.setArguments(arguments);
    return message;
}

QDBusPendingCall askProperty(const QDBusConnection& bus, const QString& unitPath, const QString& name)
{
    QDBusMessage message = QDBusMessage::createMethodCall(service, unitPath, QStringLiteral("org.freedesktop.DBus.Properties"),
                                                          QStringLiteral("Get"));
    message.setArguments({QStringLiteral("org.freedesktop.systemd1.Service"), name});
    return bus.asyncCall(message, 2000);
}

} // namespace

std::vector<core::Service> ServiceBus::listOne(const QDBusConnection& bus, bool user, std::vector<core::UnitFile>& files)
{
    std::vector<core::Service> units;
    if (!bus.isConnected())
        return units;
    const QStringList pattern{QStringLiteral("*.service")};
    const QDBusMessage reply = bus.call(call(QStringLiteral("ListUnitsByPatterns"), {QStringList(), pattern}), QDBus::Block, 2000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return units;

    // a(ssssssouso): name, description, load, active, sub, followed, path, job id, job type, job path
    std::vector<QString> paths;
    const QDBusArgument array = reply.arguments().constFirst().value<QDBusArgument>();
    array.beginArray();
    while (!array.atEnd()) {
        core::Service unit;
        QString load, followed, jobType;
        QDBusObjectPath unitPath, jobPath;
        quint32 job = 0;
        array.beginStructure();
        array >> unit.name >> unit.description >> load >> unit.active >> unit.sub >> followed >> unitPath >> job >> jobType >> jobPath;
        array.endStructure();
        units.push_back(std::move(unit));
        paths.push_back(unitPath.path());
    }
    array.endArray();

    // The PID and the memory of what runs: asked all at once, then read.
    struct Pending {
        size_t unit;
        QDBusPendingCall pid, memory;
    };
    std::vector<Pending> pending;
    for (size_t i = 0; i < units.size(); ++i)
        if (units[i].active == QLatin1String("active") && units[i].sub == QLatin1String("running"))
            pending.push_back({i, askProperty(bus, paths[i], QStringLiteral("MainPID")),
                               askProperty(bus, paths[i], QStringLiteral("MemoryCurrent"))});
    for (Pending& p : pending) {
        const QDBusPendingReply<QDBusVariant> pid = p.pid;
        const QDBusPendingReply<QDBusVariant> memory = p.memory;
        p.pid.waitForFinished();
        p.memory.waitForFinished();
        if (pid.isValid())
            units[p.unit].mainPid = pid.value().variant().toUInt();
        // All ones when the unit's memory is not accounted for.
        if (memory.isValid() && memory.value().variant().toULongLong() != ~0ull)
            units[p.unit].memory = memory.value().variant().toULongLong();
    }

    if (m_calls % 10 == 0) {
        const QDBusMessage fileReply = bus.call(call(QStringLiteral("ListUnitFilesByPatterns"), {QStringList(), pattern}), QDBus::Block, 2000);
        if (fileReply.type() == QDBusMessage::ReplyMessage && !fileReply.arguments().isEmpty()) {
            files.clear();
            const QDBusArgument list = fileReply.arguments().constFirst().value<QDBusArgument>();
            list.beginArray();
            while (!list.atEnd()) {
                QString file, state;
                list.beginStructure();
                list >> file >> state;
                list.endStructure();
                files.push_back({file.sliced(file.lastIndexOf(QLatin1Char('/')) + 1), state});
            }
            list.endArray();
        }
    }
    return core::mergeUnits(std::move(units), files, user);
}

std::vector<core::Service> ServiceBus::list()
{
    std::vector<core::Service> all = listOne(QDBusConnection::systemBus(), false, m_systemFiles);
    std::vector<core::Service> own = listOne(QDBusConnection::sessionBus(), true, m_userFiles);
    ++m_calls;
    all.insert(all.end(), std::make_move_iterator(own.begin()), std::make_move_iterator(own.end()));
    return all;
}

void ServiceBus::act(bool user, const QString& unit, const QString& verb)
{
    const QDBusConnection bus = user ? QDBusConnection::sessionBus() : QDBusConnection::systemBus();
    QDBusMessage message;
    if (verb == QLatin1String("start"))
        message = call(QStringLiteral("StartUnit"), {unit, QStringLiteral("replace")});
    else if (verb == QLatin1String("stop"))
        message = call(QStringLiteral("StopUnit"), {unit, QStringLiteral("replace")});
    else if (verb == QLatin1String("restart"))
        message = call(QStringLiteral("RestartUnit"), {unit, QStringLiteral("replace")});
    else if (verb == QLatin1String("enable"))
        message = call(QStringLiteral("EnableUnitFiles"), {QStringList{unit}, false, false});
    else if (verb == QLatin1String("disable"))
        message = call(QStringLiteral("DisableUnitFiles"), {QStringList{unit}, false});
    else
        return;
    // systemd asks polkit itself for a system unit; this lets it prompt.
    message.setInteractiveAuthorizationAllowed(true);
    const bool files = verb == QLatin1String("enable") || verb == QLatin1String("disable");
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(message, 120000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, bus, files, unit, verb](QDBusPendingCallWatcher* done) {
        done->deleteLater();
        if (done->isError()) {
            emit acted(QStringLiteral("Could not %1 %2: %3").arg(verb, unit, done->error().message()));
            return;
        }
        if (files) { // a changed unit file is not seen until the manager reloads
            bus.asyncCall(call(QStringLiteral("Reload")), 30000);
            m_calls = 0; // and the list of unit files is read again
        }
        emit acted(QString());
    });
} // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks): the watcher is a child of this and deletes itself when done
