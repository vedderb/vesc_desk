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
#include <QGuiApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QScreen>

using namespace Qt::StringLiterals;

namespace {

constexpr int normalDpi = 96; // For text of 100 %
constexpr int smallestDpi = 40, largestDpi = 600;

int dpiFor(int percent)
{
    return qRound(normalDpi * percent / 100.0);
}

} // namespace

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
        Xpra *xpra = mXpra;
        mXpra = nullptr; // First, as it can still send signals while it is deleted
        delete xpra;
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
        qint32 dpi = 0; // An older RepoWatch does not tell it
        computer->dpi = readMessage(bytes, computer->canShow, dpi) && dpi >= smallestDpi && dpi <= largestDpi ? dpi : 0;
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
    int dpi = 0; // The first programs start before there is a viewer
    const auto waiting = mWaiting;
    mWaiting = {};
    for (const Wanted &one : waiting) {
        const Computer computer = mComputers.value(one.computer);
        const bool isKnown = !computer.link || (mXpra->isKnown() && computer.isKnown);
        const bool isPossible = canShow(one.computer);
        const bool isReady = mServer && mServer->isReady();
        if (one.latest.hasExpired() || (isKnown && !isPossible)) {
            one.start(QProcessEnvironment());
        } else if (isKnown && isReady) {
            show(one.computer);
            one.start(mServer->environment());
        } else {
            needsServer = needsServer || isKnown;
            dpi = isKnown ? computer.dpi : dpi;
            mWaiting.append(one);
        }
    }
    if (mWaiting.isEmpty()) {
        mWaitingTimer.stop();
    } else {
        mWaitingTimer.start();
    }
    if (needsServer && !mServer) {
        startServer(dpi);
    } else if (mServer && !mServer->isReady() && !needsServer) {
        end(); // It took too long
    }
}

void WindowHost::startServer(int dpi)
{
    mServer = new XpraServer(dpi, this);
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
    const auto waiting = mWaiting;
    mWaiting = {}; // It does not start. The terminals should do that anyway.
    for (const Wanted &one : waiting) {
        one.start(QProcessEnvironment());
    }
}

bool WindowHost::canShow(const QString &computer) const
{
    const Computer one = mComputers.value(computer);
    return one.link && one.canShow && mXpra && mXpra->isReady();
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
        const Computer before = mComputers.value(mShownAt);
        if (before.link) {
            before.link->send(MessageLink::ShowWindows, false);
        }
    }
    delete mViewer;
    mIsShown = true;
    mShownAt = computer;
    if (computer.isEmpty()) {
        mViewer = new XpraViewer(mServer->socket(), QString(), 0, this);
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

WindowClient::WindowClient(MessageLink *link, const QString &computer, Xpra *xpra, int textSize, QObject *parent)
    : QObject(parent), mLink(link), mXpra(xpra), mComputer(computer), mTextSize(textSize)
{
    connect(xpra, &Xpra::changed, this, &WindowClient::tell);
    tell();
}

void WindowClient::tell()
{
    if (mXpra->isKnown()) {
        mLink->send(MessageLink::CanShowWindows, mXpra->isReady() && mFolder.isValid(), qint32(dpiFor(mTextSize > 0 ? mTextSize : usualTextSize())));
        emit changed();
    }
}

int WindowClient::usualTextSize()
{
    const QScreen *screen = QGuiApplication::primaryScreen();
    return qRound(screen->logicalDotsPerInch() * screen->devicePixelRatio() * 100 / normalDpi);
}

void WindowClient::setTextSize(int percent)
{
    mTextSize = percent;
    tell();
    if (mViewer) {
        show(true); // Again, as it only looks at that when it starts. The programs go on.
    }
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
        bool shown = false;
        if (readMessage(bytes, shown)) {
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
    XpraViewer *viewer = mViewer;
    mViewer = nullptr; // First, as it still sends that it ended
    delete viewer;
    delete mServer;
    mServer = nullptr;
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
        mViewer = new XpraViewer(name, mComputer, mTextSize > 0 ? dpiFor(mTextSize) : 0, this);
        connect(mViewer, &XpraViewer::ended, this, [this, viewer = QPointer(mViewer)]() {
            if (viewer && viewer == mViewer) { // And not one that came after it
                show(false);
                mLink->send(MessageLink::WindowsClosed, mNumber);
            }
        }, Qt::QueuedConnection);
    }
}
