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

#ifndef PROGRAMWINDOWS_H
#define PROGRAMWINDOWS_H

#include "remotelink.h"
#include <QDeadlineTimer>
#include <QHash>
#include <QPointer>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTimer>
#include <functional>

class QLocalServer;
class QLocalSocket;
class Xpra;
class XpraServer;
class XpraViewer;

// The windows of programs that are started in a terminal from another computer are shown there. The program runs on the work computer
// as before, where WindowHost has a screen that nobody sees. A viewer shows what is on it on one computer at a time, which is the one
// where the user typed last in such a terminal. What the two say to each other goes through the connection that is there already.

// Between a socket and the other computer. It does not read more than the connection and the other end take.
class WindowBridge : public QObject
{
    Q_OBJECT

public:
    // Each one has another number, so that nothing from the one before gets into it
    WindowBridge(QLocalSocket *socket, MessageLink *link, quint32 number, QObject *parent);
    ~WindowBridge() override;

    quint32 number() const { return mNumber; }
    void write(const QByteArray &bytes);
    void wasTaken(qint64 count);
    void connectionLost() { mLink = nullptr; } // There is nobody to tell any more

signals:
    void ended(); // The socket

private:
    void read();

    QLocalSocket *mSocket;
    QPointer<MessageLink> mLink;
    quint32 mNumber;
    qint64 mOnTheWay = 0;
};

// On the work computer
class WindowHost : public QObject
{
    Q_OBJECT

public:
    explicit WindowHost(QObject *parent = nullptr);

    void add(const QString &computer, MessageLink *link);
    void remove(const QString &computer);
    bool handle(const QString &computer, MessageLink::Type type, const QByteArray &bytes); // Whether it is about them

    // For a new terminal that is asked for from there. It can take a moment. What it gets is empty when the windows can not be
    // shown there, and then they open here.
    void prepare(const QString &computer, const std::function<void(const QProcessEnvironment &environment)> &start);
    bool canShow(const QString &computer) const;
    bool has(qint64 process) const; // Whether the windows of a shell are shown by this
    void show(const QString &computer); // The user typed there. Empty for this one.
    void keep(); // Goes on in the program that replaces this one
    QStringList titles() const; // Of the windows that end with this

private:
    struct Computer {
        QPointer<MessageLink> link;
        bool isKnown = false; // Whether it can
        bool canShow = false;
        int dpi = 0; // For the text of the programs. 0 when it did not tell that.
        QPointer<WindowBridge> bridge = {};
    };

    using Start = std::function<void(const QProcessEnvironment &environment)>;
    struct Wanted {
        QString computer;
        Start start;
        QDeadlineTimer latest;
    };

    void tell(const Computer &computer); // What is missing here
    void startWaiting(); // When it is known where their windows can be
    void startServer(int dpi);
    void end();

    Xpra *mXpra = nullptr; // When it was needed
    QPointer<XpraServer> mServer;
    QList<Wanted> mWaiting;
    QTimer mWaitingTimer;
    QHash<QString, Computer> mComputers;
    bool mIsShown = false;
    QString mShownAt;
    QPointer<XpraViewer> mViewer; // When they are shown here
    QTimer mUsedTimer;
};

// On the other computer, for one connection
class WindowClient : public QObject
{
    Q_OBJECT

public:
    WindowClient(MessageLink *link, const QString &computer, Xpra *xpra, int textSize, QObject *parent);
    ~WindowClient() override;

    bool handle(MessageLink::Type type, const QByteArray &bytes);
    bool isReady() const; // The windows of new terminals are shown here
    QString problemThere() const { return mProblemThere; }
    QString commandThere() const { return mCommandThere; }

    // The size of the text in the programs, in percent. 0 is that of this computer. Many programs only look at it when they start.
    void setTextSize(int percent);
    static int usualTextSize();

signals:
    void changed(); // What is missing

private:
    void tell();
    void show(bool shown);

    MessageLink *mLink;
    const Xpra *mXpra;
    QString mComputer;
    int mTextSize;
    bool mIsKnownThere = false;
    QTemporaryDir mFolder; // Only this user can open the socket in it
    QLocalServer *mServer = nullptr;
    QPointer<WindowBridge> mBridge;
    XpraViewer *mViewer = nullptr;
    quint32 mNumber = 0;
    QString mProblemThere, mCommandThere;
};

#endif // PROGRAMWINDOWS_H
