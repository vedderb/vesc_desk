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

#ifndef AGENTS_H
#define AGENTS_H

#include "viewer.h"
#include <QHash>
#include <QJsonObject>
#include <QThreadPool>
#include <functional>

class Workspace;
class QLocalSocket;

struct AgentPlace;

QString codeBlock(const QString &text); // For Markdown, with a fence that is longer than those in the text

// Does what agents ask for in one tab, and has those that wait for something from the user
class Agents : public QObject
{
    Q_OBJECT

public:
    Agents(const QString &tabId, Workspace *workspace);
    ~Agents() override;

    struct Waiting {
        QLocalSocket *socket; // nullptr on another computer
        QString name; // Such as "Claude in vesc_tool"
        QString folder;
        quint64 id;
        bool isInTerminal = false; // On another computer, and does not wait
    };
    QList<Waiting> waiting() const { return mAllowed || mIsCopy ? mWaiting : QList<Waiting>(); }
    enum Result { Taken, NotTaken, NotKnown }; // The last one when the connection to the other computer was lost
    using Done = std::function<void(Result result)>;
    void send(const Waiting &to, const QString &text, const Done &done); // Not taken when it is not there any more

    // For the same tab in a window on another computer
    struct State {
        QList<Waiting> waiting;
        QString lastAction;
        QString connectText;
        QString asked; // The one that wants to be allowed, or nothing
        quint32 timesAsked = 0;
    };
    void take(const State &state); // This is only a copy then
    void sent(quint32 number, Result result);
    void disconnected(); // There is no answer any more

    bool allowed() const { return mAllowed; }
    void setAllowed(bool allowed);
    // They show more than an agent is told, such as other repositories and comments that were not sent
    bool picturesAllowed() const { return mAllowed && mPicturesAllowed; }
    void setPicturesAllowed(bool allowed) { mPicturesAllowed = allowed; }
    void sayRestart(); // To those that wait, so that they come back
    QString lastAction() const { return mLastAction; } // With the time

    // What an agent has to know about something that is open
    static QString describe(const Location &location);
    // For the clipboard, with how to connect to this tab
    QString connectText() const;

    void handle(QLocalSocket *socket, const QJsonObject &request);
    static void answer(QLocalSocket *socket, bool ok, const QString &text, const QByteArray &picture = QByteArray());

signals:
    void changed(); // Who waits and what was done last
    void sendWanted(quint32 number, const Agents::Waiting &to, const QString &text); // On the other computer
    void asked(const QString &name); // An agent that is not allowed yet

private:
    void show(QLocalSocket *socket, const QString &name, const QJsonArray &places, bool onlyAdd);
    void showFound(QLocalSocket *socket, const QString &name, const QList<AgentPlace> &places, bool onlyAdd);
    void setLastAction(const QString &action);
    QString status() const;
    void writeCommand(QLocalSocket *socket, const QString &name, const QString &agent, const QJsonObject &request);
    void sendPicture(QLocalSocket *socket, const QString &name);
    QString command(const QString &name) const; // The whole command line

    QString mTabId;
    Workspace *mWorkspace;
    QThreadPool mPool;
    bool mAllowed = false;
    bool mPicturesAllowed = false;
    QList<Waiting> mWaiting;
    QList<QPointer<QLocalSocket>> mUnanswered; // Those of commands that take some time
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
    QString mLastAction;
    bool mIsCopy = false;
    QString mConnectText; // Of the other computer
    QHash<quint32, Done> mSent; // There
    quint32 mLastNumber = 0;
};
QDataStream &operator<<(QDataStream &stream, const Agents::State &state);
QDataStream &operator>>(QDataStream &stream, Agents::State &state);

#endif // AGENTS_H
