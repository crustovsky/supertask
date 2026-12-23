// Numbers as the cells show them.
#pragma once

#include <QString>

namespace format {

QString percent(double value);     // "3.2%"
QString megabytes(quint64 bytes);  // "1,204.5 MB"
QString megabytesPerSecond(double bytes); // "0.3 MB/s"
QString megabits(double bytesPerSecond);  // "0.1 Mbps": one unit down the column
QString gigabytes(quint64 bytes);  // "12.4 GB"
QString bytes(quint64 bytes);      // "512 MB", "1.8 GB": the unit follows the size
QString byteRate(double bytes);    // "340 KB/s", "1.2 MB/s"
QString bitRate(double bytes);     // "1.6 Mbps": networks are sold in bits
QString duration(quint64 seconds); // "1:03:51:02" as days:hours:minutes:seconds
QString state(char code);          // "Running", "Stopped", ...

} // namespace format
