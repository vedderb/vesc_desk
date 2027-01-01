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

#ifndef COMPUTERLOAD_H
#define COMPUTERLOAD_H

#include <QElapsedTimer>
#include <QHash>
#include <QIcon>
#include <QList>
#include <QString>
#include <optional>

// How busy a computer is
struct ComputerLoad {
    int processor = 0; // Percent of all cores together
    qint64 memory = 0; // Bytes that are used
    qint64 allMemory = 0; // 0 when nothing is known

    QIcon icon() const; // Two bars, and none when nothing is known
};

// More about it, for LoadPanel
struct LoadDetails {
    struct Program { // All that have the same name
        QString name;
        qint32 count = 0;
        double processor = 0; // Percent of all cores together
        qint64 memory = 0;
    };
    struct Disk {
        QString place; // Where it is mounted
        qint64 size = 0;
        qint64 free = 0; // For a user
    };
    QList<qint32> cores; // Percent
    qint64 swap = 0;
    qint64 allSwap = 0;
    QList<Program> programs; // Those that take the most of the processor or of the memory
    QList<Disk> disks;
};
QDataStream &operator<<(QDataStream &stream, const LoadDetails &details);
QDataStream &operator>>(QDataStream &stream, LoadDetails &details);

QStringList diskPlaces(const QByteArray &mounts); // Of the disks in /proc/self/mounts, each one once

struct LoadTimes { // Since the computer was started
    quint64 busy = 0;
    quint64 all = 0;
};

// For the computer that this runs on. Linux keeps the numbers in files, so nothing else has to be started or waited for.
class LoadMeter
{
public:
    ComputerLoad read(); // Of the processor since the last time
    ComputerLoad take(const QByteArray &stat, const QByteArray &meminfo); // What is in those files of /proc

private:
    LoadTimes mBefore;
};

class DetailsMeter
{
public:
    std::optional<LoadDetails> read(); // Nothing when it was not asked shortly before, as there is nothing to compare with
    LoadDetails take(const QByteArray &stat, const QByteArray &meminfo, const QHash<int, QByteArray> &processes); // The stat file of each

private:
    QElapsedTimer mSince;
    LoadTimes mBefore;
    QList<LoadTimes> mCores;
    QHash<int, quint64> mProcesses; // The time that each one took
};

#endif // COMPUTERLOAD_H
