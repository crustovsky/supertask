#include "procfs.h"

#include "fields.h"

namespace core {

using namespace fields;

std::optional<StatLine> parseStat(QByteArrayView text)
{
    // The name sits in parentheses and may itself hold spaces and
    // parentheses, so the fields are counted from the last ')'.
    const qsizetype open = text.indexOf('(');
    const qsizetype close = text.lastIndexOf(')');
    if (open < 1 || close < open)
        return std::nullopt;
    StatLine s;
    if (!number(text.first(open).trimmed(), s.pid))
        return std::nullopt;
    s.comm = text.sliced(open + 1, close - open - 1).toByteArray();

    QByteArrayView rest = text.sliced(close + 1);
    QByteArrayView f[20]; // state (field 3) to starttime (field 22)
    for (QByteArrayView& field : f) {
        field = nextField(rest);
        if (field.isEmpty())
            return std::nullopt;
    }
    // More fields follow starttime; without them it may be cut short.
    if (rest.isEmpty())
        return std::nullopt;
    s.state = f[0][0];
    if (f[0].size() != 1 || !number(f[1], s.ppid) || !number(f[6], s.flags) || !number(f[11], s.utime)
        || !number(f[12], s.stime) || !number(f[15], s.priority) || !number(f[16], s.nice)
        || !number(f[19], s.startTime))
        return std::nullopt;
    return s;
}

std::optional<Statm> parseStatm(QByteArrayView text)
{
    QByteArrayView rest = text;
    quint64 size = 0;
    Statm m;
    if (!number(nextField(rest), size) || !number(nextField(rest), m.resident) || !number(nextField(rest), m.shared)
        || rest.isEmpty() || m.shared > m.resident)
        return std::nullopt;
    return m;
}

std::optional<IoCounters> parseIo(QByteArrayView text)
{
    const auto read = valueOf(text, "read_bytes:");
    const auto write = valueOf(text, "write_bytes:");
    if (!read || !write)
        return std::nullopt;
    return IoCounters{*read, *write};
}

std::optional<CpuTimes> parseCpuTotal(QByteArrayView text)
{
    const qsizetype end = text.indexOf('\n');
    if (end < 0 || !text.startsWith("cpu "))
        return std::nullopt;
    QByteArrayView rest = text.sliced(4, end - 4);
    // user nice system idle iowait irq softirq steal. Guest time is already
    // inside user and nice, so the two guest fields are left out.
    CpuTimes t;
    int count = 0;
    for (; count < 8; ++count) {
        const QByteArrayView field = nextField(rest);
        if (field.isEmpty())
            break;
        quint64 value = 0;
        if (!number(field, value))
            return std::nullopt;
        t.total += value;
        if (count == 3 || count == 4)
            t.idle += value;
    }
    if (count < 4)
        return std::nullopt;
    return t;
}

std::optional<MemInfo> parseMemInfo(QByteArrayView text)
{
    const auto total = valueOf(text, "MemTotal:");
    const auto available = valueOf(text, "MemAvailable:");
    if (!total || !available || *available > *total)
        return std::nullopt;
    return MemInfo{*total * 1024, *available * 1024};
}

QByteArray parseCgroup(QByteArrayView text)
{
    qsizetype at = 0;
    while (at < text.size()) {
        const qsizetype end = text.indexOf('\n', at);
        if (end < 0)
            break;
        const QByteArrayView line = text.sliced(at, end - at);
        if (line.startsWith("0::"))
            return line.sliced(3).toByteArray();
        at = end + 1;
    }
    return {};
}

CmdLine parseCmdLine(QByteArrayView text)
{
    while (!text.isEmpty() && text.back() == '\0')
        text.chop(1);
    CmdLine c;
    if (text.isEmpty())
        return c;
    qsizetype firstEnd = text.indexOf('\0');
    if (firstEnd < 0)
        firstEnd = text.size();
    const QByteArrayView first = text.first(firstEnd);
    c.program = QString::fromUtf8(first.sliced(first.lastIndexOf('/') + 1));
    QByteArray joined = text.toByteArray();
    joined.replace('\0', ' ');
    c.text = QString::fromUtf8(joined);
    return c;
}

} // namespace core
