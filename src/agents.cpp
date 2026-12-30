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
#include "actionlog.h"
#include "agentclient.h"
#include "diffview.h"
#include "theme.h"
#include "workspace.h"
#include <QApplication>
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QPainter>
#include <QRegularExpression>
#include <QTime>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

struct AgentPlace {
    QString path;
    int first = 0, last = 0;
    QString note, commit;
    bool changes = false;

    // Found by resolve
    QString repo;
    QString file; // Relative to the repository, empty for all of it
    QString folder; // In the repository, when only the changes in it are wanted
    QString text; // Of the first line
    QString error;
};

namespace {

constexpr int mostPlaces = 100;

// Finds the repository and checks that what was asked for is there. Waits for git.
void resolve(AgentPlace &place)
{
    QFileInfo info(place.path);
    const bool exists = info.exists();
    const bool isFolder = info.isDir();
    QString folder = isFolder ? place.path : info.path();
    while (!QFileInfo(folder).isDir() && folder != QFileInfo(folder).path()) {
        folder = QFileInfo(folder).path();
    }
    place.repo = findRepository(folder);
    if (place.repo.isEmpty()) {
        place.error = exists ? u"%1 is not in a git repository"_s.arg(place.path) : u"%1 does not exist"_s.arg(place.path);
        return;
    }
    if (isFolder) {
        const QString inside = QDir(place.repo).relativeFilePath(QFileInfo(folder).canonicalFilePath());
        place.folder = inside == "."_L1 ? QString() : inside;
    } else {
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

// The names of files can have line breaks, which could look like something that the user wrote
QString oneLine(QString name)
{
    for (QChar &c : name) {
        c = c.category() == QChar::Other_Control || c == QChar::LineSeparator || c == QChar::ParagraphSeparator ? QChar(QChar::ReplacementCharacter) : c;
    }
    return name;
}

} // namespace

QString codeBlock(const QString &text)
{
    static const QRegularExpression fences(u"`{3,}"_s);
    qsizetype longest = 2;
    for (const QRegularExpressionMatch &match : fences.globalMatch(text)) {
        longest = std::max(longest, match.capturedLength());
    }
    const QString fence(longest + 1, u'`');
    return fence + u'\n' + text + (text.endsWith(u'\n') ? QString() : u"\n"_s) + fence + u'\n';
}

Agents::Agents(const QString &tabId, Workspace *workspace) : QObject(workspace), mTabId(tabId), mWorkspace(workspace)
{
    mPool.setMaxThreadCount(1);
    mPool.setExpiryTimeout(5000);
}

Agents::~Agents()
{
    const auto waiting = std::exchange(mWaiting, {});
    for (const Waiting &one : waiting) {
        one.socket->disconnect(this);
        answer(one.socket, false, u"The tab was closed"_s);
    }
    *mClosed = true;
    mPool.waitForDone();
    for (const QPointer<QLocalSocket> &socket : std::as_const(mUnanswered)) {
        if (socket && socket->state() == QLocalSocket::ConnectedState) {
            answer(socket, false, u"The tab was closed"_s);
        }
    }
}

void Agents::answer(QLocalSocket *socket, bool ok, const QString &text, const QByteArray &picture)
{
    QJsonObject object{{u"ok"_s, ok}, {u"text"_s, text}};
    if (!picture.isEmpty()) {
        object.insert(u"picture"_s, QString::fromLatin1(picture.toBase64()));
    }
    socket->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
    socket->flush();
    socket->disconnectFromServer();
}

QString Agents::command(const QString &name) const
{
    return shellQuoted(programPath()) + u' ' + name + u" --tab "_s + mTabId;
}

void Agents::setLastAction(const QString &action)
{
    mLastAction = action + QTime::currentTime().toString(u" (HH:mm)"_s);
}

void Agents::setAllowed(bool allowed)
{
    if (allowed == mAllowed) {
        return;
    }
    mAllowed = allowed; // Those that wait get nothing while it is off, and are there again when it is on
    if (!allowed) {
        mWorkspace->cancelCommand();
    }
    emit changed();
}

void Agents::sayRestart()
{
    const auto waiting = std::exchange(mWaiting, {});
    for (const Waiting &one : waiting) {
        if (!mAllowed) { // Or it would come back and ask for access
            answer(one.socket, false, u"The user turned off the access for agents"_s);
            continue;
        }
        one.socket->write("{\"restart\":true}\n");
        one.socket->flush();
        one.socket->disconnectFromServer();
    }
}

void Agents::send(const Waiting &to, const QString &text, const Done &done)
{
    if (mIsCopy) {
        mSent.insert(++mLastNumber, done);
        emit sendWanted(mLastNumber, to, text);
        return;
    }
    for (qsizetype i = 0; mAllowed && i < mWaiting.size(); i++) {
        if (mWaiting[i].socket == to.socket) {
            const Waiting waiting = mWaiting.takeAt(i);
            answer(waiting.socket, true, text + u"\n\nTo get what the user sends next, run this in the background again:\n%1\n"_s
                   .arg(command(u"wait"_s)));
            setLastAction(tr("%1 got your request").arg(waiting.name));
            emit changed();
            done(Taken);
            return;
        }
    }
    done(NotTaken);
}

void Agents::take(const State &state)
{
    mIsCopy = true;
    mWaiting = state.waiting;
    mLastAction = state.lastAction;
    mConnectText = state.connectText;
    emit changed();
}

void Agents::sent(quint32 number, Result result)
{
    if (const Done done = mSent.take(number)) {
        done(result);
    }
}

void Agents::disconnected()
{
    const QList<quint32> numbers = mSent.keys();
    for (const quint32 number : numbers) {
        sent(number, NotKnown);
    }
}

QDataStream &operator<<(QDataStream &stream, const Agents::State &state)
{
    stream << state.lastAction << state.connectText << state.asked << state.timesAsked << qint32(state.waiting.size());
    for (const Agents::Waiting &one : state.waiting) {
        stream << one.name << one.folder << one.id << one.isInTerminal;
    }
    return stream;
}

QDataStream &operator>>(QDataStream &stream, Agents::State &state)
{
    qint32 count = 0;
    stream >> state.lastAction >> state.connectText >> state.asked >> state.timesAsked >> count;
    for (qint32 i = 0; i < count && stream.status() == QDataStream::Ok; i++) {
        Agents::Waiting one{nullptr, {}, {}, 0};
        stream >> one.name >> one.folder >> one.id >> one.isInTerminal;
        state.waiting.append(one);
    }
    return stream;
}

void Agents::handle(QLocalSocket *socket, const QJsonObject &request)
{
    const QString command = request.value("command"_L1).toString();
    const QString folder = request.value("folder"_L1).toString();
    const QString given = request.value("name"_L1).toString().simplified().left(40);
    const QString agent = given.isEmpty() ? tr("An agent") : given;
    const QString name = tr("%1 in %2").arg(agent, folder.section(u'/', -1).simplified().left(60));
    if (!mAllowed) {
        emit asked(name);
        answer(socket, false, u"The user has not allowed agents to use this window yet. It asks them now, or they can turn on "
                              "Agents in it. Try again when they have, or go on without the window."_s);
        return;
    }

    const QJsonArray places = request.value("places"_L1).toArray();
    ActionLog::add(u"agent"_s, {{u"name"_s, name}, {u"command"_s, command}});
    mUnanswered.removeIf([](const QPointer<QLocalSocket> &one) { return !one || one->state() != QLocalSocket::ConnectedState; });
    mUnanswered.append(socket);
    if (command == "show"_L1 || command == "add"_L1) {
        show(socket, name, places, command == "add"_L1);
    } else if (command == "status"_L1) {
        setLastAction(tr("%1 looked at what is open").arg(name));
        answer(socket, true, status());
        emit changed();
    } else if (command == "screenshot"_L1) {
        sendPicture(socket, name);
    } else if (command == "type"_L1) {
        writeCommand(socket, name, agent, request);
    } else if (command == "clear"_L1) {
        mWorkspace->clearPlaces();
        answer(socket, true, u"The places were removed"_s);
    } else if (command == "attach"_L1) {
        setLastAction(tr("%1 connected").arg(name));
        answer(socket, true, u"You are connected to a tab in RepoWatch.\n\n%1\nUse the commands below with %2 and add --tab %3\n\n%4"_s
               .arg(status(), shellQuoted(programPath()), mTabId, helpText(u"repowatch"_s)));
        emit changed();
    } else if (command == "wait"_L1) {
        mUnanswered.removeOne(socket); // It is with the others that wait
        mWaiting.append({socket, name, folder, quint64(quintptr(socket))});
        connect(socket, &QLocalSocket::disconnected, this, [this, socket]() {
            if (mWaiting.removeIf([&](const Waiting &waiting) { return waiting.socket == socket; })) {
                emit changed();
            }
        });
        emit changed();
    } else {
        answer(socket, false, u"%1 is not known"_s.arg(command));
    }
}

// Only written at the prompt. The user is the one who runs it.
void Agents::writeCommand(QLocalSocket *socket, const QString &name, const QString &agent, const QJsonObject &request)
{
    const QString folder = request.value("folder"_L1).toString();
    mWorkspace->writeCommand(request.value("text"_L1).toString(), folder, agent,
                             [guarded = QPointer<Agents>(this), socket = QPointer<QLocalSocket>(socket), name, folder](const QString &error) {
        if (!guarded) {
            return;
        }
        const bool ok = error.isEmpty();
        guarded->setLastAction(ok ? tr("%1 wrote a command in a terminal. Read it before you press Enter").arg(name)
                                  : tr("%1 could not write a command in a terminal").arg(name));
        if (socket) {
            answer(socket, ok, !ok ? error : u"The command is at the prompt of a terminal in %1, and only the user can run it. Tell them what it does. "
                                             "You do not see what it writes."_s.arg(folder)
                                             + (guarded->mWorkspace->isVisible() ? QString()
                                                : u"\nThe user is in another tab, so tell them that it is in %1."_s.arg(guarded->mWorkspace->title())));
        }
        emit guarded->changed();
        if (ok) {
            emit guarded->mWorkspace->attention(false);
        }
    });
}

// All windows of this program with their dialogs and menus as they are, and nothing else of the screen
static QImage pictureOfWindows(QWidget *main)
{
    QWidgetList windows{main};
    QRect area = main->geometry();
    const auto others = QApplication::topLevelWidgets();
    for (QWidget *window : others) {
        if (window != main && window->isVisible() && !window->isMinimized()) {
            windows.append(window);
            area |= window->geometry();
        }
    }
    // Menus and tooltips are above dialogs
    std::stable_sort(windows.begin() + 1, windows.end(), [](const QWidget *a, const QWidget *b) {
        const auto isPopup = [](const QWidget *window) { return window->windowType() == Qt::Popup || window->windowType() == Qt::ToolTip; };
        return !isPopup(a) && isPopup(b);
    });
    const qreal ratio = main->devicePixelRatioF();
    QImage image((QSizeF(area.size()) * ratio).toSize(), QImage::Format_RGB32);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::black);
    QPainter painter(&image);
    for (QWidget *window : std::as_const(windows)) {
        painter.drawPixmap(window->geometry().topLeft() - area.topLeft(), window->grab());
    }
    return image;
}

void Agents::sendPicture(QLocalSocket *socket, const QString &name)
{
    if (!picturesAllowed()) {
        setLastAction(tr("%1 wants to see a picture of this window. Turn on Pictures to allow it").arg(name));
        answer(socket, false, u"The user has not allowed pictures of the window. They can turn on Pictures beside Agents in it. "
                              "Try again when they have, or use status, which says what is open."_s);
    } else if (!mWorkspace->isVisible()) {
        // The other tab has its own setting
        setLastAction(tr("%1 wanted a picture, but another tab was shown").arg(name));
        answer(socket, false, u"The user is in another tab. Ask them to go to %1, where pictures are allowed."_s.arg(mWorkspace->title()));
    } else {
        const QImage image = pictureOfWindows(mWorkspace->window());
        QByteArray data;
        QBuffer buffer(&data);
        buffer.open(QIODevice::WriteOnly);
        const bool ok = image.save(&buffer, "PNG");
        setLastAction(tr("%1 took a picture of this window").arg(name));
        answer(socket, ok, ok ? u"%1x%2 pixels, text size %3 %"_s.arg(image.width()).arg(image.height()).arg(qRound(textZoom() * 100))
                              : u"The picture could not be made"_s, data);
    }
    emit changed();
}

void Agents::show(QLocalSocket *socket, const QString &name, const QJsonArray &array, bool onlyAdd)
{
    if (array.size() > mostPlaces) {
        answer(socket, false, u"Show at most %1 places at a time, the most important ones first"_s.arg(mostPlaces));
        return;
    }
    QList<AgentPlace> places;
    for (const QJsonValue &value : array) {
        const QJsonObject object = value.toObject();
        AgentPlace place;
        place.path = object.value("path"_L1).toString();
        place.first = object.value("first"_L1).toInt();
        place.last = std::max(place.first, object.value("last"_L1).toInt());
        place.note = object.value("note"_L1).toString().left(4000);
        place.commit = object.value("commit"_L1).toString();
        place.changes = object.value("changes"_L1).toBool();
        places.append(place);
    }
    mPool.start([this, socket = QPointer<QLocalSocket>(socket), name, places, onlyAdd, closed = mClosed]() mutable {
        for (AgentPlace &place : places) {
            if (*closed) {
                return;
            }
            resolve(place);
        }
        // This waits for the pool before it is gone
        QMetaObject::invokeMethod(this, [this, socket, name, places, onlyAdd]() { showFound(socket, name, places, onlyAdd); }, Qt::QueuedConnection);
    });
}

void Agents::showFound(QLocalSocket *socket, const QString &name, const QList<AgentPlace> &places, bool onlyAdd)
{
    if (!mAllowed) {
        if (socket) {
            answer(socket, false, u"The user turned off the access for agents"_s);
        }
        return;
    }
    QStringList lines;
    QList<Location> locations;
    QHash<Repo *, QString> folders;
    bool ok = true;
    for (const AgentPlace &place : places) {
        if (!place.error.isEmpty()) {
            lines.append(place.error);
            ok = false;
            continue;
        }
        Location location{mWorkspace->addRepo(place.repo), onlyAdd ? QString() : place.file};
        location.wholeFile = !place.file.isEmpty() && !place.changes;
        location.commit = place.commit;
        location.firstLine = place.first;
        location.lastLine = place.last;
        location.note = place.note;
        QString more = lineRange(place.first, place.last) + (place.text.isEmpty() ? QString() : u": "_s + place.text);
        if (place.file.isEmpty() && !onlyAdd) {
            // The list and everything else is for one folder of a repository
            if (folders.value(location.repo, place.folder) != place.folder) {
                lines.append(u"%1 is not shown, as it can only be one folder of a repository at a time"_s.arg(place.path));
                ok = false;
                continue;
            }
            folders.insert(location.repo, place.folder);
            const RepoState &state = location.repo->state();
            const auto isInside = [&](const FileChange &file) { return file.path.startsWith(place.folder + u'/'); };
            const QList<FileChange> files = state.files + state.others;
            if (!place.folder.isEmpty() && place.commit.isEmpty() && !files.isEmpty() && std::none_of(files.cbegin(), files.cend(), isInside)) {
                more = u", where nothing changed %1"_s.arg(location.repo->comparedWith());
            }
        }
        locations.append(location);
        lines.append(u"%1. %2%3"_s.arg(locations.size()).arg(place.file.isEmpty() && onlyAdd ? place.repo : place.path, more));
    }
    if (!locations.isEmpty()) {
        if (!onlyAdd) {
            for (auto it = folders.cbegin(); it != folders.cend(); ++it) {
                if (it.key()->compare().folder != it.value()) {
                    mWorkspace->viewer()->setFolder(it.key(), it.value());
                }
            }
            mWorkspace->showPlaces(locations.size() == 1 ? tr("%1 shows you a place").arg(name)
                                : tr("%1 shows you %2 places").arg(name).arg(locations.size()), locations);
            if (mWorkspace->window()->isMinimized()) {
                lines.append(u"The window is minimized, so tell the user to look at it."_s);
            } else if (!mWorkspace->isVisible()) {
                lines.append(u"The user is in another tab, so tell them that this is in %1."_s.arg(mWorkspace->title()));
            }
        }
        const QString shown = locations.first().path.isEmpty() ? folders.value(locations.first().repo) : locations.first().path;
        const QString file = shown.section(u'/', -1);
        setLastAction(onlyAdd ? tr("%1 added %2").arg(name, locations.first().repo->name())
                      : tr("%1 showed %2").arg(name, file.isEmpty() ? locations.first().repo->name() : file));
        emit changed();
    }
    if (socket) {
        answer(socket, ok, (locations.isEmpty() ? QString() : onlyAdd ? u"In the list:\n"_s : u"Shown:\n"_s)
               + lines.join(u'\n'));
    }
}

// Enough to find it and to see the same without this window
QString Agents::describe(const Location &location)
{
    const Repo *repo = location.repo;
    const RepoState &state = repo->state();
    const QString place = oneLine(repo->path()), path = oneLine(location.path);
    const QString git = u"git -C %1 "_s.arg(shellQuoted(place));
    const QString folder = path.isEmpty() ? oneLine(repo->compare().folder) : QString();
    const QString inFolder = folder.isEmpty() ? QString() : u" in the folder %1"_s.arg(folder);
    const QString file = path.isEmpty() && folder.isEmpty() ? QString()
                         : u" -- "_s + shellQuoted(folder.isEmpty() ? path : folder);
    QString text = u"- "_s + place + (path.isEmpty() ? QString() : u'/' + path)
                   + lineRange(location.firstLine, location.lastLine) + u"\n  "_s;
    QString command;
    if (!location.commit.isEmpty()) {
        text += (location.wholeFile ? u"as it was in commit %1"_s : u"the changes in commit %1"_s).arg(location.commit) + inFolder;
        command = location.wholeFile ? QString() : u"show "_s + location.commit + file;
    } else if (location.wholeFile) {
        text += u"the whole file as it is now"_s;
    } else {
        text += path.isEmpty() ? u"all changes"_s + inFolder : u"its changes"_s;
        if (state.base.isEmpty()) {
            text += u" compared with the last commit"_s;
        } else if (repo->compare().direct) {
            text += u" compared with %1 (commit %2)"_s.arg(state.base, state.against.left(12));
        } else {
            text += u" since the branch left %1 (at commit %2), committed or not"_s.arg(state.base, state.against.left(12));
        }
        command = u"diff "_s + (state.base.isEmpty() ? u"HEAD"_s : state.against.left(12)) + file;
    }
    text += u"\n  repository %1"_s.arg(place);
    if (!state.project.isEmpty() && state.project != repo->name()) {
        text += u", a worktree of "_s + state.project;
    }
    text += u", working branch %1\n"_s.arg(state.branch);
    const FileChange *change = repo->file(location.path);
    if (location.commit.isEmpty() && change && change->status == '?') {
        return text + u"  a new file that git does not track yet\n"_s;
    }
    return text + (command.isEmpty() ? QString() : u"  the same in a terminal: %1%2\n"_s.arg(git, command));
}

QString Agents::status() const
{
    Viewer *viewer = mWorkspace->viewer();
    const Location current = viewer->current();
    QString text;
    if (!current.repo) {
        text = u"Nothing is shown in this tab now.\n"_s;
    } else {
        text = (mWorkspace->isVisible() ? u"The user sees:\n"_s : u"The user is in another tab now. This one shows:\n"_s) + describe(current);
        const auto visible = viewer->view()->visibleNumbers();
        const auto selected = viewer->selectedView()->selectedNumbers();
        if (!current.path.isEmpty() && visible.first > 0) {
            text += u"  on the screen:%1\n"_s.arg(lineRange(visible.first, visible.second));
        }
        if (!current.path.isEmpty() && selected.first > 0) {
            text += u"  selected:%1\n"_s.arg(lineRange(selected.first, selected.second));
        }
        text += u"Open files:\n"_s;
        const QList<Location> tabs = viewer->openTabs();
        for (const Location &tab : tabs) {
            text += describe(tab);
        }
    }
    text += u"Repositories in the tab %1:\n"_s.arg(mWorkspace->title());
    for (const Repo *repo : mWorkspace->model()->repos()) {
        const RepoState &state = repo->state();
        text += u"- %1, branch %2, %3 changed files%4\n"_s.arg(repo->path(), state.branch).arg(state.fileCount)
                .arg(u' ' + repo->comparedWith() + (repo->compare().folder.isEmpty() ? QString() : u", only in the folder "_s + repo->compare().folder));
        text += repo->about().isEmpty() ? QString() : u"  what it is: %1\n"_s.arg(repo->about());
    }
    return text;
}

QString Agents::connectText() const
{
    if (mIsCopy) {
        return mConnectText;
    }
    return u"You can work on the files without RepoWatch. To see what I have open now and to show me places in its window, "
           "connect to it with:\n%1 attach %2\nThen run this in the background, so that I can send you more from the window. It ends when I do:\n%3\nIf that does not work, for example in a sandbox, go on without it.\n"_s
           .arg(shellQuoted(programPath()), mTabId, command(u"wait"_s));
}
