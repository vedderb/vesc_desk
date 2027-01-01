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

#include "computerload.h"
#include "theme.h"
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QPainter>
#include <QSet>
#ifdef Q_OS_LINUX
#include <sys/statvfs.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace {

QByteArray contents(const QString &name)
{
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Of a line of /proc/stat: user, nice, system, idle, iowait, irq, softirq and steal. The two after them are in user and nice already.
LoadTimes timesIn(const QByteArray &line)
{
    constexpr int idle = 3, iowait = 4, last = 7;
    const QList<QByteArray> times = line.simplified().split(' ').mid(1);
    LoadTimes sum;
    for (int i = 0; i <= last && i < times.size(); i++) {
        sum.all += times[i].toULongLong();
        sum.busy += i == idle || i == iowait ? 0 : times[i].toULongLong();
    }
    return sum;
}

int percentSince(const LoadTimes &before, const LoadTimes &now)
{
    if (now.all <= before.all || now.busy < before.busy) { // The time that it waited can go back a bit
        return 0;
    }
    return qRound(100 * qMin(1.0, double(now.busy - before.busy) / double(now.all - before.all)));
}

// A line of /proc/meminfo, in bytes
qint64 memoryIn(const QByteArray &meminfo, const QByteArray &name)
{
    for (const QByteArray &line : meminfo.split('\n')) {
        const QList<QByteArray> words = line.simplified().split(' ');
        if (words[0] == name + ':' && words.size() > 1) {
            return words[1].toLongLong() * 1024;
        }
    }
    return 0;
}

QList<LoadDetails::Disk> readDisks()
{
    QList<LoadDetails::Disk> disks;
#ifdef Q_OS_LINUX
    for (const QString &place : diskPlaces(contents(u"/proc/self/mounts"_s))) {
        struct statvfs about;
        if (statvfs(QFile::encodeName(place).constData(), &about) == 0 && about.f_blocks > 0) {
            disks.append({place, qint64(about.f_blocks * about.f_frsize), qint64(about.f_bavail * about.f_frsize)});
        }
    }
#endif
    return disks;
}

} // namespace

// Not those in the network, as asking about one waits forever when it is not there
QStringList diskPlaces(const QByteArray &mounts)
{
    QStringList places;
    QSet<QByteArray> devices;
    for (const QByteArray &line : mounts.split('\n')) {
        const QList<QByteArray> words = line.split(' ');
        if (words.size() < 2) {
            continue;
        }
        const QByteArray &device = words[0];
        QByteArray place = words[1];
        const bool isDisk = place == "/" || (device.startsWith("/dev/") && !device.startsWith("/dev/loop") && !place.startsWith("/boot"));
        if (isDisk && !devices.contains(device)) {
            devices.insert(device);
            places.append(QFile::decodeName(place.replace("\\040", " ")));
        }
    }
    return places;
}

ComputerLoad LoadMeter::read()
{
    return take(contents(u"/proc/stat"_s), contents(u"/proc/meminfo"_s));
}

ComputerLoad LoadMeter::take(const QByteArray &stat, const QByteArray &meminfo)
{
    const LoadTimes now = timesIn(stat.left(stat.indexOf('\n'))); // Of all cores
    ComputerLoad load;
    load.processor = percentSince(mBefore, now);
    mBefore = now;
    load.allMemory = memoryIn(meminfo, "MemTotal");
    load.memory = qMax<qint64>(0, load.allMemory - memoryIn(meminfo, "MemAvailable")); // What is only kept to be faster is available too
    return load;
}

std::optional<LoadDetails> DetailsMeter::read()
{
    constexpr int longestMs = 10000;
    QHash<int, QByteArray> processes;
    for (const QString &name : QDir(u"/proc"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::NoSort)) {
        const int id = name.toInt();
        if (id > 0) {
            processes.insert(id, contents(u"/proc/%1/stat"_s.arg(id)));
        }
    }
    LoadDetails details = take(contents(u"/proc/stat"_s), contents(u"/proc/meminfo"_s), processes);
    details.disks = readDisks();
    const bool isGood = mSince.isValid() && mSince.elapsed() < longestMs;
    mSince.start();
    return isGood ? std::optional(details) : std::nullopt;
}

