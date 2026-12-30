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

#ifndef REMOTEHOST_H
#define REMOTEHOST_H

#include "remotelink.h"
#include <QElapsedTimer>
#include <QJsonObject>
#include <QHash>
#include <QMap>
#include <QLocalSocket>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <memory>

class MainWindow;
class Terminal;
class TerminalPanel;

// Lets a RepoWatch on another computer show the terminals of this one and type in them, see RemoteTab for its side. The programs only
// know this one: they go on when the other one is gone, and never wait for it.
// Agents can open the same socket, but they must not press Enter. So this is off until the user turns it on, and only a program that
// the SSH server of the system started is let in.
class RemoteHost : public QObject
{
    Q_OBJECT

public:
    explicit RemoteHost(MainWindow *window);
    ~RemoteHost() override;

    static bool isPossible(); // On this system
    bool isAllowed() const { return mAllowed; }
    void setAllowed(bool allowed); // Those that are connected are gone without it
    void take(QLocalSocket *socket, const QJsonObject &request); // From one that wants to connect
    QStringList names() const; // Of the computers that are connected
    void disconnectAll();

    // Whether what is at the other end of a socket was started by the SSH server. Tests have none.
    std::function<bool(qintptr socket)> comesFromSsh;

signals:
    void changed(); // Who is connected

private:
    struct Watched {
        qint64 notTaken = 0; // Bytes of output that are on the way
        bool needsScreen = true;
        QElapsedTimer sinceScreen = {};
    };
    struct Client {
        QPointer<QLocalSocket> socket;
        MessageLink *link;
        QString name;
        QString id; // Of its tab, also when it connects again
        QElapsedTimer sinceAlive = {};
        QMap<int, Watched> watched = {}; // The ID of the terminal
        QList<RemoteTerminal> told = {}; // The last list that it got
    };
    struct Known {
        QPointer<Terminal> terminal;
        QPointer<TerminalPanel> panel;
        QString owner; // The client that decides the size, as the user typed there last. Otherwise this window does.
    };

    void handle(Client *client, MessageLink::Type type, const QByteArray &bytes);
    void remove(Client *client, bool canComeBack = true);
    void release(const QString &owner);
    void update(); // The list, and who is still there
    void tell(Client *client);
    int idOf(Terminal *terminal, TerminalPanel *panel);
    void setOwner(int id, const QString &owner, QSize cells);
    void sendOutput(int id, const QByteArray &bytes);
    void sendScreen(Client *client, int id); // When it needs one and can take it

    MainWindow *mWindow;
    bool mAllowed = false;
    QList<std::shared_ptr<Client>> mClients;
    QMap<int, Known> mKnown;
    QHash<QString, QElapsedTimer> mGone; // The clients whose connection was lost. They keep the size for a while.
    QList<RemoteTerminal> mList;
    int mLastId = 0;
    QString mRun; // Another one each time that the program is started, where the terminals have other numbers
    QTimer mTimer;
};

#endif // REMOTEHOST_H
