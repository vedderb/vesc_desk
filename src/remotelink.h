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

#ifndef REMOTELINK_H
#define REMOTELINK_H

#include <QDataStream>
#include <QIODevice>
#include <QObject>
#include <QSize>

// What a RepoWatch on another computer and the one here send each other, see RemoteHost and RemoteTab. The other one starts
// "repowatch link" here with SSH, which only connects its input and output to the local socket. So SSH does all that has to do with
// who may connect, and no other port is open. The first thing in each direction is a line with JSON, and then messages come.

constexpr int linkVersion = 1; // Both have to have the same one
constexpr char linkStart[] = "\nrepowatch link\n"; // What the shell there writes before it is not for us

QString linkProgram(); // A link to this program, at a place that the other computer knows
int runLink();

class MessageLink : public QObject
{
    Q_OBJECT

public:
    enum Type : quint8 {
        // To the other computer
        Terminals, // All that there are, when something about them changes
        Screen, // Terminal::save(), at first and when the other one could not follow
        Output, // Of the program
        Size, // That the program has now
        Added, // The terminal that was asked for
        // From there
        Watch, // Show this terminal, with how many cells there is room for
        Typed,
        Room, // Has changed
        Taken, // How much of the output was used
        Add, // A terminal in the same folder
        Reset,
        Alive // Again and again
    };

    MessageLink(QIODevice *device, qsizetype largest, QObject *parent);

    template<typename... Values>
    void send(Type type, const Values &...values)
    {
        QByteArray bytes;
        QDataStream stream(&bytes, QIODevice::WriteOnly);
        stream.setVersion(QDataStream::Qt_6_0);
        (void)(stream << ... << values);
        write(type, bytes);
    }
    void read(); // What came before this was made

signals:
    void received(MessageLink::Type type, const QByteArray &bytes);
    void broken(); // It is not what the other program sends

private:
    void write(Type type, const QByteArray &bytes);

    QIODevice *mDevice;
    qsizetype mLargest;
    QByteArray mBytes;
};

// All values of a message. False when it does not have them.
template<typename... Values>
bool readMessage(const QByteArray &bytes, Values &...values)
{
    QDataStream stream(bytes);
    stream.setVersion(QDataStream::Qt_6_0);
    (void)(stream >> ... >> values);
    return stream.status() == QDataStream::Ok;
}

struct RemoteTerminal {
    qint32 id = 0;
    QString tab; // That it is in
    QString name;
    QString program; // Empty when the shell waits for a command
    QString writtenBy; // The agent that wrote what is at the prompt
    bool operator==(const RemoteTerminal &) const = default;
};
QDataStream &operator<<(QDataStream &stream, const RemoteTerminal &terminal);
QDataStream &operator>>(QDataStream &stream, RemoteTerminal &terminal);

#endif // REMOTELINK_H
