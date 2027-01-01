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

#ifndef REMOTELINK_H
#define REMOTELINK_H

#include <QColor>
#include <QDataStream>
#include <QIODevice>
#include <QObject>
#include <QSize>

// What a VESC Desk on another computer and the one here send each other, see RemoteHost and RemoteTab. The other one starts
// "vesc_desk link" here with SSH, which only connects its input and output to the local socket. So SSH does all that has to do with
// who may connect, and no other port is open. The first thing in each direction is a line with JSON, and then messages come.

constexpr int linkVersion = 9; // Both have to have the same one
constexpr char linkStart[] = "\nvesc_desk link\n"; // What the shell there writes before it is not for us

QString linkProgram(); // A link to this program, at a place that the other computer knows
int runLink();

// The values of a message, and all of them back. False when it does not have them.
template<typename... Values>
QByteArray packMessage(const Values &...values)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    (void)(stream << ... << values);
    return bytes;
}

template<typename... Values>
bool readMessage(const QByteArray &bytes, Values &...values)
{
    QDataStream stream(bytes);
    stream.setVersion(QDataStream::Qt_6_0);
    (void)(stream >> ... >> values);
    return stream.status() == QDataStream::Ok;
}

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
        Tabs, // Those with repositories and pages, which one was in front last, and what can be opened again
        Repository, // RemoteState, when something in it changes
        Answer, // To a question
        File, // That a link in a terminal is for
        ChatHead, // What there is to know about a chat besides what was said, see SharedChat
        ChatEntries, // What was said
        ChatQuestions, // That the user has to answer
        ChatTaken, // What the user wrote
        AgentsNow, // Agents::State of a tab
        AgentTold, // Whether it took what was sent to it
        Opened, // The tab that was asked for, or nothing and why
        CloseAsked, // What the user has to know before the tab is closed
        AskNow, // An agent about a page, which is saved, and the tab that has the agents
        WindowsProblem, // What is missing there to show windows of programs here, and the command that installs it
        ShowWindows, // Or not any more, see WindowHost
        Program, // See RemoteSource::programOf
        // In both directions
        State, // What is open in a tab, see SharedPeer
        StateTaken, // Its number
        Part, // Of one that was sent with sendLarge
        PartTaken,
        WindowBytes, // Between Xpra there and here, see WindowBridge
        WindowBytesTaken,
        WindowsClosed,
        // From there
        Watch, // Show this terminal, with how many cells there is room for
        Typed,
        Room, // Has changed
        Taken, // How much of the output was used
        Add, // A terminal in the same folder
        Reset,
        OpenTab, // Shows this one from now on
        OpenTerminal, // For a repository, or a new one in a folder of it
        Question, // See RemoteSource
        Cancel, // A question
        Link, // The user clicked it in a terminal
        Close, // A terminal
        WatchChat, // Everything in it from now on
        ChatAction, // RemoteChat::Action
        ToAgent, // One that waits, or runs in a terminal
        Open, // A folder or a file, in a tab of its own when it is in none
        CloseTab, // With what the user agreed to
        MoveTab, // Before another one, or to the end
        RenameTab,
        PageAction, // PageTab::Action
        CanShowWindows,
        WindowsOpened, // The viewer is connected
        WhichProgram, // For files with this ending
        OpenInProgram, // A file in a repository
        Alive, // Again and again
        Load, // To the other computer, as the answer to that. See ComputerLoad.
        NotOnePerRepo, // To the other computer: the tabs where a repository has no terminal or several
        OnePerRepo, // From there, with the programs that the user agreed to end
        OnePerRepoAsked, // To the other computer: the programs that this ends
        WindowsHere, // From there: the terminals of a tab get a new shell with its windows there, when nothing runs in them
        AskDetails, // From there, while its LoadPanel is open
        Details, // The answer, see LoadDetails
        OpenDescription, // From there: of the pull request for the branch of a repository, in a tab of its own
        MoveTerminal // From there: before another one in the same tab, or to the end
    };

    MessageLink(QIODevice *device, qsizetype largest, QObject *parent);

    template<typename... Values>
    void send(Type type, const Values &...values)
    {
        write(type, packMessage(values...));
    }
    // In parts, so that a key that is typed meanwhile does not have to wait for all of it. The other one gets it as if it was sent at once.
    // When there is a name it takes the place of one with the same that was not started yet.
    void sendLarge(Type type, const QByteArray &bytes, const QString &name = QString());
    void read(); // What came before this was made

signals:
    void received(MessageLink::Type type, const QByteArray &bytes);
    void broken(); // It is not what the other program sends

private:
    struct Large {
        Type type;
        QString name;
        QByteArray bytes;
        qsizetype sent = 0;
    };

    void write(Type type, const QByteArray &bytes);
    void writeParts();
    bool takePart(const QByteArray &bytes); // False when it is not one

    QIODevice *mDevice;
    qsizetype mLargest;
    QByteArray mBytes;
    QList<Large> mLarge; // Still to be sent
    qint64 mOnTheWay = 0; // Of the parts
    QByteArray mParts; // That came until now
};

struct RemotePlace { // A tab with repositories, or with a page
    QString id;
    QString title;
    QString place;
    bool isPage = false;
    QString usualTitle = {}; // Without the name that the user gave it
    bool operator==(const RemotePlace &) const = default;
};
QDataStream &operator<<(QDataStream &stream, const RemotePlace &place);
QDataStream &operator>>(QDataStream &stream, RemotePlace &place);

struct RemoteTerminal {
    qint32 id = 0;
    QString tab; // The ID of the one that it is in
    QString name;
    QString program; // Empty when the shell waits for a command
    QString writtenBy; // The agent that wrote what is at the prompt
    bool hasWindows = false; // Those of its programs are where the user typed last, and otherwise always on the work computer
    QColor color; // Of the repository that it is in now
    bool operator==(const RemoteTerminal &) const = default;
};
QDataStream &operator<<(QDataStream &stream, const RemoteTerminal &terminal);
QDataStream &operator>>(QDataStream &stream, RemoteTerminal &terminal);

#endif // REMOTELINK_H
