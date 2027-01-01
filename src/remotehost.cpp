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

#include "remotehost.h"
#include "actionlog.h"
#include "agentclient.h"
#include "chatpage.h"
#include "chatpanel.h"
#include "config.h"
#include "filelink.h"
#include "fileprogram.h"
#include "mainwindow.h"
#include "pagetab.h"
#include "remotechat.h"
#include "remotesource.h"
#include "reposet.h"
#include "shell.h"
#include "terminal.h"
#include "terminalpanel.h"
#include "workspace.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QApplication>
#include <QTimer>
#include <QJsonDocument>
#include <QUrl>
#include <QUuid>
#ifdef Q_OS_LINUX
#include <sys/socket.h>
#endif

using namespace Qt::StringLiterals;

namespace {

constexpr int updateMs = 300;
constexpr int restartMs = 5000;
constexpr int answerMs = 300; // Until the answer is on its way
constexpr int screenMs = 500; // It takes some time with much history, which the programs here should not wait for
constexpr int goneMs = 25000; // Without a sign of life
constexpr int comeBackMs = 15000;
constexpr qint64 mostOnTheWay = 256 * 1024; // Then it gets how the terminal looks and not all that was written
constexpr qsizetype largestMessage = 64 << 20; // With files for an agent
constexpr int longestName = 60;

#ifdef Q_OS_LINUX
// The programs that started the one at the other end, up to the SSH server, which belongs to the system and not to the user. The first
// one that the server started has to be the link itself, and not a shell that the user logged in to, where an agent can run.
bool isStartedBySsh(qintptr socket)
{
    ucred other = {};
    socklen_t size = sizeof(other);
    if (getsockopt(int(socket), SOL_SOCKET, SO_PEERCRED, &other, &size) != 0) {
        return false;
    }
    constexpr int most = 64;
    qint64 process = other.pid;
    qint64 first = 0;
    for (int i = 0; i < most && process > 1; i++) {
        if (process == QCoreApplication::applicationPid()) {
            return false; // From a terminal here, also when this was started with SSH
        }
        QFile file(u"/proc/%1/status"_s.arg(process));
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        QByteArray name, user;
        qint64 parent = 0;
        const QList<QByteArray> lines = file.readAll().split('\n');
        for (const QByteArray &line : lines) {
            const QByteArray value = line.mid(line.indexOf(':') + 1).trimmed();
            if (line.startsWith("Name:")) {
                name = value;
            } else if (line.startsWith("PPid:")) {
                parent = value.toLongLong();
            } else if (line.startsWith("Uid:")) {
                user = value.split('\t').value(0);
            }
        }
        const bool isSsh = name == "sshd" || name == "sshd-session"; // It also has a part that runs as the user
        if (user == "0") {
            QFile command(u"/proc/%1/cmdline"_s.arg(first));
            return isSsh && first > 0 && command.open(QIODevice::ReadOnly) && command.readAll().endsWith("\0link\0"_ba);
        }
        first = isSsh ? first : process;
        process = parent;
    }
    return false;
}
#endif

} // namespace

RemoteHost::RemoteHost(MainWindow *window) : QObject(window), mWindow(window), mRun(QUuid::createUuid().toString(QUuid::Id128))
{
#ifdef Q_OS_LINUX
    comesFromSsh = isStartedBySsh;
#endif
    mPool.setMaxThreadCount(3); // As one tab would use
    mTimer.setInterval(updateMs);
    connect(&mTimer, &QTimer::timeout, this, &RemoteHost::update);
    connect(&mRestartTimer, &QTimer::timeout, this, [this]() {
        if (isBusy()) {
            mRestartTimer.start(restartMs);
        } else {
            mRestartTimer.stop();
            emit restartWanted();
        }
    });
    if (isPossible() && settings().value("otherComputers"_L1, false).toBool()) {
        setAllowed(true); // The program can be at another place now
    }
}

RemoteHost::~RemoteHost()
{
    for (const auto &client : std::as_const(mClients)) {
        if (client->socket) {
            client->socket->disconnect(this);
        }
        for (const CancelFlag &flag : std::as_const(client->questions)) {
            *flag = true;
        }
    }
    mPool.waitForDone();
}

bool RemoteHost::isPossible()
{
#ifdef Q_OS_LINUX
    return true;
#else
    return false; // It is not known there who is at the other end
#endif
}

void RemoteHost::setAllowed(bool allowed)
{
    mAllowed = allowed;
    settings().setValue("otherComputers"_L1, allowed);
    const QString link = linkProgram();
    if (QFileInfo(link).isSymLink()) {
        QFile::remove(link);
    }
    if (allowed) {
        QDir().mkpath(QFileInfo(link).path());
        if (!QFile::link(programPath(), link)) {
            qWarning("Other computers can not start this program, as there is no link at %s", qPrintable(link));
        }
    } else {
        disconnectAll();
    }
    emit changed();
}

QStringList RemoteHost::names() const
{
    QStringList names;
    for (const auto &client : mClients) {
        names.append(client->name);
    }
    return names;
}

void RemoteHost::disconnectAll()
{
    while (!mClients.isEmpty()) {
        remove(mClients.last().get(), false);
    }
    const auto copies = mCopies;
    mCopies = {};
    for (const QPointer<QLocalSocket> &socket : copies) {
        delete socket; // With what sends or receives the program
    }
}

