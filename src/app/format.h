// Numbers as the cells show them.
#pragma once

#include <QString>

namespace format {

QString percent(double value);     // "3.2%"
QString megabytes(quint64 bytes);  // "1,204.5 MB"
QString megabytesPerSecond(double bytes); // "0.3 MB/s"
QString gigabytes(quint64 bytes);  // "12.4 GB"
QString state(char code);          // "Running", "Stopped", ...

} // namespace format
