#include "mainwindow.h"

#include <QApplication>
#include <QFile>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Camel"));
    app.setApplicationVersion(QStringLiteral("0.2.0"));
    app.setOrganizationName(QStringLiteral("Camel"));
    QIcon appIcon;
    for (const int s : {16, 24, 32, 48, 64, 128, 256, 512}) {
        const QString path = QStringLiteral(":/assets/icons/camel-%1.png").arg(s);
        appIcon.addFile(path, QSize(s, s));
    }
    app.setWindowIcon(appIcon);
    app.setStyle(QStringLiteral("Fusion"));

    QFile styleFile(QStringLiteral(":/style.qss"));
    if (styleFile.open(QFile::ReadOnly | QFile::Text)) {
        app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
        styleFile.close();
    }

    MainWindow window;
    window.show();
    return app.exec();
}
