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
#include <QJsonObject>
#include <QThreadPool>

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
        QLocalSocket *socket;
        QString name; // Such as "Claude in vesc_tool"
        QString folder;
    };
    QList<Waiting> waiting() const { return mAllowed ? mWaiting : QList<Waiting>(); }
    bool send(const Waiting &to, const QString &text); // False when it is not there any more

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
};

#endif // AGENTS_H
