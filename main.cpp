#include "host.hpp"
#include <QApplication>
#include <QFile>
#include <QDebug>

int main(int argc, char **argv)
{
    QStringList args;
    for (int i = 1; i < argc; ++i) args << QString::fromLocal8Bit(argv[i]);
    QString style;
    if (args.size() >= 2 && args.first() == "--stylesheet") {
        args.removeFirst();
        QFile file(args.takeFirst());
        if (!file.open(QIODevice::ReadOnly)) {
            qCritical().noquote() << "jqt:" << file.errorString();
            return 2;
        }
        style = QString::fromUtf8(file.readAll());
    }
    if (args.size() < 2 || args.takeFirst() != "--") {
        qCritical("usage: jqt-host [--stylesheet theme.qss] -- ject run [arguments]");
        return 2;
    }
    const auto program = args.takeFirst();
    int ac = 1;
    char *av[] = {argv[0], nullptr};
    QApplication app(ac, av);
    if (!style.isEmpty()) {
        app.setStyle("Fusion");
        app.setStyleSheet(style);
    }
    Host host(program, args);
    QObject::connect(&app, &QApplication::aboutToQuit, &host, &Host::shutdown);
    return app.exec();
}