void RemoteHost::take(QLocalSocket *socket, const QJsonObject &request)
{
    auto answer = [socket](const QJsonObject &object) { socket->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n'); };
    auto refuse = [&](const QString &text) {
        answer({{u"ok"_s, false}, {u"text"_s, text}});
        socket->disconnectFromServer();
    };
    if (!mAllowed) {
        refuse(tr("Other computers are not let in there. That is turned on with a box on its Home tab."));
        return;
    } else if (!comesFromSsh || !comesFromSsh(socket->socketDescriptor())) {
        refuse(tr("Only connections from the SSH server of the computer are let in."));
        return;
    } else if (request["getProgram"_L1].toBool()) {
        sendProgram(socket);
        return;
    } else if (request["putProgram"_L1].isObject()) {
        takeProgram(socket, request);
        return;
    } else if (request["version"_L1].toInt() != linkVersion) {
        answer({{u"ok"_s, false}, {u"text"_s, tr("The two computers have different versions of VESC Desk. Use the latest one on both.")},
                {u"program"_s, program.now().toJson()}});
        socket->disconnectFromServer();
        return;
    }
    socket->disconnect(); // It was for the commands of agents before
    const QString name = request["name"_L1].toString().simplified().left(longestName);
    auto client = std::make_shared<Client>(Client{socket, new MessageLink(socket, largestMessage, socket), name.isEmpty() ? tr("Another computer") : name,
                                                    request["id"_L1].toString()});
    const auto before = std::find_if(mClients.cbegin(), mClients.cend(), [&](const auto &one) { return one->id == client->id; });
    if (before != mClients.cend()) {
        remove(before->get()); // It is not known here yet that its connection was lost
    }
    mGone.remove(client->id);
    client->sinceAlive.start();
    client->load.read(); // It is told for the time after this
    socket->setParent(this);
    mClients.append(client);
    connect(client->link, &MessageLink::received, this, [this, client = client.get()](MessageLink::Type type, const QByteArray &bytes) {
        handle(client, type, bytes);
    });
    auto end = [this, weak = std::weak_ptr(client)]() { // Later, as it can be noticed while something is sent
        if (const auto client = weak.lock()) {
            remove(client.get());
        }
    };
    connect(client->link, &MessageLink::broken, this, end, Qt::QueuedConnection);
    connect(socket, &QLocalSocket::disconnected, this, end, Qt::QueuedConnection);
    answer({{u"ok"_s, true}, {u"run"_s, mRun}, {u"program"_s, program.now().toJson()}});
    mTimer.start();
    update();
    tell(client.get());
    mWindows.add(client->id, client->link);
    emit changed();
    QMetaObject::invokeMethod(client->link, &MessageLink::read, Qt::QueuedConnection); // What came with the request
}

// The user asked for these two on the other computer, see RemoteTab
void RemoteHost::startCopy(QLocalSocket *socket)
{
    socket->disconnect();
    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    mCopies.removeAll(nullptr);
    mCopies.append(socket);
}

void RemoteHost::sendProgram(QLocalSocket *socket)
{
    startCopy(socket);
    const QByteArray hash = program.system.isEmpty() ? QByteArray() : FileSender::hashOf(program.file);
    const QJsonObject object{{u"ok"_s, !hash.isEmpty()}, {u"text"_s, tr("VESC Desk there can not be read.")},
                             {u"size"_s, QFileInfo(program.file).size()}, {u"hash"_s, QString::fromLatin1(hash.toHex())}};
    socket->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
    if (hash.isEmpty()) {
        socket->disconnectFromServer();
    } else {
        new FileSender(socket, program.file);
    }
}

bool RemoteHost::isBusy() const
{
    const QList<Workspace *> tabs = mWindow->workspaces();
    return mReceiver || QApplication::activeModalWidget() || std::any_of(tabs.cbegin(), tabs.cend(), [](const Workspace *tab) { return !tab->chats()->working().isEmpty(); });
}

void RemoteHost::takeProgram(QLocalSocket *socket, const QJsonObject &request)
{
    startCopy(socket);
    auto answer = [socket](bool ok, const QString &text, bool restarts) {
        const QJsonObject object{{u"ok"_s, ok}, {u"text"_s, text}, {u"restarts"_s, restarts}, {u"later"_s, ok && !restarts}};
        socket->write(QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n');
    };
    auto refuse = [&](const QString &text) {
        answer(false, text, false);
        socket->disconnectFromServer();
    };
    const QJsonObject about = request["putProgram"_L1].toObject();
    Program newer = Program::from(request["program"_L1].toObject());
    newer.size = about["size"_L1].toInteger();
    if (!newer.canReplace(program)) {
        refuse(tr("VESC Desk there is not older, or it can not be replaced."));
        return;
    } else if (mReceiver) {
        refuse(tr("Another one is being copied there already. Try again when that is done."));
        return;
    }
    mReceiver = new ProgramReceiver(socket, program, newer, QByteArray::fromHex(about["hash"_L1].toString().toLatin1()));
    connect(mReceiver, &ProgramReceiver::ended, this, [this, answer, socket](const QString &error) {
        mReceiver = nullptr;
        const bool waits = isBusy();
        answer(error.isEmpty(), error, !waits);
        socket->disconnectFromServer();
        if (error.isEmpty()) {
            emit programReplaced();
            mRestartTimer.start(waits ? restartMs : answerMs);
        }
    });
    answer(true, QString(), false); // It can come
}

void RemoteHost::remove(Client *client, bool canComeBack)
{
    const auto found = std::find_if(mClients.cbegin(), mClients.cend(), [&](const auto &one) { return one.get() == client; });
    if (found == mClients.cend()) {
        return; // Already
    }
    const std::shared_ptr<Client> last = *found;
    mClients.erase(found);
    mWindows.remove(client->id);
    for (const CancelFlag &flag : std::as_const(client->questions)) {
        *flag = true;
    }
    for (const Tab *tab : mWindow->tabs()) {
        const QString id = tabIdFor(tab->file());
        if (std::none_of(mClients.cbegin(), mClients.cend(), [&](const auto &one) { return one->open.contains(id); })) {
            delete tab->findChild<SharedTab *>(Qt::FindDirectChildrenOnly);
        }
    }
    if (canComeBack) {
        mGone[client->id].start();
    } else {
        release(client->id);
    }
    if (client->socket) { // The link is a part of it
        client->link->disconnect(this);
        client->socket->disconnect(this);
        client->socket->abort();
        client->socket->deleteLater();
    }
    emit changed();
}

void RemoteHost::release(const QString &owner)
{
    mGone.remove(owner);
    const QList<int> ids = mKnown.keys();
    for (const int id : ids) {
        if (mKnown[id].owner == owner) {
            setOwner(id, QString(), QSize());
        }
    }
}

// ---- The terminals ----

int RemoteHost::idOf(Terminal *terminal, TerminalPanel *panel)
{
    for (auto it = mKnown.cbegin(); it != mKnown.cend(); ++it) {
        if (it->terminal == terminal) {
            return it.key();
        }
    }
    const int id = ++mLastId;
    mKnown.insert(id, {terminal, panel, QString()});
    connect(terminal, &Terminal::used, this, [this, id]() {
        setOwner(id, QString(), QSize());
        moveWindows(id, QString());
        keepShell(id, nullptr);
    });
    connect(terminal, &Terminal::cellsChanged, this, [this, id](QSize cells) {
        for (const auto &client : std::as_const(mClients)) {
            if (client->watched.contains(id) && !client->watched[id].needsScreen) {
                client->link->send(MessageLink::Size, qint32(id), cells);
            }
        }
    });
    connect(terminal, &Terminal::wasReset, this, [this, id]() {
        for (const auto &client : std::as_const(mClients)) {
            if (client->watched.contains(id)) {
                client->watched[id].needsScreen = true;
                sendScreen(client.get(), id);
            }
        }
    });
    return id;
}

void RemoteHost::update()
{
    const auto clients = mClients;
    for (const auto &client : clients) {
        if (client->sinceAlive.elapsed() > goneMs) {
            remove(client.get());
        }
    }
    const QStringList gone = mGone.keys();
    for (const QString &owner : gone) {
        if (mGone[owner].elapsed() > comeBackMs) {
            release(owner);
        }
    }
    if (mClients.isEmpty() && mGone.isEmpty()) {
        mTimer.stop();
    }
    mList.clear();
    mPlaces.clear();
    const QList<Workspace *> tabs = mWindow->workspaces();
    for (Tab *one : mWindow->tabs()) {
        const auto *tab = qobject_cast<Workspace *>(one);
        if (!tab && !qobject_cast<PageTab *>(one)) {
            continue; // From another computer
        }
        const QString id = tabIdFor(one->file());
        mFront = one == mWindow->currentTab() ? id : mFront;
        mPlaces.append({id, one->title(), one->place(), !tab, tab ? tab->usualTitle() : QString()});
        if (!tab) {
            continue;
        }
        const QList<TerminalPanel::Shared> terminals = tab->terminals()->shared();
        for (const TerminalPanel::Shared &shared : terminals) {
            const bool hasWindows = !shared.shell->isStarted() || mWindows.has(shared.shell->shellProcess());
            mList.append({idOf(shared.terminal, tab->terminals()), id, shared.name, shared.program, shared.writtenBy, hasWindows, shared.color});
        }
    }
    constexpr int most = 10;
    mBefore.clear();
    for (const RepoSetFile &set : mWindow->openedBefore().first(qMin<qsizetype>(most, mWindow->openedBefore().size()))) {
        mBefore.append({set.path, set.title, set.where});
    }
    mKnown.removeIf([](const auto &one) { return !one->terminal; });
    for (const auto &client : std::as_const(mClients)) {
        client->watched.removeIf([this](const auto &one) { return !mKnown.contains(one.key()); });
        if (client->told != mList || client->notOnePerRepo != notOnePerRepo(client.get()) || client->places != mPlaces || client->before != mBefore) {
            tell(client.get());
        }
        const QList<int> ids = client->watched.keys();
        for (const int id : ids) {
            sendScreen(client.get(), id);
        }
        const QSet<int> toMove = client->toMove;
        for (const int id : toMove) {
            moveTerminal(client->id, id);
        }
        const auto isClosed = [&](const QString &id) {
            return std::none_of(mPlaces.cbegin(), mPlaces.cend(), [&](const RemotePlace &place) { return place.id == id; });
        };
        client->open.removeIf([&](const auto &one) { return isClosed(one.key()); });
        client->chats.removeIf([&](const QString &one) { return isClosed(one.section(u' ', 0, 0)); });
        for (Workspace *tab : tabs) {
            if (client->open.contains(tabIdFor(tab->file()))) {
                shareChats(client.get(), tab);
            }
        }
    }
}

void RemoteHost::tell(Client *client)
{
    client->told = mList;
    client->places = mPlaces;
    client->before = mBefore;
    client->notOnePerRepo = notOnePerRepo(client);
    client->link->send(MessageLink::Tabs, mPlaces, mFront, mBefore);
    client->link->send(MessageLink::NotOnePerRepo, client->notOnePerRepo);
    client->link->send(MessageLink::Terminals, mList);
}

void RemoteHost::setOwner(int id, const QString &owner, QSize cells)
{
    Known &known = mKnown[id];
    if (known.terminal && !(owner.isEmpty() && known.owner.isEmpty())) {
        known.owner = owner;
        known.terminal->setFixedCells(cells);
    }
}

void RemoteHost::moveWindows(int id, const QString &to)
{
    const auto found = std::find_if(mList.cbegin(), mList.cend(), [&](const RemoteTerminal &one) { return one.id == id; });
    if (found != mList.cend() && found->hasWindows) {
        mWindows.show(to);
    }
}

bool RemoteHost::isGoodFor(const QString &client, const Shell *shell) const
{
    return !shell->isStarted() || !mWindows.canShow(client) || mWindows.has(shell->shellProcess());
}

QStringList RemoteHost::notOnePerRepo(const Client *client) const
{
    QStringList list;
    for (const Workspace *tab : mWindow->workspaces()) {
        const QList<TerminalPanel::Shared> terminals = tab->terminals()->shared();
        if (!tab->terminals()->isOnePerRepo()
            || std::any_of(terminals.cbegin(), terminals.cend(), [&](const TerminalPanel::Shared &one) { return !isGoodFor(client->id, one.shell); })) {
            list.append(tabIdFor(tab->file()));
        }
    }
    return list;
}

std::optional<TerminalPanel::Shared> RemoteHost::shared(int id) const
{
    const Known known = mKnown.value(id);
    const QList<TerminalPanel::Shared> all = known.panel && known.terminal ? known.panel->shared() : QList<TerminalPanel::Shared>();
    const auto found = std::find_if(all.cbegin(), all.cend(), [&](const TerminalPanel::Shared &one) { return one.terminal == known.terminal; });
    return found == all.cend() ? std::nullopt : std::optional(*found);
}

// The user goes on in it somewhere else
void RemoteHost::keepShell(int id, const Client *except)
{
    for (const auto &client : std::as_const(mClients)) {
        if (client.get() != except) {
            client->toMove.remove(id);
            client->moving.remove(id);
        }
    }
}

// With what the user agreed to end in it. Otherwise it waits until nothing runs.
void RemoteHost::moveTerminal(const QString &client, int id, const std::optional<QString> &agreed)
{
    const auto isReady = [this, id, agreed]() {
        const Known known = mKnown.value(id);
        return known.panel->isIdle(known.terminal) || (agreed && known.panel->runningIn(known.terminal) == *agreed);
    };
    const auto terminal = shared(id);
    const bool isGood = !terminal || isGoodFor(client, terminal->shell);
    if (!isGood && !isReady()) {
        return; // Later
    }
    find(client)->toMove.remove(id);
    if (isGood) {
        return;
    }
    find(client)->moving.insert(id);
    mWindows.prepare(client, [this, client, id, isReady](const QProcessEnvironment &environment) { // It can take some seconds
        const Known known = mKnown.value(id);
        Client *there = find(client);
        if (!there || !there->moving.remove(id) || environment.isEmpty() || !known.terminal || !known.panel) {
            return;
        } else if (!isReady()) {
            there->toMove.insert(id); // Something was started meanwhile
            return;
        }
        known.panel->renew(known.terminal, environment);
        listen(id);
        if (there->watched.contains(id)) {
            setOwner(id, client, there->watched[id].cells);
        }
        if (std::any_of(mClients.cbegin(), mClients.cend(), [id](const auto &one) { return one->watched.contains(id); })) {
            known.panel->noticeShown(known.terminal); // No agent writes where the user can be about to type
        }
    });
}

void RemoteHost::listen(int id)
{
    if (const auto terminal = shared(id)) {
        terminal->shell->disconnect(this);
        connect(terminal->shell, &Shell::received, this, [this, id](const QByteArray &output) { sendOutput(id, output); });
    }
}

RemoteHost::Client *RemoteHost::find(const QString &client) const
{
    const auto found = std::find_if(mClients.cbegin(), mClients.cend(), [&](const auto &one) { return one->id == client; });
    return found == mClients.cend() ? nullptr : found->get();
}

void RemoteHost::sendOutput(int id, const QByteArray &bytes)
{
    for (const auto &client : std::as_const(mClients)) {
        if (!client->watched.contains(id)) {
            continue;
        }
        Watched &watched = client->watched[id];
        watched.needsScreen = watched.needsScreen || watched.notTaken + bytes.size() > mostOnTheWay;
        if (watched.needsScreen) {
            sendScreen(client.get(), id);
        } else {
            watched.notTaken += bytes.size();
            client->link->send(MessageLink::Output, qint32(id), bytes);
        }
    }
}

void RemoteHost::sendScreen(Client *client, int id)
{
    Watched &watched = client->watched[id];
    Terminal *terminal = mKnown[id].terminal;
    const bool isTime = !watched.sinceScreen.isValid() || watched.sinceScreen.elapsed() >= screenMs;
    if (terminal && watched.needsScreen && watched.notTaken <= 0 && isTime && terminal->isComplete()) {
        const QByteArray screen = qCompress(terminal->save(), 1);
        watched.needsScreen = false;
        watched.sinceScreen.start();
        watched.notTaken = screen.size();
        client->link->send(MessageLink::Screen, qint32(id), screen);
    }
}

void RemoteHost::handle(Client *client, MessageLink::Type type, const QByteArray &bytes)
{
    client->sinceAlive.start();
    if (type == MessageLink::Alive) {
        const ComputerLoad load = client->load.read();
        client->link->send(MessageLink::Load, load.processor, load.memory, load.allMemory);
        return;
    }
    if (type == MessageLink::AskDetails) {
        if (const std::optional<LoadDetails> details = client->details.read()) {
            client->link->send(MessageLink::Details, *details);
        }
        return;
    }
    qint32 id = 0;
    if (mWindows.handle(client->id, type, bytes) || handleTab(client, type, bytes) || handleChat(client, type, bytes)
        || handlePage(client, type, bytes) || !readMessage(bytes, id)) {
        return;
    }
    const auto found = shared(id);
    if (!found) {
        return; // It can have been closed meanwhile
    }
    Terminal *terminal = found->terminal;
    TerminalPanel *panel = mKnown[id].panel;
    Shell *shell = found->shell;
    QSize cells;
    if (type == MessageLink::Watch && readMessage(bytes, id, cells)) {
        const bool isFirst = std::none_of(mClients.cbegin(), mClients.cend(), [&](const auto &one) { return one->watched.contains(id); });
        client->watched.insert(id, {});
        client->watched[id].cells = cells;
        panel->noticeShown(terminal);
        if (isFirst) {
            listen(id);
        }
        if (!shell->isStarted() || mKnown[id].owner == client->id) {
            setOwner(id, client->id, cells);
        }
        if (!shell->isStarted()) {
            mWindows.prepare(client->id, [panel = QPointer(panel), terminal = QPointer(terminal)](const QProcessEnvironment &environment) {
                if (panel && terminal) {
                    panel->startShared(terminal, environment);
                }
            });
        }
        sendScreen(client, id);
    } else if (type == MessageLink::Typed) {
        QByteArray typed;
        bool isUse = false; // And not what the terminal sends by itself, such as that it has the focus
        if (readMessage(bytes, id, cells, isUse, typed)) {
            if (isUse) {
                setOwner(id, client->id, cells);
                moveWindows(id, client->id);
                keepShell(id, client);
                panel->noticeUse(terminal);
            }
            shell->write(typed);
        }
    } else if (type == MessageLink::Room && readMessage(bytes, id, cells)) {
        if (client->watched.contains(id)) {
            client->watched[id].cells = cells;
        }
        if (mKnown[id].owner == client->id) {
            setOwner(id, client->id, cells);
        }
    } else if (type == MessageLink::Taken && client->watched.contains(id)) {
        qint64 count = 0;
        if (readMessage(bytes, id, count)) {
            client->watched[id].notTaken -= count;
            sendScreen(client, id);
        }
    } else if (type == MessageLink::Add) {
        mWindows.prepare(client->id, [this, id = client->id, panel = QPointer(panel), terminal = QPointer(terminal)](const QProcessEnvironment &environment) {
            Terminal *added = panel && terminal ? panel->addShared(terminal, environment) : nullptr;
            if (added) {
                const int newId = idOf(added, panel);
                update();
                if (const Client *client = find(id)) {
                    client->link->send(MessageLink::Added, qint32(newId));
                }
            }
        });
    } else if (type == MessageLink::Reset) {
        terminal->reset();
    } else if (type == MessageLink::Close) {
        QString running;
        if (readMessage(bytes, id, running)) {
            panel->closeShared(terminal, running);
            update();
        }
    } else if (type == MessageLink::MoveTerminal) {
        qint32 before = 0;
        if (readMessage(bytes, id, before)) {
            const auto next = shared(before);
            panel->moveShared(terminal, next ? next->terminal : nullptr);
            update();
        }
    } else if (type == MessageLink::Link) {
        QString link;
        if (readMessage(bytes, id, link)) {
            const FileLink file = panel->find(terminal, link);
            client->link->send(MessageLink::File, file.path, qint32(file.line));
        }
    }
}

// ---- The tabs ----

bool RemoteHost::handleTab(Client *client, MessageLink::Type type, const QByteArray &bytes)
{
    QString id;
    quint32 number = 0;
    if (type == MessageLink::OpenTab) {
        if (readMessage(bytes, id)) {
            openTab(client, id);
        }
    } else if (type == MessageLink::State) {
        QVariantMap state;
        quint32 taken = 0;
        Tab *tab = nullptr;
        if (SharedPeer::read(bytes, id, number, taken, state) && client->open.contains(id) && (tab = mWindow->tabFor(id))) {
            SharedTab *shared = share(tab);
            client->open[id].wasTaken(taken);
            const QVariantMap merged = client->open[id].merge(number, state, tab->shared());
            shared->take(merged);
            if (auto *workspace = qobject_cast<Workspace *>(tab)) {
                shareChats(client, workspace);
            }
            for (const auto &one : std::as_const(mClients)) {
                if (one->open.contains(id) && (one.get() != client || merged != state)) {
                    sendState(one.get(), id, merged);
                }
            }
            if (merged == state) {
                client->link->send(MessageLink::StateTaken, id, number);
            }
        }
    } else if (type == MessageLink::StateTaken) {
        if (readMessage(bytes, id, number) && client->open.contains(id)) {
            client->open[id].wasTaken(number);
        }
    } else if (type == MessageLink::Open) {
        bool asPage = false;
        QString path;
        if (readMessage(bytes, path, asPage)) {
            open(client, path, asPage);
        }
    } else if (type == MessageLink::OpenDescription) {
        QString path;
        const Workspace *tab = readMessage(bytes, id, path) ? qobject_cast<Workspace *>(mWindow->tabFor(id)) : nullptr;
        const QList<Repo *> repos = tab ? tab->model()->repos() : QList<Repo *>();
        for (const Repo *repo : repos) {
            if (repo->path() == path && repo->hasState()) {
                opened(client, mWindow->openDescription(repo));
            }
        }
    } else if (type == MessageLink::OnePerRepo) {
        QString known;
        const Workspace *tab = readMessage(bytes, id, known) ? qobject_cast<Workspace *>(mWindow->tabFor(id)) : nullptr;
        if (tab) {
            const QString running = tab->terminals()->closeOthers(known, [&](const Shell *shell) { return isGoodFor(client->id, shell); });
            if (!running.isEmpty()) {
                client->link->send(MessageLink::OnePerRepoAsked, id, running);
                return true;
            }
            for (const TerminalPanel::Shared &one : tab->terminals()->shared()) {
                moveTerminal(client->id, idOf(one.terminal, tab->terminals()), tab->terminals()->runningIn(one.terminal));
            }
            update();
        }
    } else if (type == MessageLink::WindowsHere) {
        const Workspace *tab = readMessage(bytes, id) ? qobject_cast<Workspace *>(mWindow->tabFor(id)) : nullptr;
        if (tab) {
            for (const TerminalPanel::Shared &one : tab->terminals()->shared()) {
                client->toMove.insert(idOf(one.terminal, tab->terminals()));
            }
            update();
        }
    } else if (type == MessageLink::CloseTab) {
        QString agreed;
        auto *tab = readMessage(bytes, id, agreed) ? qobject_cast<Workspace *>(mWindow->tabFor(id)) : nullptr;
        if (tab) {
            const QString question = tab->endQuestion();
            if (question != agreed && !question.isEmpty()) {
                client->link->send(MessageLink::CloseAsked, id, question);
            } else {
                mWindow->closeTab(int(mWindow->tabs().indexOf(tab)) + 1, false);
                update();
            }
        }
    } else if (type == MessageLink::MoveTab) {
        QString before;
        Tab *tab = readMessage(bytes, id, before) ? mWindow->tabFor(id) : nullptr;
        if (tab) {
            mWindow->moveTab(tab, mWindow->tabFor(before));
            update();
        }
    } else if (type == MessageLink::RenameTab) {
        QString name;
        auto *tab = readMessage(bytes, id, name) ? qobject_cast<Workspace *>(mWindow->tabFor(id)) : nullptr;
        if (tab) {
            tab->rename(name);
            update();
        }
    } else if (type == MessageLink::OpenTerminal) {
        QString repo, agent, folder;
        Workspace *tab = nullptr;
        if (readMessage(bytes, id, repo, agent, folder) && (tab = mWindow->workspaceFor(id, QString()))) {
            openTerminal(client, tab, repo, agent, folder);
        }
    } else if (type == MessageLink::WhichProgram) {
        if (readMessage(bytes, id)) {
            client->link->sendLarge(MessageLink::Program, RemoteSource::programOf(id));
        }
    } else if (type == MessageLink::OpenInProgram) {
        if (readMessage(bytes, id)) {
            openInProgram(client, id);
        }
    } else if (type == MessageLink::Question) {
        QByteArray question;
        const auto found = std::find_if(mClients.cbegin(), mClients.cend(), [&](const auto &one) { return one.get() == client; });
        if (readMessage(bytes, number, question) && found != mClients.cend()) {
            answer(*found, number, question);
        }
    } else if (type == MessageLink::Cancel) {
        if (readMessage(bytes, number) && client->questions.contains(number)) {
            *client->questions.take(number) = true;
        }
    } else {
        return false;
    }
    return true;
}

void RemoteHost::openTerminal(Client *client, Workspace *tab, const QString &repo, const QString &task, const QString &folder)
{
    mWindows.prepare(client->id, [this, id = client->id, panel = QPointer(tab->terminals()), repo, task, folder](const QProcessEnvironment &environment) {
        if (!panel) {
            return;
        }
        Terminal *terminal = task.isEmpty() ? nullptr : panel->startTask(task, repo, folder, environment);
        if (!terminal) { // Or it is from a newer version
            terminal = task.isEmpty() && !folder.isEmpty() ? panel->addIn(repo, folder, environment) : panel->sharedFor(repo, environment);
        }
        if (terminal) {
            const int terminalId = idOf(terminal, panel);
            panel->noticeShown(terminal);
            update();
            if (const Client *client = find(id)) {
                client->link->send(MessageLink::Added, qint32(terminalId));
            }
        }
    });
}

void RemoteHost::openInProgram(Client *client, const QString &path)
{
    // Only what has an icon there: a file in a repository that is open, and none that is a program itself
    const QList<Workspace *> tabs = mWindow->workspaces();
    const bool isInRepo = std::any_of(tabs.cbegin(), tabs.cend(), [&](Workspace *tab) {
        const QList<Repo *> repos = tab->model()->repos();
        return std::any_of(repos.cbegin(), repos.cend(), [&](const Repo *repo) { return path.startsWith(repo->path() + u'/'); });
    });
    if (!isInRepo || QDir::cleanPath(path) != path || !QFileInfo(path).isFile() || programFor(path).name.isEmpty()) {
        notOpened(client, path);
        return;
    }
    mWindows.prepare(client->id, [this, id = client->id, path](const QProcessEnvironment &environment) {
        QProcess opener;
        opener.setProcessEnvironment(environment);
        opener.setProgram(u"xdg-open"_s);
        opener.setArguments({path});
        opener.setStandardOutputFile(QProcess::nullDevice());
        opener.setStandardErrorFile(QProcess::nullDevice());
        ActionLog::add(u"program"_s, {{u"file"_s, path}});
        const Client *client = find(id);
        if (client && (environment.isEmpty() || !opener.startDetached())) { // Not on the desktop here
            client->link->send(MessageLink::Opened, QString(), tr("The program for %1 could not be started.").arg(path));
        }
    });
}

void RemoteHost::openTab(Client *client, const QString &id)
{
    Tab *opened = mWindow->tabFor(id);
    if (!opened) {
        return; // It was closed meanwhile
    }
    SharedTab *shared = share(opened);
    shared->tellNow(); // The others would not get it any more
    client->open.insert(id, {});
    sendState(client, id, shared->state());
    auto *tab = qobject_cast<Workspace *>(opened);
    if (!tab) {
        return;
    }
    client->agents.remove(id);
    client->chats.removeIf([&](const QString &one) { return one.section(u' ', 0, 0) == id; });
    for (const ChatPanel::Chat &chat : tab->chats()->chats()) {
        SharedChat::of(chat.page->chat())->forget(client->link); // It can have been open before
    }
    shareChats(client, tab);
    for (const Repo *repo : tab->model()->repos()) {
        if (repo->hasState()) { // Otherwise it comes when it was read
            sendRepo(client, id, repo);
        }
    }
}

void RemoteHost::shareChats(Client *client, Workspace *tab)
{
    const QString id = tabIdFor(tab->file());
    const QList<ChatPanel::Chat> chats = tab->chats()->chats();
    for (const ChatPanel::Chat &chat : chats) {
        SharedChat *shared = SharedChat::of(chat.page->chat());
        shared->add(client->link, id, chat.id);
        if (client->chats.contains(id + u' ' + chat.id)) {
            chat.page->start();
            shared->watch(client->link);
        }
    }
    Agents::State state = tab->agentsState();
    const QList<TerminalPanel::Program> programs = tab->terminals()->programs();
    for (const TerminalPanel::Program &running : programs) {
        if (running.isAgent) {
            state.waiting.append({nullptr, tr("%1 in the terminal %2").arg(running.name, running.place), QString(),
                                  quint64(idOf(running.terminal, tab->terminals())), true});
        }
    }
    const QByteArray bytes = packMessage(id, state);
    if (client->agents.value(id) != bytes) {
        client->agents.insert(id, bytes);
        client->link->sendLarge(MessageLink::AgentsNow, bytes, id + u" agents"_s);
    }
}

bool RemoteHost::handleChat(Client *client, MessageLink::Type type, const QByteArray &bytes)
{
    QString id, chatId, text;
    QByteArray values;
    quint32 number = 0;
    quint64 agent = 0;
    bool isInTerminal = false;
    if (type != MessageLink::WatchChat && type != MessageLink::ChatAction && type != MessageLink::ToAgent) {
        return false;
    }
    Workspace *tab = readMessage(bytes, id) && !id.isEmpty() ? mWindow->workspaceFor(id, QString()) : nullptr;
    if (!tab) {
        return true;
    } else if (type == MessageLink::ToAgent) {
        if (readMessage(bytes, id, number, agent, isInTerminal, text)) {
            sendTo(client, tab, number, agent, isInTerminal, text);
        }
        return true;
    } else if (!readMessage(bytes, id, chatId, values)) {
        return true;
    } else if (type == MessageLink::WatchChat) {
        client->chats.insert(id + u' ' + chatId);
        if (const ChatPanel::Chat *chat = tab->chats()->find(chatId)) {
            SharedChat::of(chat->page->chat())->forget(client->link); // What came before it was there is lost
        }
        shareChats(client, tab);
        return true;
    }
    if (const ChatPanel::Chat *found = tab->chats()->find(chatId)) {
        const ChatPanel::Chat chat = *found;
        const QString link = SharedChat::of(chat.page->chat())->act(client->link, values);
        const FileLink file = link.isEmpty() ? FileLink() : FileLink::find(QUrl::fromPercentEncoding(link.toUtf8()), {chat.folder, chat.repo});
        if (!file.path.isEmpty()) {
            client->link->send(MessageLink::File, file.path, qint32(file.line));
        }
    }
    return true;
}

void RemoteHost::opened(Client *client, const Tab *tab)
{
    update(); // It has to know the tab first
    client->link->send(MessageLink::Opened, tabIdFor(tab->file()), QString());
}

void RemoteHost::notOpened(Client *client, const QString &path)
{
    client->link->send(MessageLink::Opened, QString(), QFileInfo::exists(path) ? tr("%1 can not be opened from another computer").arg(path) : tr("There is no %1.").arg(path));
}

void RemoteHost::open(Client *client, const QString &path, bool asPage)
{
    const QFileInfo file(path);
    if (file.isDir()) {
        opened(client, mWindow->tabForFolders({path})); // The other window adds the repositories, as there can be a question about them
    } else if (file.isFile() && isMarkdown(path)) {
        opened(client, asPage ? mWindow->openPage(path, false) : mWindow->openFile(path, false));
    } else if (file.isFile() && file.suffix() == "vesc_desk"_L1 && !asPage) {
        opened(client, mWindow->openFile(path, false));
    } else {
        notOpened(client, path);
    }
}

// What the user does with the file. Nothing is asked here, as nobody may be here to answer.
bool RemoteHost::handlePage(Client *client, MessageLink::Type type, const QByteArray &bytes)
{
    if (type != MessageLink::PageAction) {
        return false;
    }
    QString id;
    quint8 number = 0;
    QUrl link;
    bool newTab = false;
    auto *page = readMessage(bytes, id, number, link, newTab) ? qobject_cast<PageTab *>(mWindow->tabFor(id)) : nullptr;
    if (!page) {
        return true;
    }
    const auto action = PageTab::Action(number);
    if (action == PageTab::Follow) {
        const QFileInfo file = page->linked(link);
        if (isMarkdown(file.filePath()) && file.isFile()) {
            opened(client, mWindow->openLink(page, file.filePath(), link.fragment(QUrl::FullyDecoded), newTab || page->isChanged() || page->isDescription(), false));
        } else {
            notOpened(client, file.filePath());
        }
    } else if (action == PageTab::OpenSet) {
        opened(client, mWindow->openFile(page->path(), false));
    } else if (action == PageTab::Ask) {
        if (page->save()) { // Or else it says why
            const Workspace *workspace = mWindow->agentsFor(page);
            client->link->send(MessageLink::AskNow, id, workspace ? tabIdFor(workspace->file()) : QString());
        }
    } else if (action == PageTab::Close) {
        if (page->isChanged()) { // The user did not see yet that it is not saved
            opened(client, page);
        } else {
            emit page->closeWanted();
        }
        update();
    } else {
        page->act(action);
    }
    return true;
}

void RemoteHost::sendTo(Client *client, Workspace *tab, quint32 number, quint64 agent, bool isInTerminal, const QString &text)
{
    const auto done = [client, id = tabIdFor(tab->file()), number](Agents::Result result) { client->link->send(MessageLink::AgentTold, id, number, result == Agents::Taken); };
    if (isInTerminal) {
        Terminal *terminal = mKnown.value(int(agent)).terminal;
        const bool isTaken = terminal && tab->terminals()->paste(terminal, text.trimmed());
        done(isTaken ? Agents::Taken : Agents::NotTaken);
        if (isTaken) {
            client->link->send(MessageLink::Added, qint32(agent)); // The user presses Enter there
        }
        return;
    }
    const QList<Agents::Waiting> waiting = tab->agents()->waiting();
    const auto one = std::find_if(waiting.cbegin(), waiting.cend(), [&](const Agents::Waiting &one) { return one.id == agent; });
    if (one == waiting.cend()) {
        done(Agents::NotTaken);
    } else {
        tab->agents()->send(*one, text, done);
    }
}

SharedTab *RemoteHost::share(Tab *tab)
{
    if (auto *shared = tab->findChild<SharedTab *>(Qt::FindDirectChildrenOnly)) {
        return shared;
    }
    auto *shared = new SharedTab(tab, true);
    auto forClients = [this, tab](auto function) {
        const QString id = tabIdFor(tab->file());
        for (const auto &client : std::as_const(mClients)) {
            if (client->open.contains(id)) {
                function(client.get(), id);
            }
        }
    };
    connect(shared, &SharedTab::changed, this, [this, forClients](const QVariantMap &state) {
        forClients([&](Client *client, const QString &id) { sendState(client, id, state); });
    });
    if (auto *workspace = qobject_cast<Workspace *>(tab)) {
        connect(workspace, &Workspace::repoChanged, shared, [this, shared, forClients](const Repo *repo) {
            if (!shared->isKnown(repo)) { // Otherwise what is in it comes first, as a file that is new in it can be opened right after that
                shared->tellNow();
            }
            forClients([&](Client *client, const QString &id) { sendRepo(client, id, repo); });
        });
    }
    return shared;
}

void RemoteHost::sendState(Client *client, const QString &tab, const QVariantMap &state)
{
    client->link->sendLarge(MessageLink::State, client->open[tab].pack(tab, state), tab);
}

void RemoteHost::sendRepo(Client *client, const QString &tab, const Repo *repo)
{
    const RemoteState state{repo->path(), repo->about(), repo->compare(), repo->state()};
    client->link->sendLarge(MessageLink::Repository, packMessage(tab, qCompress(packMessage(state), 1)), tab + u' ' + repo->path());
}

void RemoteHost::answer(const std::shared_ptr<Client> &client, quint32 number, const QByteArray &question)
{
    const CancelFlag cancel = std::make_shared<std::atomic_bool>(false);
    client->questions.insert(number, cancel);
    mPool.start([this, weak = std::weak_ptr(client), number, question, cancel]() {
        const QByteArray bytes = *cancel ? QByteArray() : qCompress(RemoteSource::answer(question, cancel), 1);
        QMetaObject::invokeMethod(this, [weak, number, bytes, cancel]() {
            const auto client = weak.lock();
            if (client && client->socket && !*cancel) {
                client->questions.remove(number);
                client->link->sendLarge(MessageLink::Answer, packMessage(number, bytes));
            }
        });
    });
}
