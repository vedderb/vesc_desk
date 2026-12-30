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

#include "programwindows.h"
#include "xpra.h"
#include <QLocalServer>
#include <QLocalSocket>

using namespace Qt::StringLiterals;

// ---- Between the two ----

WindowBridge::WindowBridge(QLocalSocket *socket, MessageLink *link, quint32 number, QObject *parent)
    : QObject(parent), mSocket(socket), mLink(link), mNumber(number)
{
    constexpr qint64 mostRead = 256 * 1024;
    socket->setParent(this);
    socket->setReadBufferSize(mostRead);
    connect(socket, &QLocalSocket::readyRead, this, &WindowBridge::read);
    connect(socket, &QLocalSocket::connected, this, &WindowBridge::read);
    connect(socket, &QLocalSocket::bytesWritten, this, [this](qint64 count) {
        if (mLink) {
            mLink->send(MessageLink::WindowBytesTaken, mNumber, count);
        }
    });
    connect(socket, &QLocalSocket::disconnected, this, &WindowBridge::ended, Qt::QueuedConnection);
    connect(socket, &QLocalSocket::errorOccurred, this, &WindowBridge::ended, Qt::QueuedConnection);
    QMetaObject::invokeMethod(this, &WindowBridge::read, Qt::QueuedConnection); // What is there already
}

WindowBridge::~WindowBridge()
{
    mSocket->disconnect(this);
    if (mLink) {
        mLink->send(MessageLink::WindowsClosed, mNumber);
    }
}

void WindowBridge::read()
{
    constexpr qint64 mostOnTheWay = 256 * 1024;
    constexpr qint64 partSize = 32 * 1024; // So that a key does not have to wait for more than that
    while (mLink && mOnTheWay < mostOnTheWay && mSocket->bytesAvailable() > 0) {
        const QByteArray bytes = mSocket->read(partSize);
        mOnTheWay += bytes.size();
        mLink->send(MessageLink::WindowBytes, mNumber, bytes);
    }
}

void WindowBridge::write(const QByteArray &bytes)
{
    mSocket->write(bytes);
}

void WindowBridge::wasTaken(qint64 count)
{
    mOnTheWay -= count;
    read();
}

// Only what is for this one, and not for the one before
static bool handleBytes(WindowBridge *bridge, MessageLink::Type type, const QByteArray &message)
{
    quint32 number = 0;
    qint64 count = 0;
    QByteArray bytes;
    if (type == MessageLink::WindowBytes) {
        if (readMessage(message, number, bytes) && bridge && bridge->number() == number) {
            bridge->write(bytes);
        }
    } else if (type == MessageLink::WindowBytesTaken) {
        if (readMessage(message, number, count) && bridge && bridge->number() == number) {
            bridge->wasTaken(count);
        }
    } else if (type == MessageLink::WindowsClosed) {
        if (readMessage(message, number) && bridge && bridge->number() == number) {
            delete bridge;
        }
    } else {
        return false;
    }
    return true;
}

// ---- On the work computer ----

WindowHost::WindowHost(QObject *parent) : QObject(parent)
{
    constexpr int usedMs = 60000; // It needs much memory
    mUsedTimer.setInterval(usedMs);
    connect(&mUsedTimer, &QTimer::timeout, this, [this]() {
        if (mServer && mWaiting.isEmpty() && !mServer->isUsed()) {
            end();
        }
    });
    mWaitingTimer.setInterval(500);
    connect(&mWaitingTimer, &QTimer::timeout, this, &WindowHost::startWaiting);
    bool isHere = false;
    mServer = XpraServer::takeKept(&isHere, this);
    if (mServer) {
        connect(mServer, &XpraServer::ended, this, &WindowHost::end, Qt::QueuedConnection);
        mUsedTimer.start();
        if (isHere) {
            show(QString());
        }
    }
}

void WindowHost::add(const QString &computer, MessageLink *link)
{
    mComputers.insert(computer, {link});
    if (!mXpra) {
        mXpra = new Xpra(this);
        connect(mXpra, &Xpra::changed, this, [this]() {
            for (const Computer &one : std::as_const(mComputers)) {
                tell(one);
            }
            startWaiting();
        });
    }
    tell(mComputers[computer]);
}

