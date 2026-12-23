#include "drm.h"

#include "fields.h"

namespace core {

namespace {

// "12 KiB", "2 MiB", "0": the kernel picks the unit.
std::optional<quint64> sized(QByteArrayView value)
{
    QByteArrayView rest = value;
    quint64 number = 0;
    if (!fields::number(fields::nextField(rest), number))
        return std::nullopt;
    const QByteArrayView unit = rest.trimmed();
    const int shift = unit.isEmpty() ? 0 : unit == "KiB" ? 10 : unit == "MiB" ? 20 : unit == "GiB" ? 30 : -1;
    if (shift < 0 || number > (~quint64(0) >> shift))
        return std::nullopt;
    return number << shift;
}

} // namespace

std::optional<DrmClient> parseDrmFdinfo(QByteArrayView text)
{
    DrmClient client;
    bool hasId = false;
    // amdgpu prints both the old drm-memory-* and the newer drm-total-*;
    // amdxdna only the newer. The newer wins where both are there.
    quint64 total = 0, legacy = 0;
    bool hasTotal = false;
    qsizetype at = 0;
    while (at < text.size()) {
        const qsizetype end = text.indexOf('\n', at);
        if (end < 0)
            break;
        const QByteArrayView line = text.sliced(at, end - at);
        at = end + 1;
        const qsizetype colon = line.indexOf(':');
        if (colon < 0 || !line.startsWith("drm-"))
            continue;
        const QByteArrayView key = line.first(colon);
        const QByteArrayView value = line.sliced(colon + 1).trimmed();
        if (key == "drm-client-id") {
            hasId = fields::number(value, client.id);
            if (!hasId)
                return std::nullopt;
        } else if (key == "drm-pdev") {
            client.pdev = value.toByteArray();
        } else if (key.startsWith("drm-engine-") && !key.startsWith("drm-engine-capacity-")) {
            QByteArrayView rest = value;
            quint64 ns = 0;
            if (fields::number(fields::nextField(rest), ns) && rest.trimmed() == "ns")
                client.engines.emplace_back(key.sliced(11).toByteArray(), ns);
        } else if (key.startsWith("drm-total-")) {
            if (const auto bytes = sized(value)) {
                total += *bytes;
                hasTotal = true;
            }
        } else if (key.startsWith("drm-memory-")) {
            legacy += sized(value).value_or(0);
        }
    }
    if (!hasId)
        return std::nullopt;
    client.memory = hasTotal ? total : legacy;
    return client;
}

} // namespace core
