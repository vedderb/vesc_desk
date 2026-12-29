/*
    Copyright 2026 Benjamin Vedder	benjamin@vedder.se

    This file is part of RepoWatch.

    RepoWatch is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    RepoWatch is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
    */

#include "agentclient.h"
#include "mainwindow.h"
#include "reposet.h"
#include "theme.h"
#include "version.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QProcess>
#include <QSettings>
#include <cstdio>
#include <memory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

#ifdef Q_OS_WIN
// A program with a window has no output on Windows. Take the one of the console that it was started from, unless the
// output goes to a file or another program.
static void useConsole()
{
    if (!GetStdHandle(STD_OUTPUT_HANDLE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE *file;
        freopen_s(&file, "CONOUT$", "w", stdout);
        freopen_s(&file, "CONOUT$", "w", stderr);
    }
}
#endif

// Where the main window keeps its state. It also has which window was used last.
static QSettings mainSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral(APP_NAME), QStringLiteral(APP_NAME));
}

int main(int argc, char *argv[])
{
    QCoreApplication::setApplicationName(QStringLiteral(APP_NAME));

    // The commands do not need a display
    if (argc > 1) {
        const QString first = QString::fromLocal8Bit(argv[1]);
        const bool help = first == "help"_L1 || first == "--help"_L1 || first == "-h"_L1;
#ifdef Q_OS_WIN
        useConsole();
#endif
        if (help || first == "--version"_L1 || isAgentCommand(first)) {
            QCoreApplication app(argc, argv);
            if (help) {
                fputs(helpText(u"repowatch"_s).toUtf8().constData(), stdout);
                return 0;
            } else if (first == "--version"_L1) {
                printf("%s %s\n", APP_NAME, buildVersion());
                return 0;
            }
            return runAgentCommand(QCoreApplication::arguments().mid(1));
        }
    }

    useOwnPlatformTheme();
    QApplication app(argc, argv);
#ifdef Q_OS_LINUX
    qunsetenv("QT_QPA_PLATFORMTHEME"); // Not for the programs that are started from here
#endif
    QApplication::setWindowIcon(QIcon(u":/repowatch.png"_s));
    QApplication::setDesktopFileName(u"repowatch"_s);
    QString settings;
    QString set;
    QStringList folders;
    bool last = true; // Go on with the window that was used last
    const QStringList arguments = QApplication::arguments();
    for (qsizetype i = 1; i < arguments.size(); i++) {
        last = false;
        if (arguments[i] == "--main"_L1) {
            continue;
        } else if (arguments[i] == "--settings"_L1 && i + 1 < arguments.size()) {
            settings = arguments[++i];
        } else if (arguments[i].startsWith(u'-')) {
            fprintf(stderr, "%s is not known. See --help.\n", qPrintable(arguments[i]));
            return 1;
        } else if (arguments[i].endsWith(".repowatch"_L1) && QFileInfo(arguments[i]).isFile()) {
            settings = QFileInfo(arguments[i]).absoluteFilePath();
        } else if (arguments[i].endsWith(".md"_L1, Qt::CaseInsensitive) && QFileInfo(arguments[i]).isFile()) {
            set = QFileInfo(arguments[i]).absoluteFilePath();
            settings = settingsForSet(set);
        } else if (!QFileInfo(arguments[i]).isDir()) {
            fprintf(stderr, "%s is not a folder, a .md file or a .repowatch file. See --help.\n", qPrintable(arguments[i]));
            return 1;
        } else {
            folders.append(QDir::current().absoluteFilePath(arguments[i]));
        }
    }
    if (last) {
        const QString file = mainSettings().value("lastWindow"_L1).toString();
        settings = QFileInfo::exists(file) ? file : QString();
    }
    if (activateOther(windowIdFor(settings), folders, !set.isEmpty())) {
        return 0;
    }
    if (!set.isEmpty()) {
        QSettings file(settings, QSettings::IniFormat);
        file.setValue("set"_L1, set);
        file.setValue("openAll"_L1, true);
    }

    applyTheme(isLightWanted());
    auto window = std::make_unique<MainWindow>(settings);
    window->show();
    auto rememberLast = [file = settings.isEmpty() ? QString() : QFileInfo(settings).absoluteFilePath()]() {
        mainSettings().setValue("lastWindow"_L1, file);
    };
    rememberLast();
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, window.get(), [rememberLast](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            rememberLast();
        }
    });
    if (!folders.isEmpty()) {
        window->addFolders(folders, false);
    }
    const int code = QApplication::exec();
    const bool restart = window->wantsRestart();
    const QStringList restartArguments = window->restartArguments();
    window.reset(); // Everything is saved and the new one can have the socket
    if (restart && !QProcess::startDetached(programPath(), restartArguments)) {
        fprintf(stderr, "%s could not be started\n", qPrintable(programPath()));
        return 1;
    }
    return code;
}