LoadDetails DetailsMeter::take(const QByteArray &stat, const QByteArray &meminfo, const QHash<int, QByteArray> &processes)
{
    constexpr qsizetype most = 8;
    LoadDetails details;
    details.allSwap = memoryIn(meminfo, "SwapTotal");
    details.swap = qMax<qint64>(0, details.allSwap - memoryIn(meminfo, "SwapFree"));
    const QList<QByteArray> lines = stat.split('\n');
    const LoadTimes all = timesIn(lines[0]);
    const quint64 passed = all.all > mBefore.all ? all.all - mBefore.all : 0;
    mBefore = all;
    QList<LoadTimes> cores;
    for (qsizetype i = 1; i < lines.size() && lines[i].startsWith("cpu"); i++) {
        cores.append(timesIn(lines[i]));
        details.cores.append(percentSince(mCores.value(i - 1), cores.last()));
    }
    mCores = cores;

    QHash<int, quint64> times;
    QHash<QString, LoadDetails::Program> programs;
#ifdef Q_OS_LINUX
    static const qint64 pageSize = sysconf(_SC_PAGESIZE);
#else
    constexpr qint64 pageSize = 4096;
#endif
    for (auto it = processes.cbegin(); it != processes.cend(); ++it) {
        // The name is in brackets and can have some itself. After it are the state, and later the time in the program and in the system.
        constexpr int user = 11, system = 12, pages = 21;
        const qsizetype from = it->indexOf('('), to = it->lastIndexOf(')');
        const QList<QByteArray> values = it->mid(to + 2).split(' ');
        if (from < 0 || to < from || values.size() <= pages) {
            continue; // It ended meanwhile
        }
        const quint64 time = values[user].toULongLong() + values[system].toULongLong(), before = mProcesses.value(it.key(), time);
        times.insert(it.key(), time);
        const QString name = QString::fromUtf8(it->mid(from + 1, to - from - 1));
        LoadDetails::Program &program = programs[name];
        program.name = name;
        program.count++;
        program.memory += values[pages].toLongLong() * pageSize;
        if (passed > 0 && time > before) {
            program.processor += qMin(100.0, 100.0 * double(time - before) / double(passed));
        }
    }
    mProcesses = times;

    QList<LoadDetails::Program> list = programs.values();
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.memory > b.memory; });
    details.programs = list.mid(0, most);
    list.remove(0, details.programs.size());
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.processor > b.processor; });
    details.programs += list.mid(0, most); // Those with the most of both are in one of the two
    return details;
}

QDataStream &operator<<(QDataStream &stream, const LoadDetails &details)
{
    stream << details.cores << details.swap << details.allSwap << qint32(details.programs.size());
    for (const LoadDetails::Program &program : details.programs) {
        stream << program.name << program.count << program.processor << program.memory;
    }
    stream << qint32(details.disks.size());
    for (const LoadDetails::Disk &disk : details.disks) {
        stream << disk.place << disk.size << disk.free;
    }
    return stream;
}

QDataStream &operator>>(QDataStream &stream, LoadDetails &details)
{
    qint32 count = 0;
    stream >> details.cores >> details.swap >> details.allSwap >> count;
    for (qint32 i = 0; i < count && stream.status() == QDataStream::Ok; i++) {
        LoadDetails::Program program;
        stream >> program.name >> program.count >> program.processor >> program.memory;
        details.programs.append(program);
    }
    count = 0;
    if (!stream.atEnd()) { // An older one does not tell them
        stream >> count;
    }
    for (qint32 i = 0; i < count && stream.status() == QDataStream::Ok; i++) {
        LoadDetails::Disk disk;
        stream >> disk.place >> disk.size >> disk.free;
        details.disks.append(disk);
    }
    return stream;
}

QIcon ComputerLoad::icon() const
{
    if (allMemory <= 0) {
        return QIcon();
    }
    constexpr double much = 0.9;
    QPixmap pixmap(64, 64); // It is made smaller
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setPen(Qt::NoPen);
    QRectF bar(5, 4, 23, 56);
    for (const double part : {processor / 100.0, double(memory) / double(allMemory)}) {
        const double height = bar.height() * qBound(0.0, part, 1.0);
        painter.fillRect(bar, colors().lineStrong);
        painter.fillRect(bar.adjusted(0, bar.height() - height, 0, 0), part >= much ? colors().noteLine : colors().title);
        bar.translate(31, 0);
    }
    painter.end();
    return QIcon(pixmap);
}
