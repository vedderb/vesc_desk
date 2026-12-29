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

#include "agents.h"
#include "agentclient.h"
#include "diffview.h"
#include "mainwindow.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 maxRequest = 1 << 20;

struct Place {
    QString path;
    int first = 0, last = 0;
    QString note, commit;
    bool changes = false;

    // Found by resolve
    QString repo;
    QString file; // Relative to the repository, empty for all of it
    QString text; // Of the first line
    QString error;
};

// Finds the repository and checks that what was asked for is there. Waits for git.
void resolve(Place &place)
{
    QFileInfo info(place.path);
    const bool exists = info.exists();
    const bool isFolder = info.isDir();
    QString folder = isFolder ? place.path : info.path();
    while (!QFileInfo(folder).isDir() && folder.size() > 1) {
        folder = QFileInfo(folder).path();
    }
    place.repo = findRepository(folder);
    if (place.repo.isEmpty()) {
        place.error = exists ? u"%1 is not in a git repository"_s.arg(place.path) : u"%1 does not exist"_s.arg(place.path);
        return;
    }
    if (!isFolder) {
        const QString real = QFileInfo(folder).canonicalFilePath() + place.path.mid(folder.size());
        place.file = QDir(place.repo).relativeFilePath(real);
    }

    if (!place.commit.isEmpty()) {
        const GitResult commit = runGit(place.repo, {u"rev-parse"_s, u"--verify"_s, u"--quiet"_s, u"--end-of-options"_s,
                                                     place.commit + u"^{commit}"_s});
        if (!commit.ok) {
            place.error = u"%1 is not a commit in %2"_s.arg(place.commit, place.repo);
            return;
        }
        place.commit = QString::fromLatin1(commit.out.left(12)); // HEAD would be another one later
        place.changes = place.first == 0;
    } else if (!exists) {
        const GitResult known = runGit(place.repo, {u"rev-list"_s, u"-1"_s, u"HEAD"_s, u"--"_s, place.file});
        if (known.out.isEmpty()) {
            place.error = u"%1 does not exist"_s.arg(place.path);
            return;
        }
        place.changes = true; // It was removed
    }

    if (place.first > 0 && !place.file.isEmpty() && !place.changes) {
        DiffRequest request;
        request.path = place.repo;
        request.file = place.file;
        request.wholeFile = true;
        request.commit = place.commit;
        const Diff diff = readDiff(request);
        const int count = diff.lines.isEmpty() ? 0 : diff.lines.last().newNumber;
        if (!diff.error.isEmpty()) {
            place.error = diff.error;
        } else if (count > 0 && place.first > count) {
            place.error = u"%1 only has %2 lines"_s.arg(place.path).arg(count);
        } else if (count > 0) {
            place.last = std::clamp(place.last, place.first, count);
            place.text = diff.lines[place.first - 1].text.trimmed().left(100);
        }
    }
}

QString lineRange(int first, int last)
{
    return first <= 0 ? QString() : last > first ? u" lines %1-%2"_s.arg(first).arg(last) : u" line %1"_s.arg(first);
}

} // namespace

Agents::Agents(const QString &windowId, MainWindow *window) : QObject(window), mWindowId(windowId), mWindow(window)
{
    mPool.setMaxThreadCount(1);
    mPool.setExpiryTimeout(5000);
    mServer.setSocketOptions(QLocalServer::UserAccessOption);
    const QString path = socketPath(windowId);
    if (!mServer.listen(path)) {
        QLocalServer::removeServer(path); // From one that crashed. When one still runs this one was not started, see main.
        mServer.listen(path);
    }
    connect(&mServer, &QLocalServer::newConnection, this, &Agents::newConnection);
}

Agents::~Agents()
{
    const auto sockets = findChildren<QLocalSocket *>();
    for (QLocalSocket *socket : sockets) {
        socket->disconnect(this);
    }
}

void Agents::newConnection()
{
    while (QLocalSocket *socket = mServer.nextPendingConnection()) {
        socket->setParent(this);
        connect(socket, &QLocalSocket::disconnected, this, [this, socket]() {
            if (mWaiting.removeIf([&](const Waiting &waiting) { return waiting.socket == socket; })) {
                emit changed();
            }
            socket->deleteLater();
        });
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]() {
            if (socket->canReadLine()) {
                handle(socket, QJsonDocument::fromJson(socket->readLine()).object());
            } else if (socket->bytesAvailable() > maxRequest) {
                socket->abort();
            }
        });
    }
}

void Agents::answer(QLocalSocket *socket, bool ok, const QString &text)
{
    const QJsonObject object{{u"ok"_s, ok}, {u"text"_s, text}};
    socket->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
    socket->flush();
    socket->disconnectFromServer();
}

