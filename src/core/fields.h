// The small tools every /proc and /sys parser here is made of.
#pragma once

#include <QByteArrayView>

#include <charconv>
#include <optional>

namespace core::fields {

// Splits the next space-separated field off the front of rest.
inline QByteArrayView nextField(QByteArrayView& rest)
{
    qsizetype from = 0;
    while (from < rest.size() && rest[from] == ' ')
        ++from;
    qsizetype to = from;
    while (to < rest.size() && rest[to] != ' ' && rest[to] != '\n')
        ++to;
    const QByteArrayView field = rest.sliced(from, to - from);
    rest = rest.sliced(to);
    return field;
}

template <typename T>
bool number(QByteArrayView field, T& out)
{
    if (field.isEmpty())
        return false;
    const char* end = field.data() + field.size();
    const auto [ptr, ec] = std::from_chars(field.data(), end, out);
    return ec == std::errc() && ptr == end;
}

// The number after "key" on the line that starts with it. Only a line that
// ends in a newline counts: the last line of a short read may be cut.
inline std::optional<quint64> valueOf(QByteArrayView text, QByteArrayView key)
{
    qsizetype at = 0;
    while (at < text.size()) {
        const qsizetype end = text.indexOf('\n', at);
        if (end < 0)
            break;
        const QByteArrayView line = text.sliced(at, end - at);
        if (line.startsWith(key)) {
            QByteArrayView rest = line.sliced(key.size());
            quint64 value = 0;
            if (number(nextField(rest), value))
                return value;
            return std::nullopt;
        }
        at = end + 1;
    }
    return std::nullopt;
}


} // namespace core::fields
