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

#ifndef PROGRAMCOPY_H
#define PROGRAMCOPY_H

#include <QCryptographicHash>
#include <QFile>
#include <QJsonObject>
#include <QObject>
#include <QTimer>

class QIODevice;

// A VESC Desk, here or on another computer. They tell each other which one they are when they connect, also when their versions do not
// fit together, so that the user can let the older one be replaced by the newer one over the same connection. This part of what they
// say can not change, as any version has to understand it.
struct Program
{
    QString version;
    qint64 time = 0; // Of the commit that it was built from
    qint64 size = 0;
    QString system; // Such as linux-x86_64. Empty when it is no AppImage.
    bool canBeReplaced = false;
    QString file; // Only of the one here

    static Program own();
    static Program from(const QJsonObject &object);
    QJsonObject toJson() const;
    bool canReplace(const Program &other) const; // As it is newer
    Program now() const; // Its file can have been replaced since this program was started, which uses the new one after a restart
};

// Writes a file to a connection, not faster than that takes it
class FileSender : public QObject
{
    Q_OBJECT

public:
    FileSender(QIODevice *to, const QString &file);
    static QByteArray hashOf(const QString &file); // Empty when it can not be read

signals:
    void progress(int percent);

private:
    void write();

    QIODevice *mTo;
    QFile mFile;
};

// Reads a newer program from a connection, and replaces the older one with it when all of it is there and it starts. Only one can come
// at a time for the same file.
class ProgramReceiver : public QObject
{
    Q_OBJECT

public:
    ProgramReceiver(QIODevice *from, const Program &older, const Program &newer, const QByteArray &hash);
    ~ProgramReceiver() override;
    void read(); // Also what is there already
    bool hasAll() const { return mLeft == 0; }

signals:
    void progress(int percent);
    void ended(const QString &error); // Nothing when it was replaced

private:
    void end(const QString &error);
    void test();
    void release();

    QIODevice *mFrom;
    Program mOlder, mNewer;
    QFile mFile; // Beside it until then
    qint64 mLeft;
    QTimer mSilence; // Nothing arrives, although the connection is still there
    QByteArray mWanted;
    QCryptographicHash mHash;
    bool mIsTesting = false; // All of it is there, in a file that is closed
    bool mIsEnded = false;
};

#endif // PROGRAMCOPY_H
