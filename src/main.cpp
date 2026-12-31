/*
    Copyright 2026 Benjamin Vedder	benjamin@vedder.se

    This file is part of VESC Desk.

    VESC Desk is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    VESC Desk is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
    */

#include "agentclient.h"
#include "agentserver.h"
#ifdef HAS_TERMINAL
#include "keptterminals.h"
#include "remotelink.h"
#endif
#include "mainwindow.h"
#include "reposet.h"
#include "theme.h"
#include "version.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QIcon>
#include <QLockFile>
#include <QProcess>
#include <cstdio>
#include <memory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif
#ifdef Q_OS_LINUX
#include <fcntl.h>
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

#ifdef Q_OS_LINUX
// An AppImage gives the program a file that keeps it mounted while the file is open. The programs that are started from here must not
// get it, or what was mounted would stay after each restart.
static void keepFilesFromPrograms()
{
    const QStringList files = QDir(u"/proc/self/fd"_s).entryList(QDir::Files | QDir::System | QDir::NoDotAndDotDot);
    for (const QString &file : files) {
        const int number = file.toInt();
        if (number > 2) {
            fcntl(number, F_SETFD, FD_CLOEXEC);
        }
    }
}
#endif

constexpr int otherMs = 10000;

// restart is set to the program that comes after this one, if any
static int run(int argc, char *argv[], QString &restart)
{
    QCoreApplication::setApplicationName(QStringLiteral(PROGRAM_NAME));

    // The commands do not need a display
    if (argc > 1) {
        // The options can also be before the command
        int command = 1;
        while (command + 2 < argc && (qstrcmp(argv[command], "--name") == 0 || qstrcmp(argv[command], "--tab") == 0)) {
            command += 2;
        }
        const QString first = QString::fromLocal8Bit(argv[command]);
        const bool help = first == "help"_L1 || first == "--help"_L1 || first == "-h"_L1;
#ifdef Q_OS_WIN
        useConsole();
#endif
        if (help || first == "--version"_L1 || first == "link"_L1 || isAgentCommand(first)) {
            QCoreApplication app(argc, argv);
            if (help) {
                fputs(helpText(u"vesc_desk"_s).toUtf8().constData(), stdout);
                return 0;
            } else if (first == "--version"_L1) {
                printf("%s %s\n", APP_NAME, buildVersion());
                return 0;
            }
#ifdef HAS_TERMINAL
            if (first == "link"_L1) {
                return runLink();
            }
#endif
            const QStringList arguments = QCoreApplication::arguments();
            return runAgentCommand(arguments.mid(command) + arguments.mid(1, command - 1));
        }
    }

    QApplication app(argc, argv);
    QApplication::setWindowIcon(QIcon(u":/vesc_desk.png"_s));
    QApplication::setDesktopFileName(u"vesc_desk"_s);
    QStringList paths;
    const QStringList arguments = QApplication::arguments().mid(1);
    for (const QString &argument : arguments) {
        const QFileInfo info(argument);
        const bool isFile = info.isFile() && (isMarkdown(argument) || argument.endsWith(".vesc_desk"_L1));
        if (!isFile && !info.isDir()) {
            fprintf(stderr, "%s is not a folder, a .md file or a .vesc_desk file. See --help.\n", qPrintable(argument));
            return 1;
        }
        paths.append(QDir::cleanPath(info.absoluteFilePath()));
    }
    QDir().mkpath(QFileInfo(lockPath()).path());
    QLockFile lock(lockPath()); // Until this function ends
    lock.setStaleLockTime(0);
    QElapsedTimer timer;
    timer.start();
    do { // The other one can be starting now
        if (activateOther(paths)) {
            return 0;
        }
    } while (!lock.tryLock(100) && lock.error() == QLockFile::LockFailedError && timer.elapsed() < otherMs);
    if (!lock.isLocked() && lock.error() == QLockFile::LockFailedError) {
        fprintf(stderr, "%s runs already, but does not answer\n", APP_NAME);
        return 1;
    }

    applyTheme(isLightWanted(), zoomWanted());
#ifdef HAS_TERMINAL
    receiveKeptTerminals();
#endif
    auto window = std::make_unique<MainWindow>();
#ifdef HAS_TERMINAL
    endKeptTerminals(); // Their tab is not there any more
#endif
    new AgentServer(window.get());
    window->show();
    window->lookForUpdates();
    window->open(paths);
    const int code = QApplication::exec();
    if (window->wantsRestart()) {
        restart = programPath();
        window->keepTerminals();
    }
    return code; // Everything is saved then and the new one can have the socket
}

int main(int argc, char *argv[])
{
#ifdef Q_OS_LINUX
    keepFilesFromPrograms();
#endif
    QString restart;
    const int code = run(argc, argv, restart);
    if (restart.isEmpty()) {
        return code;
    }
#ifdef HAS_TERMINAL
#ifdef Q_OS_LINUX
    keepFilesFromPrograms(); // Whatever was opened meanwhile
#endif
    replaceProgram(restart);
#else
    if (QProcess::startDetached(restart, {})) {
        return code;
    }
#endif
    fprintf(stderr, "%s could not be started\n", qPrintable(restart));
    return 1;
}
