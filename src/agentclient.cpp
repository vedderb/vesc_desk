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
#include "reposet.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QThread>
#include <cstdio>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace {

constexpr int answerMs = 60000;
constexpr int restartMs = 30000;

void print(FILE *file, const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    fwrite(bytes.constData(), 1, size_t(bytes.size()), file);
    if (!bytes.endsWith('\n')) {
        fputc('\n', file);
    }
    fflush(file);
}

int fail(const QString &text)
{
    print(stderr, text);
    return 1;
}

// Sends the request and waits for the answer, which is empty when there is none
QJsonObject ask(QLocalSocket &socket, const QJsonObject &request, int timeout)
{
    socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    socket.flush();
    while (!socket.canReadLine()) {
        if (!socket.waitForReadyRead(timeout)) {
            return QJsonObject();
        }
    }
    return QJsonDocument::fromJson(socket.readLine()).object();
}

QString connectError(QLocalSocket::LocalSocketError error, const QString &window)
{
    const QString start = u"Go on without the window, or ask the user to open RepoWatch with: %1"_s
                              .arg(shellQuoted(programPath()));
    if (error == QLocalSocket::ServerNotFoundError || error == QLocalSocket::ConnectionRefusedError) {
        if (!QFileInfo(QFileInfo(socketPath(window)).path()).isReadable()) {
            return u"The folder of the socket, %1, can not be reached from here, for example as this runs in a sandbox. "
                   "Go on without the window, or run this outside of the sandbox."_s.arg(QFileInfo(socketPath(window)).path());
        }
        return u"No RepoWatch window with the ID %1 is open. "_s.arg(window) + start;
    }
    return u"RepoWatch is open, but it can not be reached from here, for example as this runs in a sandbox. "
           "Go on without the window, or run this outside of the sandbox."_s;
}

// The files of the sockets are still there when a window did not end as it should
QStringList openWindows()
{
    QStringList windows;
#ifdef Q_OS_UNIX
    const QFileInfo any(socketPath(u"*"_s));
    const QStringList files = any.dir().entryList({any.fileName()}, QDir::System);
    for (const QString &file : files) {
        const QString window = file.section(u'-', 1).section(u'.', 0, 0);
        QLocalSocket socket;
        socket.connectToServer(socketPath(window));
        if (socket.waitForConnected(500)) {
            windows.append(window);
        }
    }
#endif
    return windows;
}

} // namespace

QString shellQuoted(const QString &text)
{
    static const QRegularExpression plain(u"^[\\w@%+=:,./-]+$"_s);
    return plain.match(text).hasMatch() ? text : u'\'' + QString(text).replace(u'\'', "'\\''"_L1) + u'\'';
}

QString programPath()
{
    // An AppImage runs from a folder that is only there while it runs. The variables can also be from another AppImage
    // that started this one.
    const QString file = QCoreApplication::applicationFilePath();
    const QString image = qEnvironmentVariable("APPIMAGE");
    const QString folder = qEnvironmentVariable("APPDIR");
    return !image.isEmpty() && !folder.isEmpty() && file.startsWith(folder + u'/') ? image : file;
}

QString windowIdFor(const QString &settingsFile)
{
    if (settingsFile.isEmpty()) {
        return u"main"_s;
    }
    const QByteArray path = QFileInfo(settingsFile).absoluteFilePath().toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(path, QCryptographicHash::Sha1).toHex().left(6));
}

QString socketPath(const QString &window)
{
    const QString name = QStringLiteral(APP_NAME).toLower() + u'-' + window;
#ifdef Q_OS_UNIX
    // Only this user can open what is in this folder. The variable can be missing for an agent.
    QString folder = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (folder.isEmpty()) {
        folder = u"/run/user/%1"_s.arg(getuid());
        if (!QFileInfo(folder).isDir()) {
            folder = QDir::homePath() + u"/.cache"_s;
        }
    }
    return folder + u'/' + name + u".socket"_s;
#else
    return name + u'-' + qEnvironmentVariable("USERNAME");
#endif
}

