#include "theme.h"

#include "config.h"

#include <QApplication>
#include <QEvent>
#include <QFontDatabase>
#include <QPalette>
#include <QStyleFactory>

namespace theme {

namespace {

struct Entry {
    const char* name;
    const char* mocha;
    QPalette::ColorRole system; // where "system" takes the colour from
};

// Catppuccin Mocha. Graph colours have no palette role, so the system
// theme keeps these.
constexpr QPalette::ColorRole None = QPalette::NoRole;
const Entry table[ColorCount] = {
    {"window", "#181825", QPalette::Window},
    {"base", "#1e1e2e", QPalette::Base},
    {"alternate", "#313244", QPalette::AlternateBase},
    {"text", "#cdd6f4", QPalette::Text},
    {"dim", "#a6adc8", QPalette::PlaceholderText},
    {"button", "#313244", QPalette::Button},
    {"highlight", "#89b4fa", QPalette::Highlight},
    {"highlighted-text", "#1e1e2e", QPalette::HighlightedText},
    {"border", "#45475a", QPalette::Mid},
    {"bar", "#45475a", QPalette::AlternateBase},
    {"bar-text", "#cdd6f4", QPalette::Text},
    {"danger", "#f38ba8", None},
    {"graph-cpu", "#89b4fa", None},
    {"graph-memory", "#cba6f7", None},
    {"graph-disk", "#a6e3a1", None},
    {"graph-network", "#fab387", None},
    {"graph-gpu", "#f9e2af", None},
    {"graph-temperature", "#eba0ac", None},
};

QColor colors[ColorCount];

// Holds the config's font against the platform theme. qt6ct sets its own
// font on the application once the event loop runs, and again whenever its
// settings change: after the config's, which it would replace.
class FontKeeper : public QObject {
public:
    explicit FontKeeper(const QFont& font)
        : QObject(qApp)
        , m_font(font)
    {
        qApp->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == qApp && event->type() == QEvent::ApplicationFontChange && QApplication::font() != m_font)
            QMetaObject::invokeMethod(this, [this] { QApplication::setFont(m_font); }, Qt::QueuedConnection);
        return false;
    }

private:
    QFont m_font;
};

QPalette palette()
{
    QPalette p;
    p.setColor(QPalette::Window, colors[Window]);
    p.setColor(QPalette::WindowText, colors[Text]);
    p.setColor(QPalette::Base, colors[Base]);
    p.setColor(QPalette::AlternateBase, colors[Alternate]);
    p.setColor(QPalette::Text, colors[Text]);
    p.setColor(QPalette::PlaceholderText, colors[Dim]);
    p.setColor(QPalette::Button, colors[Button]);
    p.setColor(QPalette::ButtonText, colors[Text]);
    p.setColor(QPalette::Highlight, colors[Highlight]);
    p.setColor(QPalette::HighlightedText, colors[HighlightedText]);
    p.setColor(QPalette::ToolTipBase, colors[Alternate]);
    p.setColor(QPalette::ToolTipText, colors[Text]);
    p.setColor(QPalette::Light, colors[Border]);
    p.setColor(QPalette::Midlight, colors[Border]);
    p.setColor(QPalette::Mid, colors[Border]);
    p.setColor(QPalette::Dark, colors[Window]);
    p.setColor(QPalette::Shadow, colors[Window]);
    for (const QPalette::ColorRole role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, colors[Dim]);
    return p;
}

} // namespace

QStringList apply(const Config& config)
{
    QStringList problems;
    bool system = config.theme == QLatin1String("system");
    if (!system && config.theme != QLatin1String("catppuccin-mocha"))
        problems << QStringLiteral("[theme] name=%1 is not a theme; using catppuccin-mocha").arg(config.theme);

    const QPalette platform = QApplication::palette();
    for (int i = 0; i < ColorCount; ++i) {
        const Entry& entry = table[i];
        colors[i] = system && entry.system != None ? platform.color(entry.system) : QColor(QLatin1String(entry.mocha));
    }
    bool overridden = false;
    for (auto it = config.colors.constBegin(); it != config.colors.constEnd(); ++it) {
        int which = 0;
        while (which < ColorCount && it.key() != QLatin1String(table[which].name))
            ++which;
        const QColor value(it.value());
        if (which == ColorCount)
            problems << QStringLiteral("[colors] %1 is not a colour name").arg(it.key());
        else if (!value.isValid())
            problems << QStringLiteral("[colors] %1=%2 is not a colour").arg(it.key(), it.value());
        else {
            colors[which] = value;
            overridden = true;
        }
    }
    if (!system) {
        // The platform style may paint with colours of its own; Fusion
        // paints with the palette alone.
        QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
        QApplication::setPalette(palette());
    } else if (overridden) {
        QApplication::setPalette(palette());
    }
    if (!config.fontFamily.isEmpty() || config.fontSize > 0) {
        QFont font = QApplication::font();
        if (!config.fontFamily.isEmpty()) {
            if (QFontDatabase::hasFamily(config.fontFamily))
                font.setFamily(config.fontFamily);
            else
                problems << QStringLiteral("[font] family=%1 is not an installed font").arg(config.fontFamily);
        }
        if (config.fontSize > 0)
            font.setPointSizeF(config.fontSize);
        QApplication::setFont(font);
        new FontKeeper(font);
    }
    return problems;
}

QColor color(Color which)
{
    return colors[which];
}

} // namespace theme
