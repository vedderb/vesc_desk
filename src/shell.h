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

#ifndef SHELL_H
#define SHELL_H

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QSize>

class QSocketNotifier;

// The shell of the user, or another program, in a pseudo terminal. It ends with this.
class Shell : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    ~Shell() override;

    bool start(const QString &folder, QSize cells, const QStringList &command = {}); // Without a command the shell of the user
    bool isStarted() const { return mTerminal >= 0; }
    QString error() const { return mProcess.errorString(); }
    void write(const QByteArray &bytes);
    void setSize(QSize cells);

    bool isInFront() const; // And no program that was started in it
    QString running() const; // The name of the program that is in front instead, if any
    QString folder() const; // Where the shell is now

signals:
    void received(const QByteArray &bytes);
    void ended();

private:
    void read();
    void writeMore();
    qint64 programInFront() const;

    QProcess mProcess;
    int mTerminal = -1; // Our end of it
    QString mFolder; // Where it was started
    QByteArray mToWrite; // When the program does not read
    QSocketNotifier *mReadable = nullptr;
    QSocketNotifier *mWritable = nullptr;
};

#endif // SHELL_H