void WindowHost::remove(const QString &computer)
{
    const Computer gone = mComputers.take(computer);
    if (gone.bridge) {
        gone.bridge->connectionLost();
        delete gone.bridge;
    }
    if (mIsShown && mShownAt == computer) {
        mIsShown = false; // The programs go on, and it gets them again when it is back
    }
    if (mComputers.isEmpty()) {
        delete std::exchange(mXpra, nullptr);
    }
}

void WindowHost::tell(const Computer &computer)
{
    if (computer.link && mXpra->isKnown()) {
        computer.link->send(MessageLink::WindowsProblem, mXpra->problem(), mXpra->isReady() ? QString() : Xpra::installCommand());
    }
}

bool WindowHost::handle(const QString &id, MessageLink::Type type, const QByteArray &bytes)
{
    const auto computer = mComputers.find(id);
    quint32 number = 0;
    if (computer == mComputers.end()) {
        return false;
    } else if (type == MessageLink::CanShowWindows) {
        computer->isKnown = readMessage(bytes, computer->canShow);
        if (!mIsShown) {
            show(id);
        }
        startWaiting();
    } else if (type == MessageLink::WindowsOpened) {
        const bool isWanted = mServer && mShownAt == id;
        if (!readMessage(bytes, number) || !isWanted) {
            computer->link->send(MessageLink::WindowsClosed, number);
            return true;
        }
        delete computer->bridge;
        auto *socket = new QLocalSocket;
        computer->bridge = new WindowBridge(socket, computer->link, number, this);
        mIsShown = true;
        connect(computer->bridge, &WindowBridge::ended, computer->bridge, &QObject::deleteLater);
        connect(computer->bridge, &QObject::destroyed, this, [this, id]() {
            if (mShownAt == id && !mComputers.value(id).bridge) {
                mIsShown = false; // Until the user types there again
            }
        });
        socket->connectToServer(mServer->socket());
    } else if (type == MessageLink::WindowsClosed && !computer->bridge) {
        mIsShown = mIsShown && mShownAt != id; // The viewer there did not even connect
    } else {
        return handleBytes(computer->bridge, type, bytes);
    }
    return true;
}

void WindowHost::prepare(const QString &computer, const Start &start)
{
    constexpr int longestMs = 10000;
    mWaiting.append({computer, start, QDeadlineTimer(longestMs)});
    startWaiting();
}

void WindowHost::startWaiting()
{
    bool needsServer = false;
    const auto waiting = std::exchange(mWaiting, {});
    for (const Wanted &one : waiting) {
        const Computer computer = mComputers.value(one.computer);
        const bool isKnown = !computer.link || (mXpra->isKnown() && computer.isKnown);
        const bool isPossible = computer.link && mXpra->isReady() && computer.canShow;
        const bool isReady = mServer && mServer->isReady();
        if (one.latest.hasExpired() || (isKnown && !isPossible)) {
            one.start(QProcessEnvironment());
        } else if (isKnown && isReady) {
            show(one.computer);
            one.start(mServer->environment());
        } else {
            needsServer = needsServer || isKnown;
            mWaiting.append(one);
        }
    }
    mWaiting.isEmpty() ? mWaitingTimer.stop() : mWaitingTimer.start();
    if (needsServer && !mServer) {
        startServer();
    } else if (mServer && !mServer->isReady() && !needsServer) {
        end(); // It took too long
    }
}

void WindowHost::startServer()
{
    mServer = new XpraServer(this);
    connect(mServer, &XpraServer::ready, this, [this]() {
        mUsedTimer.start();
        startWaiting();
    });
    connect(mServer, &XpraServer::ended, this, &WindowHost::end, Qt::QueuedConnection);
}

