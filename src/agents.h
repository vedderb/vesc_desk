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
#include <QLocalServer>
#include <QThreadPool>

class MainWindow;
class QLocalSocket;

// Takes the commands of agents, see agentclient.h, and has those that wait for something from the user
class Agents : public QObject
{
    Q_OBJECT

public:
    Agents(const QString &windowId, MainWindow *window);
    ~Agents() override;

    struct Waiting {
        QLocalSocket *socket;
        QString name; // Such as "Claude in vesc_tool"
        QString folder;
    };
    const QList<Waiting> &waiting() const { return mWaiting; }
    bool send(const Waiting &to, const QString &text); // False when it is not there any more

    bool allowed() const { return mAllowed; }
    void setAllowed(bool allowed);
    void sayRestart(); // To those that wait, so that they come back
    QString lastAction() const { return mLastAction; }

    // What an agent has to know about something that is open
    static QString describe(const Location &location);
    // For the clipboard, with how to connect to this window
    QString connectText() const;

signals:
    void changed(); // Who waits and what was done last
    void asked(const QString &name); // An agent that is not allowed yet

private:
    void newConnection();
    void handle(QLocalSocket *socket, const QJsonObject &request);
    void show(QLocalSocket *socket, const QString &name, const QJsonArray &places, bool onlyAdd);
    QString status() const;
    QString command(const QString &name) const; // The whole command line
    static void answer(QLocalSocket *socket, bool ok, const QString &text);

    QString mWindowId;
    MainWindow *mWindow;
    QLocalServer mServer;
    QThreadPool mPool;
    bool mAllowed = false;
    QList<Waiting> mWaiting;
    QString mLastAction;
};

#endif // AGENTS_H
