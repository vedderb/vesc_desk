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

#include "processes.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#ifdef Q_OS_MACOS
#include <cstring>
#include <libproc.h>
#include <sys/sysctl.h>
#endif

using namespace Qt::StringLiterals;

#ifdef Q_OS_MACOS

QStringList processes::arguments(qint64 process)
{
    int mib[] = {CTL_KERN, KERN_PROCARGS2, int(process)};
    size_t size = 0;
    if (sysctl(mib, 3, nullptr, &size, nullptr, 0) != 0) {
        return {};
    }
    QByteArray data(qsizetype(size), 0);
    int count = 0;
    if (sysctl(mib, 3, data.data(), &size, nullptr, 0) != 0 || size < sizeof(count)) {
        return {};
    }
    data.truncate(qsizetype(size));

    // The number of arguments, the file of the program, zeros until the next part is aligned, the arguments, and then the environment
    memcpy(&count, data.constData(), sizeof(count));
    qsizetype pos = data.indexOf('\0', sizeof(count));
    while (pos >= 0 && pos < data.size() && data[pos] == '\0') {
        pos++;
    }
    QStringList list;
    while (pos >= 0 && pos < data.size() && list.size() < count) {
        const qsizetype end = data.indexOf('\0', pos);
        list.append(QString::fromUtf8(data.mid(pos, end < 0 ? -1 : end - pos)));
        pos = end < 0 ? end : end + 1;
    }
    return list;
}

QString processes::name(qint64 process)
{
    // The name that the system has is that of the file, which is the version for Claude Code, and the shell for a script
    static const QStringList interpreters{u"sh"_s, u"bash"_s, u"zsh"_s, u"dash"_s};
    const QStringList list = arguments(process);
    QString name = QFileInfo(list.value(0)).fileName();
    if (name.startsWith(u'-')) { // A shell that the user logged in with
        name.remove(0, 1);
    }
    return interpreters.contains(name) && QFileInfo(list.value(1)).isFile() ? QFileInfo(list[1]).fileName() : name;
}

QString processes::folder(qint64 process)
{
    proc_vnodepathinfo info = {};
    const int size = proc_pidinfo(int(process), PROC_PIDVNODEPATHINFO, 0, &info, sizeof(info));
    return size == int(sizeof(info)) ? QFile::decodeName(info.pvi_cdir.vip_path) : QString();
}

QList<qint64> processes::children(qint64 process)
{
    pid_t found[256];
    const int size = proc_listpids(PROC_PPID_ONLY, uint32_t(process), found, sizeof(found)); // In bytes
    QList<qint64> list;
    for (int i = 0; i < size / int(sizeof(pid_t)); i++) {
        if (found[i] > 0) {
            list.append(found[i]);
        }
    }
    return list;
}

QString processes::startTime(qint64)
{
    return QString();
}

QStringList processes::openFiles(qint64)
{
    return {};
}

#else

static QByteArray readFile(qint64 process, const QString &name)
{
    QFile file(u"/proc/%1/%2"_s.arg(process).arg(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QStringList processes::arguments(qint64 process)
{
    return QString::fromUtf8(readFile(process, u"cmdline"_s)).split(QChar(0), Qt::SkipEmptyParts);
}

QString processes::name(qint64 process)
{
    return QString::fromUtf8(readFile(process, u"comm"_s)).trimmed();
}

QString processes::folder(qint64 process)
{
    return QFile::symLinkTarget(u"/proc/%1/cwd"_s.arg(process));
}

QList<qint64> processes::children(qint64 process)
{
    QList<qint64> list;
    for (const QByteArray &child : readFile(process, u"task/%1/children"_s.arg(process)).split(' ')) {
        if (child.toLongLong() > 0) {
            list.append(child.toLongLong());
        }
    }
    return list;
}

QString processes::startTime(qint64 process)
{
    const QByteArray stat = readFile(process, u"stat"_s);
    return QString::fromLatin1(stat.mid(stat.lastIndexOf(')') + 2).split(' ').value(19)); // The 20th field after the name
}

QStringList processes::openFiles(qint64 process)
{
    QStringList list;
    for (const QFileInfo &file : QDir(u"/proc/%1/fd"_s.arg(process)).entryInfoList(QDir::Files | QDir::System)) {
        list.append(file.symLinkTarget());
    }
    return list;
}

#endif