void WindowHost::end()
{
    mUsedTimer.stop();
    delete mViewer;
    for (Computer &computer : mComputers) {
        delete computer.bridge;
        if (computer.link) {
            computer.link->send(MessageLink::ShowWindows, false);
        }
    }
    mIsShown = false;
    delete mServer;
    const auto waiting = std::exchange(mWaiting, {}); // It does not start. The terminals should do that anyway.
    for (const Wanted &one : waiting) {
        one.start(QProcessEnvironment());
    }
}

bool WindowHost::has(qint64 process) const
{
    return mServer && mServer->has(process);
}

void WindowHost::show(const QString &computer)
{
    if (!mServer || !mServer->isReady() || (mIsShown && mShownAt == computer) || (!computer.isEmpty() && !mComputers.value(computer).canShow)) {
        return;
    }
    if (mIsShown && !mShownAt.isEmpty()) {
        if (const Computer before = mComputers.value(mShownAt); before.link) {
            before.link->send(MessageLink::ShowWindows, false);
        }
    }
    delete mViewer;
    mIsShown = true;
    mShownAt = computer;
    if (computer.isEmpty()) {
        mViewer = new XpraViewer(mServer->socket(), QString(), this);
        connect(mViewer, &XpraViewer::ended, this, [this]() {
            mViewer->deleteLater();
            mViewer = nullptr;
            mIsShown = mIsShown && !mShownAt.isEmpty();
        });
    } else {
        mComputers[computer].link->send(MessageLink::ShowWindows, true);
    }
}

void WindowHost::keep()
{
    if (mServer) {
        mServer->keep(mIsShown && mShownAt.isEmpty());
    }
}

QStringList WindowHost::titles() const
{
    return mServer ? mServer->titles() : QStringList();
}

// ---- On the other computer ----

WindowClient::WindowClient(MessageLink *link, const QString &computer, Xpra *xpra, QObject *parent) : QObject(parent), mLink(link), mXpra(xpra), mComputer(computer)
{
    auto tell = [this]() {
        if (mXpra->isKnown()) {
            mLink->send(MessageLink::CanShowWindows, mXpra->isReady() && mFolder.isValid());
            emit changed();
        }
    };
    connect(xpra, &Xpra::changed, this, tell);
    tell();
}

WindowClient::~WindowClient()
{
    if (mBridge) {
        mBridge->connectionLost();
    }
    show(false);
}

bool WindowClient::isReady() const
{
    return mXpra->isReady() && mFolder.isValid() && mIsKnownThere && mProblemThere.isEmpty();
}

bool WindowClient::handle(MessageLink::Type type, const QByteArray &bytes)
{
    if (type == MessageLink::WindowsProblem) {
        mIsKnownThere = readMessage(bytes, mProblemThere, mCommandThere);
        emit changed();
    } else if (type == MessageLink::ShowWindows) {
        if (bool shown = false; readMessage(bytes, shown)) {
            show(shown);
        }
    } else {
        return handleBytes(mBridge, type, bytes);
    }
    return true;
}

void WindowClient::show(bool shown)
{
    delete mBridge; // The viewer ends then, also when it does not listen to anything else
    delete std::exchange(mViewer, nullptr);
    delete std::exchange(mServer, nullptr);
    if (!shown) {
        return;
    }
    mServer = new QLocalServer(this);
    connect(mServer, &QLocalServer::newConnection, this, [this]() {
        while (QLocalSocket *socket = mServer->nextPendingConnection()) {
            if (mBridge) {
                delete socket; // There is only one viewer
                continue;
            }
            mLink->send(MessageLink::WindowsOpened, ++mNumber);
            mBridge = new WindowBridge(socket, mLink, mNumber, this);
            connect(mBridge, &WindowBridge::ended, mBridge, &QObject::deleteLater);
        }
    });
    const QString name = mFolder.filePath(u"windows"_s);
    if (mServer->listen(name)) {
        mViewer = new XpraViewer(name, mComputer, this);
        connect(mViewer, &XpraViewer::ended, this, [this, viewer = QPointer(mViewer)]() {
            if (viewer && viewer == mViewer) { // And not one that came after it
                show(false);
                mLink->send(MessageLink::WindowsClosed, mNumber);
            }
        }, Qt::QueuedConnection);
    }
}
