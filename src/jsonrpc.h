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

#ifndef JSONRPC_H
#define JSONRPC_H

#include <QHash>
#include <QJsonObject>
#include <QProcess>
#include <functional>

// A program that is started here and talks JSON-RPC over its input and output, with one message in each line. It ends with this.
class JsonRpc : public QObject
{
    Q_OBJECT

public:
    using Answer = std::function<void(const QJsonObject &result, const QJsonObject &error)>; // One of them is empty

    explicit JsonRpc(QObject *parent = nullptr);
    ~JsonRpc() override;
    void close(); // It is told to end, and gets some time for it when this is deleted
    void stop(); // Waits until it has ended. Not from an answer.

    void start(const QString &program, const QProcessEnvironment &environment, const QString &folder);
    bool isRunning() const { return mProcess.state() != QProcess::NotRunning; }

    void call(const QString &method, const QJsonObject &params, const Answer &answer);
    void notify(const QString &method, const QJsonObject &params);
    void reply(const QJsonValue &id, const QJsonObject &result);
    void refuse(const QJsonValue &id, const QString &reason); // What it asks for is not there

signals:
    void requested(const QJsonValue &id, const QString &method, const QJsonObject &params);
    void notified(const QString &method, const QJsonObject &params);
    void ended(const QString &reason); // By itself. What was called gets no answer.

private:
    void send(QJsonObject message);
    void read();
    void take(const QJsonObject &message);

    QProcess mProcess;
    QByteArray mBuffer; // The start of a line
    QByteArray mErrors; // The last of what it wrote for people
    QHash<int, Answer> mCalls;
    int mLastCall = 0;
};

#endif // JSONRPC_H