bool isAgentCommand(const QString &name)
{
    return QStringList{u"show"_s, u"status"_s, u"add"_s, u"clear"_s, u"wait"_s, u"attach"_s, u"check"_s}.contains(name);
}

QString helpText(const QString &program)
{
    return uR"(Shows the changes in git repositories and worktrees while they are made.

  %1                    Go on with the window that was used last, with everything as it was
  %1 <folder>...        Add the repositories to the list of the main window
  %1 <file>.md          Open the set of repositories that a Markdown file describes, in a window of its own.
  %1 <file>.repowatch   Open a window that was saved

A set of repositories is a Markdown file with one list item for each, which starts with a link to its folder. The folder is
relative to the file. The text after it says what the repository is, for the user and for agents. The rest is free text.

      # Kettle
      - [firmware](../firmware): Runs in the kettle, C
      - [app](../app): The program for phones. Its protocol.cpp has to fit to protocol.c of the firmware

  %1 check <file>.md    Say which repositories are in it and what is wrong with them. Needs no window.

Commands for agents. They change what the window shows, never a file or a repository. The user has to allow them with
Agents in the window.

  %1 show <place>...    Show one or more places, with notes that the user can step through.
      A place is a file, file:line, file:first-last or the folder of a repository. These can come after each place:
        --note "text"       Shown at the place. Plain text.
        --changes           The changes of the file and not the whole file
        --commit <commit>   The changes in this commit. With a line the file as it was then.
      Example: %1 show src/net.cpp:120-134 --note "The retry is here" src/net.h:20 --note "The limit"
  %1 status             What the user sees now: file, lines, selection, tabs and repositories
  %1 add <folder>...    Add repositories or worktrees to the list
  %1 clear              Remove the places that were shown
  %1 wait               Wait until the user sends something from the window, print it and end. Run it in the
                               background, and again after each request.
  %1 attach <id>        Check the connection to the window with this ID, and say what can be done with it

  --name <name>                Who you are, for the user to see, e.g. "Claude"
  --window <id>                Which window, when several are open
  --main                       Open the main window and not the one that was used last
  --version
)"_s.arg(program);
}

// For who writes the file by hand
static int checkSet(const QString &file)
{
    if (!QFileInfo(file).isFile()) {
        return fail(u"%1 does not exist"_s.arg(file));
    }
    const RepoSet set = readRepoSet(file);
    if (set.repos.isEmpty()) {
        return fail(u"There are no repositories in %1. Each one is a list item that starts with a link to its folder, such as:\n"
                    "- [firmware](../firmware): What it is"_s.arg(file));
    }
    QString text = u"%1, %2 in the set:\n"_s.arg(set.title.isEmpty() ? u"No title"_s : set.title).arg(set.repos.size());
    int wrong = 0;
    for (const RepoSet::Entry &repo : set.repos) {
        const bool exists = QFileInfo(repo.path).isDir();
        const bool ok = exists && !findRepository(repo.path).isEmpty();
        wrong += !ok;
        text += u"- %1: %2\n"_s.arg(repo.path, !exists ? u"WRONG, the folder does not exist"_s
                                     : !ok ? u"WRONG, this is not a git repository"_s
                                     : repo.about.isEmpty() ? u"ok, but nothing says what it is"_s : u"ok, "_s + repo.about);
    }
    if (wrong > 0) {
        return fail(text + u"%1 of them can not be shown"_s.arg(wrong));
    }
    print(stdout, text + u"Open it with: %1 %2"_s.arg(shellQuoted(programPath()), shellQuoted(QFileInfo(file).absoluteFilePath())));
    return 0;
}

bool activateOther(const QString &window, const QStringList &folders, bool all)
{
    QLocalSocket socket;
    socket.connectToServer(socketPath(window));
    if (!socket.waitForConnected(1000)) {
        return false;
    }
    QJsonObject request{{u"command"_s, u"open"_s}, {u"folders"_s, QJsonArray::fromStringList(folders)},
                        {u"all"_s, all}};
    // From the desktop that started this, so that the other one is allowed to take the focus
    for (const char *name : {"XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID"}) {
        request.insert(QString::fromLatin1(name), qEnvironmentVariable(name));
    }
    return !ask(socket, request, 3000).isEmpty();
}

