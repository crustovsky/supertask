#include "bench.h"
#include "config.h"
#include "instance.h"
#include "mainwindow.h"
#include "theme.h"

#include <QApplication>
#include <QSocketNotifier>
#include <QTimer>

#include <cstdio>
#include <cstring>

int main(int argc, char** argv)
{
    bench::init();
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--version")) {
            std::printf("supertask %s\n", SUPERTASK_VERSION);
            return 0;
        }
    }
    // Before Qt is even started: a second launch costs a millisecond.
    const int listener = instance::claim();
    if (listener == instance::AlreadyRunning)
        return 0;

    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("supertask"));
    QCoreApplication::setApplicationVersion(QStringLiteral(SUPERTASK_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("supertask"));
    bench::mark("app");

    const Config config = Config::load(Config::path());
    const QStringList problems = theme::apply(config);
    for (const QString& problem : problems)
        std::fprintf(stderr, "supertask: %s\n", qPrintable(problem));

    MainWindow window(config);
    window.show();
    bench::mark("shown");
    // stderr is nowhere when the app starts from a launcher.
    if (!problems.isEmpty())
        window.say(QStringLiteral("supertask.ini: %1").arg(problems.join(QStringLiteral("; "))));

    QSocketNotifier knock(listener, QSocketNotifier::Read);
    knock.setEnabled(listener >= 0);
    QObject::connect(&knock, &QSocketNotifier::activated, &window, [&] {
        if (instance::accept(listener))
            window.comeForward();
    });
    // Not before the first frame: it is a write, and nothing waits for it.
    QTimer::singleShot(1000, &app, [] { Config::writeDefaults(Config::path()); });

    const int code = app.exec();
    instance::release(listener);
    return code;
}
