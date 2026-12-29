#include "mainwindow.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QIcon>
#include <QPainter>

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
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral(APP_NAME));
    QApplication::setApplicationVersion(QStringLiteral(APP_VERSION));
    QApplication::setWindowIcon(makeIcon());

    QCommandLineParser parser;
    parser.setApplicationDescription(u"Shows the changes in git repositories and worktrees while they are made."_s);
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(u"folders"_s, u"Repositories or worktrees to add to the list."_s, u"[folders...]"_s);
    QCommandLineOption settings(u"settings"_s, u"Use this file for the settings."_s, u"file"_s);
    parser.addOption(settings);
    parser.process(app);

    MainWindow window(parser.value(settings));
    window.show();
    QStringList folders = parser.positionalArguments();
    if (!folders.isEmpty()) {
        for (QString &folder : folders) {
            folder = QDir::current().absoluteFilePath(folder);
        }
        window.addFolders(folders, false);
    }
    return app.exec();
}