QString Agents::command(const QString &name) const
{
    return shellQuoted(programPath()) + u' ' + name + (mWindowId == "main"_L1 ? QString() : u" --window "_s + mWindowId);
}

void Agents::setAllowed(bool allowed)
{
    if (allowed == mAllowed) {
        return;
    }
    mAllowed = allowed;
    if (!allowed) {
        const auto waiting = mWaiting;
        mWaiting.clear();
        for (const Waiting &one : waiting) {
            answer(one.socket, false, u"The user turned off the access for agents"_s);
        }
    }
    emit changed();
}

void Agents::sayRestart()
{
    const auto waiting = mWaiting;
    mWaiting.clear();
    for (const Waiting &one : waiting) {
        one.socket->write("{\"restart\":true}\n");
        one.socket->flush();
        one.socket->disconnectFromServer();
    }
}

bool Agents::send(const Waiting &to, const QString &text)
{
    for (qsizetype i = 0; i < mWaiting.size(); i++) {
        if (mWaiting[i].socket == to.socket) {
            const Waiting waiting = mWaiting.takeAt(i);
            answer(waiting.socket, true, text + u"\n\nTo get what the user sends next, run this in the background again:\n%1\n"_s
                   .arg(command(u"wait"_s)));
            mLastAction = tr("%1 got your request").arg(waiting.name);
            emit changed();
            return true;
        }
    }
    return false;
}

void Agents::handle(QLocalSocket *socket, const QJsonObject &request)
{
    const QString command = request.value("command"_L1).toString();
    if (command == "open"_L1) { // The program was started again
        answer(socket, true, QString());
        for (const char *name : {"XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID"}) {
            const QString token = request.value(QLatin1StringView(name)).toString();
            token.isEmpty() ? qunsetenv(name) : qputenv(name, token.toUtf8());
        }
        mWindow->bringForward();
        const QStringList folders = request.value("folders"_L1).toVariant().toStringList();
        if (request.value("all"_L1).toBool()) {
            mWindow->readSet(true);
        }
        if (!folders.isEmpty()) {
            mWindow->addFolders(folders, false);
        }
        return;
    }

    const QString folder = request.value("folder"_L1).toString();
    QString name = request.value("name"_L1).toString().simplified().left(40);
    name = tr("%1 in %2").arg(name.isEmpty() ? tr("An agent") : name, folder.section(u'/', -1));
    if (!mAllowed) {
        emit asked(name);
        answer(socket, false, u"The user has not allowed agents to use this window yet. It asks them now, or they can turn on "
                              "Agents in it. Try again when they have, or go on without the window."_s);
        return;
    }

    const QJsonArray places = request.value("places"_L1).toArray();
    if (command == "show"_L1 || command == "add"_L1) {
        show(socket, name, places, command == "add"_L1);
    } else if (command == "status"_L1) {
        mLastAction = tr("%1 looked at what is open").arg(name);
        answer(socket, true, status());
        emit changed();
    } else if (command == "clear"_L1) {
        mWindow->clearPlaces();
        answer(socket, true, u"The places were removed"_s);
    } else if (command == "attach"_L1) {
        mLastAction = tr("%1 connected").arg(name);
        answer(socket, true, u"You are connected to the RepoWatch window %1.\n\n%2\nUse the commands below with %3%4\n\n%5"_s
               .arg(mWindowId, status(), shellQuoted(programPath()),
                    mWindowId == "main"_L1 ? QString() : u" and add --window "_s + mWindowId, helpText(u"repowatch"_s)));
        emit changed();
    } else if (command == "wait"_L1) {
        mWaiting.append({socket, name, folder});
        emit changed();
    } else {
        answer(socket, false, u"%1 is not known"_s.arg(command));
    }
}