int runAgentCommand(const QStringList &arguments)
{
    const QString command = arguments[0];
    if (command == "check"_L1) {
        return arguments.size() == 2 ? checkSet(arguments[1]) : fail(u"check needs a .md file. See --help."_s);
    }
    const QString folder = QDir::currentPath();
    QString window;
    QString name = qEnvironmentVariableIsSet("CLAUDECODE") ? u"Claude"_s : u"An agent"_s;
    QJsonArray places;

    // file, file:12 or file:12-34
    static const QRegularExpression range(u"^(.*?):(\\d+)(?:[-:](\\d+))?$"_s);
    for (qsizetype i = 1; i < arguments.size(); i++) {
        const QString &argument = arguments[i];
        if (argument.startsWith("--"_L1)) {
            const bool changes = argument == "--changes"_L1;
            const bool forPlace = changes || argument == "--note"_L1 || argument == "--commit"_L1;
            if (!forPlace && argument != "--name"_L1 && argument != "--window"_L1) {
                return fail(u"%1 is not known. See --help."_s.arg(argument));
            } else if (forPlace && places.isEmpty()) {
                return fail(u"%1 has to come after a place"_s.arg(argument));
            } else if (!changes && i + 1 >= arguments.size()) {
                return fail(u"%1 needs a value"_s.arg(argument));
            }
            const QString value = changes ? QString() : arguments[++i];
            if (argument == "--name"_L1) {
                name = value;
            } else if (argument == "--window"_L1) {
                window = value;
            } else {
                QJsonObject place = places.last().toObject();
                place.insert(argument.mid(2), changes ? QJsonValue(true) : QJsonValue(value));
                places.removeLast();
                places.append(place);
            }
        } else if (command == "attach"_L1) {
            window = argument;
        } else {
            QString path = argument;
            QJsonObject place;
            const QRegularExpressionMatch match = range.match(argument);
            if (match.hasMatch() && !QFileInfo::exists(argument)) {
                path = match.captured(1);
                place.insert(u"first"_s, match.captured(2).toInt());
                place.insert(u"last"_s, match.captured(match.capturedLength(3) ? 3 : 2).toInt());
            }
            place.insert(u"path"_s, QDir::cleanPath(QDir(folder).absoluteFilePath(path)));
            places.append(place);
        }
    }
    if ((command == "show"_L1 || command == "add"_L1) && places.isEmpty()) {
        return fail(u"%1 needs a file or a folder. See --help."_s.arg(command));
    }

    if (window.isEmpty()) {
        const QStringList open = openWindows();
        if (open.size() > 1 && !open.contains("main"_L1)) {
            return fail(u"Several windows are open. Choose one with --window <id>: %1"_s.arg(open.join(u", "_s)));
        }
        window = open.size() == 1 ? open[0] : u"main"_s;
    }

    QLocalSocket socket;
    QJsonObject answer;
    QElapsedTimer sinceRestart;
    do {
        socket.connectToServer(socketPath(window));
        if (!socket.waitForConnected(3000)) {
            if (sinceRestart.isValid() && sinceRestart.elapsed() < restartMs) {
                QThread::msleep(200);
                continue;
            }
            return fail(connectError(socket.error(), window));
        }
        answer = ask(socket, {{u"command"_s, command}, {u"name"_s, name}, {u"folder"_s, folder}, {u"places"_s, places}},
                     command == "wait"_L1 ? -1 : answerMs);
        if (answer.value("restart"_L1).toBool()) { // The window is there again in a moment
            sinceRestart.start();
            socket.abort();
        }
    } while (!answer.contains("ok"_L1) && sinceRestart.isValid() && sinceRestart.elapsed() < restartMs);
    if (answer.isEmpty()) {
        return fail(command == "wait"_L1 ? u"The window was closed"_s : u"The window does not answer"_s);
    }
    const QString text = answer.value("text"_L1).toString();
    if (!answer.value("ok"_L1).toBool()) {
        return fail(text);
    }
    print(stdout, text);
    return 0;
}
