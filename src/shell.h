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

#ifndef SHELL_H
#define SHELL_H

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSize>
#include <QTimer>

// That of this program, without what it has from where it was started
QProcessEnvironment shellEnvironment();

// Waits until a program that this one started has ended, and ends it when that takes longer
void endChild(qint64 process, int ms);

class QSocketNotifier;
struct KeptTerminal;

// The shell of the user, or another program, in a pseudo terminal. It ends with this.
class Shell : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~Shell() override;
    void close(); // The programs in it are told that their terminal is gone. They get some time when this is deleted.

    // Without a command the shell of the user. With pipes its input and output are those of process(), and the terminal only has its
    // errors and what it asks the user, as SSH does with passwords.
    bool start(const QString &folder, QSize cells, const QStringList &command = {}, bool withPipes = false);
    QProcess *process() const { return mProcess; }
    void setTab(const QString &id) { mTab = id; } // For agents that are started in it
    void setEnvironment(const QProcessEnvironment &environment) { mEnvironment = environment; } // Instead of shellEnvironment()
    bool isStarted() const { return mTerminal >= 0; }
    QString error() const { return mProcess ? mProcess->errorString() : QString(); }

    // The program goes on, but not with this. Without a file when there is none that runs.
    KeptTerminal release();
    void takeOver(const KeptTerminal &terminal);
    void read(); // What there is now
    void write(const QByteArray &bytes);
    void setSize(QSize cells);

    bool isInFront() const; // And no program that was started in it
    bool isIdle() const; // Nothing runs, also not in the background, and no command is half written
    QString running() const; // The name of the program that is in front instead, if any
    QString inBackground() const; // The same for one that was put there, or that waits for fg
    qint64 programInFront() const; // Its process, which can be the shell. 0 or less when there is none
    qint64 shellProcess() const { return mShell; }
    QString folder() const; // Where the shell is now

signals:
    void received(const QByteArray &bytes);
    void ended();

private:
    bool isInLineMode() const; // What is typed waits for Enter, and is for the shell when no program reads it
    void useTerminal(int file);
    void writeMore();
    void checkEnd(); // Of a shell that was taken over

    QProcess *mProcess = nullptr; // Not for one that was taken over
    qint64 mShell = 0; // Its process, 0 when it is not running
    QTimer mEndTimer;
    int mTerminal = -1; // Our end of it
    QString mTab;
    QProcessEnvironment mEnvironment;
    QString mFolder; // Where it was started
    bool mIsLineEmpty = true; // As far as it is known
    QByteArray mToWrite; // When the program does not read
    QSocketNotifier *mReadable = nullptr;
    QSocketNotifier *mWritable = nullptr;
};

#endif // SHELL_H
