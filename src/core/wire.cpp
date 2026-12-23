#include "wire.h"

#include <QDataStream>
#include <QIODevice>

#include <csignal>

namespace core {

namespace {

constexpr auto Version = QDataStream::Qt_6_5;

template <typename T>
QDataStream& operator<<(QDataStream& out, const std::optional<T>& value)
{
    out << value.has_value();
    if (value)
        out << *value;
    return out;
}

template <typename T>
QDataStream& operator>>(QDataStream& in, std::optional<T>& value)
{
    bool has = false;
    in >> has;
    if (has) {
        T inner{};
        in >> inner;
        value = inner;
    } else {
        value.reset();
    }
    return in;
}

} // namespace

QByteArray encode(const HelperRequest& request)
{
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(Version);
    out << quint8(request.kind);
    if (request.kind == HelperRequest::Sample)
        out << request.options.kernelThreads << request.options.disk << request.options.network << request.options.gpu;
    else
        out << qint32(request.pid) << request.startTime << qint32(request.value);
    return payload;
}

std::optional<HelperRequest> decodeRequest(const QByteArray& payload)
{
    if (payload.isEmpty() || quint32(payload.size()) > MaxRequest)
        return std::nullopt;
    QDataStream in(payload);
    in.setVersion(Version);
    quint8 kind = 0;
    in >> kind;
    HelperRequest request;
    if (kind == HelperRequest::Sample) {
        request.kind = HelperRequest::Sample;
        in >> request.options.kernelThreads >> request.options.disk >> request.options.network >> request.options.gpu;
    } else if (kind == HelperRequest::Signal || kind == HelperRequest::Nice) {
        request.kind = HelperRequest::Kind(kind);
        qint32 pid = 0, value = 0;
        in >> pid >> request.startTime >> value;
        request.pid = pid;
        request.value = value;
        if (pid <= 0)
            return std::nullopt;
        const bool signal = value == SIGTERM || value == SIGKILL || value == SIGSTOP || value == SIGCONT;
        if (kind == HelperRequest::Signal ? !signal : (value < -20 || value > 19))
            return std::nullopt;
    } else {
        return std::nullopt;
    }
    if (in.status() != QDataStream::Ok || !in.atEnd())
        return std::nullopt;
    return request;
}

QByteArray encode(const Sample& sample)
{
    QByteArray payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(Version);
    out << sample.system.cpu << sample.system.memory.has_value();
    if (sample.system.memory)
        out << sample.system.memory->total << sample.system.memory->available;
    out << quint32(sample.processes.size());
    for (const Process& p : sample.processes) {
        out << qint32(p.pid) << qint32(p.ppid) << p.startTime << quint32(p.uid) << p.user << p.name << p.cmdline
            << p.cgroup << qint8(p.state) << p.kernelThread << qint32(p.priority) << qint32(p.nice) << p.cpu
            << p.memory << p.disk << p.network << p.gpu << p.npu;
    }
    out << quint32(sample.drm.size());
    for (const DrmDevice& device : sample.drm) {
        out << device.pdev << device.accel << device.rates << device.memory << quint32(device.engines.size());
        for (const auto& [name, percent] : device.engines)
            out << name << percent;
    }
    return payload;
}

std::optional<Sample> decodeSample(const QByteArray& payload)
{
    QDataStream in(payload);
    in.setVersion(Version);
    Sample sample;
    bool hasMemory = false;
    in >> sample.system.cpu >> hasMemory;
    if (hasMemory) {
        MemInfo memory;
        in >> memory.total >> memory.available;
        sample.system.memory = memory;
    }
    quint32 count = 0;
    in >> count;
    // A process takes at least 40 bytes, so a count the payload cannot
    // hold is a lie; nothing is reserved for it.
    if (in.status() != QDataStream::Ok || count > quint32(payload.size()) / 40)
        return std::nullopt;
    sample.processes.resize(count);
    for (Process& p : sample.processes) {
        qint32 pid = 0, ppid = 0, priority = 0, nice = 0;
        quint32 uid = 0;
        qint8 state = 0;
        in >> pid >> ppid >> p.startTime >> uid >> p.user >> p.name >> p.cmdline >> p.cgroup >> state >> p.kernelThread
            >> priority >> nice >> p.cpu >> p.memory >> p.disk >> p.network >> p.gpu >> p.npu;
        if (in.status() != QDataStream::Ok)
            return std::nullopt;
        p.pid = pid;
        p.ppid = ppid;
        p.uid = uid;
        p.state = char(state);
        p.priority = priority;
        p.nice = nice;
    }
    quint32 devices = 0;
    in >> devices;
    if (in.status() != QDataStream::Ok || devices > 64)
        return std::nullopt;
    sample.drm.resize(devices);
    for (DrmDevice& device : sample.drm) {
        quint32 engines = 0;
        in >> device.pdev >> device.accel >> device.rates >> device.memory >> engines;
        if (in.status() != QDataStream::Ok || engines > 64)
            return std::nullopt;
        device.engines.resize(engines);
        for (auto& [name, percent] : device.engines)
            in >> name >> percent;
    }
    if (in.status() != QDataStream::Ok || !in.atEnd())
        return std::nullopt;
    return sample;
}

QByteArray encode(SignalResult result)
{
    return QByteArray(1, char(result));
}

std::optional<SignalResult> decodeResult(const QByteArray& payload)
{
    if (payload.size() != 1 || payload[0] < 0 || payload[0] > char(SignalResult::Failed))
        return std::nullopt;
    return SignalResult(payload[0]);
}

QByteArray frame(const QByteArray& payload)
{
    QByteArray framed;
    QDataStream out(&framed, QIODevice::WriteOnly);
    out << quint32(payload.size());
    framed.append(payload);
    return framed;
}

Frame takeFrame(QByteArray& buffer, QByteArray& payload, quint32 maxSize)
{
    if (buffer.size() < 4)
        return Frame::Incomplete;
    quint32 size = 0;
    QDataStream(buffer.first(4)) >> size;
    if (size > maxSize)
        return Frame::TooLarge;
    if (quint32(buffer.size()) - 4 < size)
        return Frame::Incomplete;
    payload = buffer.sliced(4, size);
    buffer.remove(0, 4 + qsizetype(size));
    return Frame::Ready;
}

} // namespace core
