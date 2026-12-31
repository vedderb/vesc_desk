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

#include "computerload.h"
#include "git.h"
#include "programcopy.h"
#include "programwindows.h"
#include "remotelink.h"
#include "sharedtab.h"
#include "terminalpanel.h"
#include <QElapsedTimer>
#include <QJsonObject>
#include <QHash>
#include <QMap>
#include <QLocalSocket>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <functional>
#include <memory>
#include <optional>

class MainWindow;
class Repo;
class Tab;
class Shell;
class Terminal;
class Workspace;

// Lets a RepoWatch on another computer show the tabs with repositories and pages and the terminals of this one, and work in them, see RemoteTab for
// its side. The programs only know this one: they go on when the other one is gone, and never wait for it.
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
    void keepWindows() { mWindows.keep(); } // Of programs, in the one that replaces this one
    QStringList windows() const { return mWindows.titles(); }

    // Whether what is at the other end of a socket was started by the SSH server. Tests have none.
    std::function<bool(qintptr socket)> comesFromSsh;
    Program program = Program::own();

signals:
    void changed(); // Who is connected
    void programReplaced(); // By a newer one from another computer
    void restartWanted(); // To use it

private:
    struct Watched {
        qint64 notTaken = 0; // Bytes of output that are on the way
        bool needsScreen = true;
        QSize cells = {}; // That there is room for
        QElapsedTimer sinceScreen = {};
    };
    struct Client {
        QPointer<QLocalSocket> socket;
        MessageLink *link;
        QString name;
        QString id; // Of its tab, also when it connects again
        QElapsedTimer sinceAlive = {};
        LoadMeter load = {};
        DetailsMeter details = {};
        QMap<int, Watched> watched = {}; // The ID of the terminal
        QSet<int> toMove = {}; // Terminals that open their windows there when nothing runs in them any more
        QSet<int> moving = {}; // Those that wait for the screen of these windows
        QList<RemoteTerminal> told = {}; // The last list that it got
        QList<RemotePlace> places = {}; // The same for the tabs
        QStringList notOnePerRepo = {};
        QList<RemotePlace> before = {};
        QHash<QString, SharedPeer> open = {}; // The tabs that it shows
        QHash<quint32, CancelFlag> questions = {}; // That are not answered yet
        QSet<QString> chats = {}; // That it shows. They can come here before the tab has them.
        QHash<QString, QByteArray> agents = {}; // The last state of the agents in each tab that it got
    };
    struct Known {
        QPointer<Terminal> terminal;
        QPointer<TerminalPanel> panel;
        QString owner; // The client that decides the size, as the user typed there last. Otherwise this window does.
    };

    void startCopy(QLocalSocket *socket); // Of the program, instead of what is usual
    void sendProgram(QLocalSocket *socket);
    void takeProgram(QLocalSocket *socket, const QJsonObject &about);
    void handle(Client *client, MessageLink::Type type, const QByteArray &bytes);
    void remove(Client *client, bool canComeBack = true);
    void release(const QString &owner);
    void update(); // The list, and who is still there
    void tell(Client *client);
    int idOf(Terminal *terminal, TerminalPanel *panel);
    void setOwner(int id, const QString &owner, QSize cells);
    void moveWindows(int id, const QString &to); // Those of the programs in it are where the user types
    std::optional<TerminalPanel::Shared> shared(int id) const; // Nothing when it is closed
    void moveTerminal(const QString &client, int id, const std::optional<QString> &agreed = {}); // It gets a new shell, with its windows there
    void keepShell(int id, const Client *except);
    bool isGoodFor(const QString &client, const Shell *shell) const; // As its windows open there, or can not
    QStringList notOnePerRepo(const Client *client) const; // Tabs, also when windows of a terminal do not open there
    void listen(int id); // To what its shell writes
    void openTerminal(Client *client, Workspace *tab, const QString &repo, const QString &agent, const QString &folder);
    Client *find(const QString &client) const;
    void sendOutput(int id, const QByteArray &bytes);
    void sendScreen(Client *client, int id); // When it needs one and can take it
    bool handleTab(Client *client, MessageLink::Type type, const QByteArray &bytes); // Whether it is about one
    bool handleChat(Client *client, MessageLink::Type type, const QByteArray &bytes);
    bool handlePage(Client *client, MessageLink::Type type, const QByteArray &bytes);
    void open(Client *client, const QString &path, bool asPage);
    void opened(Client *client, const Tab *tab);
    void notOpened(Client *client, const QString &path);
    void openInProgram(Client *client, const QString &path); // With its windows there
    void openTab(Client *client, const QString &id);
    void shareChats(Client *client, Workspace *tab); // And the agents
    void sendTo(Client *client, Workspace *tab, quint32 number, quint64 agent, bool isInTerminal, const QString &text);
    SharedTab *share(Tab *tab);
    void sendState(Client *client, const QString &tab, const QVariantMap &state);
    void sendRepo(Client *client, const QString &tab, const Repo *repo);
    void answer(const std::shared_ptr<Client> &client, quint32 number, const QByteArray &question);

    MainWindow *mWindow;
    bool mAllowed = false;
    QList<std::shared_ptr<Client>> mClients;
    QMap<int, Known> mKnown;
    QHash<QString, QElapsedTimer> mGone; // The clients whose connection was lost. They keep the size for a while.
    QList<RemoteTerminal> mList;
    QList<RemotePlace> mPlaces;
    QList<RemotePlace> mBefore; // What can be opened again, with its file as the ID
    QString mFront; // The tab where the user was last
    int mLastId = 0;
    QString mRun; // Another one each time that the program is started, where the terminals have other numbers
    QTimer mTimer;
    QList<QPointer<QLocalSocket>> mCopies; // That the program is sent or received with
    QPointer<ProgramReceiver> mReceiver;
    bool isBusy() const; // A restart would stop something
    QTimer mRestartTimer; // Waits until it is not
    QThreadPool mPool; // For the questions
    WindowHost mWindows;
};

#endif // REMOTEHOST_H
