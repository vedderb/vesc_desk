#include "agentclient.h"
#include "mainwindow.h"
#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QPainter>
#include <cstdio>

using namespace Qt::StringLiterals;

static QIcon makeIcon()
{
    QPixmap pixmap(128, 128);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x2b, 0x35, 0x42));
    painter.drawRoundedRect(4, 4, 120, 120, 22, 22);
    const QColor green(0x5f, 0xc9, 0x78), red(0xf0, 0x75, 0x6e), gray(0x8a, 0x97, 0xa6);
    const struct { int width; QColor color; } rows[] = {{60, gray}, {84, red}, {74, green}, {88, green}, {48, gray}};
    for (int i = 0; i < 5; i++) {
        painter.setBrush(rows[i].color);
        painter.drawRoundedRect(20, 22 + 18 * i, rows[i].width, 11, 4, 4);
    }
    return pixmap;
}

int main(int argc, char *argv[])
{
    QCoreApplication::setApplicationName(QStringLiteral(APP_NAME));
    QCoreApplication::setApplicationVersion(QStringLiteral(APP_VERSION));

    // The commands do not need a display
    if (argc > 1) {
        const QString first = QString::fromLocal8Bit(argv[1]);
        const bool help = first == "help"_L1 || first == "--help"_L1 || first == "-h"_L1;
        if (help || first == "--version"_L1 || isAgentCommand(first)) {
            QCoreApplication app(argc, argv);
            if (help) {
                fputs(helpText(u"repowatch"_s).toUtf8().constData(), stdout);
                return 0;
            } else if (first == "--version"_L1) {
                printf(APP_NAME " " APP_VERSION "\n");
                return 0;
            }
            return runAgentCommand(QCoreApplication::arguments().mid(1));
        }
    }

    QApplication app(argc, argv);
    QApplication::setWindowIcon(makeIcon());
    QString settings;
    QStringList folders;
    const QStringList arguments = QApplication::arguments();
    for (qsizetype i = 1; i < arguments.size(); i++) {
        if (arguments[i] == "--settings"_L1 && i + 1 < arguments.size()) {
            settings = arguments[++i];
        } else if (arguments[i].startsWith(u'-')) {
            fprintf(stderr, "%s is not known. See --help.\n", qPrintable(arguments[i]));
            return 1;
        } else {
            folders.append(QDir::current().absoluteFilePath(arguments[i]));
        }
    }
    if (activateOther(windowIdFor(settings), folders)) {
        return 0;
    }

    MainWindow window(settings);
    window.show();
    if (!folders.isEmpty()) {
        window.addFolders(folders, false);
    }
    return QApplication::exec();
}
