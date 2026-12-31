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

#include "agentserver.h"
#include "agentclient.h"
#include "agents.h"
#include "mainwindow.h"
#ifdef HAS_TERMINAL
#include "remotehost.h"
#endif
#include "workspace.h"
#include <QJsonDocument>
#include <QLocalSocket>

using namespace Qt::StringLiterals;

namespace {
constexpr qint64 maxRequest = 1 << 20;
}

AgentServer::AgentServer(MainWindow *window) : QObject(window), mWindow(window)
{
    mServer.setSocketOptions(QLocalServer::UserAccessOption);
    if (!mServer.listen(socketPath())) {
        QLocalServer::removeServer(socketPath()); // From one that crashed. When one still runs this one was not started, see main.
        if (!mServer.listen(socketPath())) {
            qWarning("Agents can not reach this window, as %s can not be used: %s", qPrintable(socketPath()), qPrintable(mServer.errorString()));
        }
    }
    connect(&mServer, &QLocalServer::newConnection, this, &AgentServer::newConnection);
}

AgentServer::~AgentServer()
{
    const auto sockets = findChildren<QLocalSocket *>();
    for (QLocalSocket *socket : sockets) {
        socket->disconnect(this);
    }
}

void AgentServer::newConnection()
{
    while (QLocalSocket *socket = mServer.nextPendingConnection()) {
        socket->setParent(this);
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]() {
            if (socket->canReadLine()) {
                handle(socket, QJsonDocument::fromJson(socket->readLine()).object());
            } else if (socket->bytesAvailable() > maxRequest) {
                socket->abort();
            }
        });
    }
}

void AgentServer::handle(QLocalSocket *socket, const QJsonObject &request)
{
    if (request.value("command"_L1).toString() == "open"_L1) { // The program was started again
        Agents::answer(socket, true, QString());
        for (const char *name : {"XDG_ACTIVATION_TOKEN", "DESKTOP_STARTUP_ID"}) {
            const QString token = request.value(QLatin1StringView(name)).toString();
            if (token.isEmpty()) {
                qunsetenv(name);
            } else {
                qputenv(name, token.toUtf8());
            }
        }
        mWindow->bringForward();
        mWindow->open(request.value("paths"_L1).toVariant().toStringList());
        return;
    }
#ifdef HAS_TERMINAL
    if (request.value("command"_L1).toString() == "link"_L1) { // From another computer
        mWindow->host()->take(socket, request);
        return;
    }
#endif
    const QString tab = request.value("tab"_L1).toString();
    if (Workspace *workspace = mWindow->workspaceFor(tab, request.value("folder"_L1).toString())) {
        workspace->agents()->handle(socket, request);
    } else if (!tab.isEmpty()) {
        Agents::answer(socket, false, u"No tab with the ID %1 is open. Go on without it, or leave out --tab to use the one with the "
                                      "repository that you are in."_s.arg(tab));
    } else {
        Agents::answer(socket, false, u"No repositories are open in VESC Desk. Open some with: %1 <folder> or <file>.md"_s
                       .arg(shellQuoted(programPath())));
    }
}
