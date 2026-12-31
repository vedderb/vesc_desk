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

#include <QCoreApplication>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTextStream>
#include <QTimer>
#include <cstdio>
#include <unistd.h>

using namespace Qt::StringLiterals;

// Does what VESC Desk needs of Xpra, for the tests. The screen sends back what it gets. The viewer writes in the file FAKE_XPRA_LOG what
// it shows, and sends a lot when it is asked to.

static QString valueOf(const QString &option)
{
    const QStringList arguments = QCoreApplication::arguments();
    for (const QString &one : arguments) {
        if (one.startsWith(option)) {
            return one.mid(option.size());
        }
    }
    return QString();
}

static void log(const QString &line)
{
    QFile file(qEnvironmentVariable("FAKE_XPRA_LOG"));
    if (file.open(QIODevice::Append)) {
        file.write(line.toUtf8() + '\n');
    }
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QString command = QCoreApplication::arguments().value(1);
    if (command == "--version"_L1) {
        printf("xpra v%s\n", qEnvironmentVariable("FAKE_XPRA_VERSION", u"7.0-r0"_s).toUtf8().constData());
        return 0;
    }
    if (command == "info"_L1) {
        printf("windows.focused=1\nwindows.7.icon-title=no\n%s", qgetenv("FAKE_XPRA_INFO").constData());
        return 0;
    }
    if (qEnvironmentVariable("XPRA_GSETTINGS_ALLOWLIST", u"auto"_s) != QString()) {
        log(u"%1 changes the look of the desktop"_s.arg(command));
    }
    if (command == "seamless"_L1) {
        auto *server = new QLocalServer(&app);
        QObject::connect(server, &QLocalServer::newConnection, server, [server]() {
            QLocalSocket *socket = server->nextPendingConnection();
            QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket]() { socket->write(socket->readAll()); });
        });
        if (!server->listen(valueOf(u"--bind="_s))) {
            return 1;
        }
        const QByteArray display = QCoreApplication::arguments().value(2).mid(1).toUtf8() + '\n';
        return write(valueOf(u"--displayfd="_s).toInt(), display.constData(), size_t(display.size())) > 0 ? QCoreApplication::exec() : 1;
    }
    // attach
    auto *socket = new QLocalSocket(&app);
    const QByteArray sent = QByteArray(3'000'000, 'x') + "end";
    auto *got = new QByteArray;
    QObject::connect(socket, &QLocalSocket::connected, socket, [socket, sent]() { socket->write(sent); });
    QObject::connect(socket, &QLocalSocket::readyRead, socket, [=]() {
        *got += socket->readAll();
        if (got->size() >= sent.size()) {
            log(u"%1 %2"_s.arg(*got == sent ? u"shown"_s : u"wrong"_s, valueOf(u"--title="_s)));
        }
    });
    QObject::connect(socket, &QLocalSocket::disconnected, &app, &QCoreApplication::quit);
    QObject::connect(socket, &QLocalSocket::errorOccurred, &app, &QCoreApplication::quit);
    socket->connectToServer(QCoreApplication::arguments().value(2).mid(int(qstrlen("socket://"))));
    return QCoreApplication::exec();
}