void Agents::show(QLocalSocket *socket, const QString &name, const QJsonArray &array, bool onlyAdd)
{
    QList<Place> places;
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        Place place;
        place.path = object.value("path"_L1).toString();
        place.first = object.value("first"_L1).toInt();
        place.last = std::max(place.first, object.value("last"_L1).toInt());
        place.note = object.value("note"_L1).toString().left(4000);
        place.commit = object.value("commit"_L1).toString();
        place.changes = object.value("changes"_L1).toBool();
        places.append(place);
    }
    mPool.start([this, socket = QPointer<QLocalSocket>(socket), name, places, onlyAdd]() mutable {
        for (Place &place : places) {
            resolve(place);
        }
        // The pool is a part of this, which waits for it before it is gone
        QMetaObject::invokeMethod(this, [this, socket, name, places, onlyAdd]() {
            QStringList lines;
            QList<Location> locations;
            bool ok = true;
            for (const Place &place : places) {
                if (!place.error.isEmpty()) {
                    lines.append(place.error);
                    ok = false;
                    continue;
                }
                Location location{mWindow->addRepo(place.repo), onlyAdd ? QString() : place.file};
                location.wholeFile = !place.file.isEmpty() && !place.changes;
                location.commit = place.commit;
                location.firstLine = place.first;
                location.lastLine = place.last;
                location.note = place.note;
                locations.append(location);
                lines.append(u"%1. %2%3%4"_s.arg(locations.size()).arg(place.file.isEmpty() ? place.repo : place.path,
                             lineRange(place.first, place.last), place.text.isEmpty() ? QString() : u": "_s + place.text));
            }
            if (!locations.isEmpty()) {
                if (!onlyAdd) {
                    mWindow->showPlaces(locations.size() == 1 ? tr("%1 shows you a place").arg(name)
                                        : tr("%1 shows you %2 places").arg(name).arg(locations.size()), locations);
                    if (mWindow->isMinimized()) {
                        lines.append(u"The window is minimized, so tell the user to look at it."_s);
                    }
                }
                const QString file = locations.first().path.section(u'/', -1);
                mLastAction = onlyAdd ? tr("%1 added %2").arg(name, locations.first().repo->name())
                              : tr("%1 showed %2").arg(name, file.isEmpty() ? locations.first().repo->name() : file);
                emit changed();
            }
            if (socket) {
                answer(socket, ok, (locations.isEmpty() ? QString() : onlyAdd ? u"In the list:\n"_s : u"Shown:\n"_s)
                       + lines.join(u'\n'));
            }
        }, Qt::QueuedConnection);
    });
}

QString Agents::describe(const Location &location)
{
    const Repo *repo = location.repo;
    const RepoState &state = repo->state();
    QString text = u"- "_s + repo->path() + (location.path.isEmpty() ? QString() : u'/' + location.path)
                   + lineRange(location.firstLine, location.lastLine) + u"\n  "_s;
    if (!location.commit.isEmpty()) {
        text += (location.wholeFile ? u"as it was in commit %1"_s : u"the changes in commit %1"_s).arg(location.commit);
    } else if (location.wholeFile) {
        text += u"the whole file"_s;
    } else {
        text += (location.path.isEmpty() ? u"all changes"_s : u"its changes"_s)
                + (state.base.isEmpty() ? u" that are not committed"_s
                                        : u" since %1 (commit %2)"_s.arg(state.base, state.against.left(12)));
    }
    text += u"; repository %1"_s.arg(repo->path());
    if (!state.project.isEmpty() && state.project != repo->name()) {
        text += u", a worktree of "_s + state.project;
    }
    return text + u", branch "_s + state.branch + u'\n';
}

QString Agents::status() const
{
    Viewer *viewer = mWindow->viewer();
    const Location current = viewer->current();
    QString text;
    if (!current.repo) {
        text = u"The window shows nothing now.\n"_s;
    } else {
        text = u"The user sees:\n"_s + describe(current);
        const auto visible = viewer->view()->visibleNumbers();
        const auto selected = viewer->view()->selectedNumbers();
        if (!current.path.isEmpty() && visible.first > 0) {
            text += u"  on the screen:%1\n"_s.arg(lineRange(visible.first, visible.second));
        }
        if (!current.path.isEmpty() && selected.first > 0) {
            text += u"  selected:%1\n"_s.arg(lineRange(selected.first, selected.second));
        }
        text += u"Open tabs:\n"_s;
        const QList<Location> tabs = viewer->openTabs();
        for (const Location &tab : tabs) {
            text += describe(tab);
        }
    }
    text += u"Repositories in the list:\n"_s;
    for (const Repo *repo : mWindow->model()->repos()) {
        const RepoState &state = repo->state();
        text += u"- %1, branch %2, %3 changed files%4\n"_s.arg(repo->path(), state.branch).arg(state.fileCount)
                .arg(state.base.isEmpty() ? QString() : u" since "_s + state.base);
        text += repo->about().isEmpty() ? QString() : u"  what it is: %1\n"_s.arg(repo->about());
    }
    return text;
}

QString Agents::connectText() const
{
    return u"You can work on the files without RepoWatch. To see what I have open now and to show me places in its window, "
           "connect to it with:\n%1 attach %2\nIf that does not work, for example in a sandbox, go on without it.\n"_s
           .arg(shellQuoted(programPath()), mWindowId);
}
