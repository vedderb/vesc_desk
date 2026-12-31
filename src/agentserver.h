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

#ifndef AGENTSERVER_H
#define AGENTSERVER_H

#include <QJsonObject>
#include <QLocalServer>

class MainWindow;

// Takes the commands from the socket, see agentclient.h, and gives them to the tab that they are for
class AgentServer : public QObject
{
    Q_OBJECT

public:
    explicit AgentServer(MainWindow *window);
    ~AgentServer() override;

private:
    void newConnection();
    void handle(QLocalSocket *socket, const QJsonObject &request);

    MainWindow *mWindow;
    QLocalServer mServer;
};

#endif // AGENTSERVER_H
