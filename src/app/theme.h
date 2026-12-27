// The one table of colours. Nothing outside it names a colour.
#pragma once

#include <QColor>
#include <QStringList>

struct Config;

namespace theme {

enum Color {
    Window,
    Base,
    Alternate,
    Text,
    Dim,
    Button,
    Highlight,
    HighlightedText,
    Border,
    Bar,
    BarText,
    Danger,
    GraphCpu,
    GraphMemory,
    GraphDisk,
    GraphNetwork,
    GraphGpu,
    GraphTemperature,
    ColorCount
};

// Sets the application palette and font. Returns what the config asked for
// and did not get, in words for the user.
QStringList apply(const Config& config);

QColor color(Color which);

} // namespace theme
