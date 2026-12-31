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

#include "keptterminals.h"
#include "shell.h"
#include <QDataStream>
#include <QFile>
#include <QTemporaryFile>
#include <cstring>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/mman.h>
#endif

using namespace Qt::StringLiterals;

namespace {

constexpr char variable[] = "VESC_DESK_TERMINALS"; // The process and the socket
constexpr quint32 version = 1;
constexpr int mostFiles = 250; // The system takes 253 at once

QList<KeptTerminal> &kept()
{
    static QList<KeptTerminal> list;
    return list;
}

// What is on the screens. It is only in memory where that is possible.
int makeFile(const QByteArray &data)
{
    int number = -1;
#ifdef Q_OS_LINUX
    number = memfd_create("terminals", MFD_CLOEXEC);
#endif
    if (number < 0) {
        QTemporaryFile temporary; // The name is gone at once
        if (temporary.open()) {
            number = fcntl(temporary.handle(), F_DUPFD_CLOEXEC, 3);
        }
    }
    QFile file;
    if (number >= 0 && (!file.open(number, QIODevice::WriteOnly) || file.write(data) != data.size() || !file.flush())) {
        ::close(number);
        return -1;
    }
    return number;
}

union Control {
    char bytes[CMSG_SPACE((mostFiles + 1) * sizeof(int))];
    cmsghdr header; // For its alignment
};

// They are in a message that waits in a socket and not just left open. Otherwise the program that keeps an AppImage mounted would get
// them too, and closing one here would not end what runs in it.
bool sendFiles(int socket, const QList<int> &files)
{
    char byte = 0;
    iovec data{&byte, 1};
    Control control = {};
    msghdr message = {};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control.bytes;
    message.msg_controllen = CMSG_SPACE(size_t(files.size()) * sizeof(int));
    cmsghdr *header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(size_t(files.size()) * sizeof(int));
    memcpy(CMSG_DATA(header), files.constData(), size_t(files.size()) * sizeof(int));
    return sendmsg(socket, &message, 0) == 1;
}

QList<int> receiveFiles(int socket)
{
    char byte = 0;
    iovec data{&byte, 1};
    Control control = {};
    msghdr message = {};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control.bytes;
    message.msg_controllen = sizeof(control.bytes);
    QList<int> files;
    if (recvmsg(socket, &message, MSG_DONTWAIT) != 1) {
        return files;
    }
    for (cmsghdr *header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_RIGHTS) {
            files.resize(qsizetype((header->cmsg_len - CMSG_LEN(0)) / sizeof(int)));
            memcpy(files.data(), CMSG_DATA(header), size_t(files.size()) * sizeof(int));
        }
    }
    for (const int file : std::as_const(files)) {
        fcntl(file, F_SETFD, FD_CLOEXEC);
    }
    return files;
}

} // namespace

void keepTerminal(const KeptTerminal &terminal)
{
    kept().append(terminal);
}

void replaceProgram(const QString &path)
{
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    QList<int> files{-1};
    const qsizetype count = qMin<qsizetype>(kept().size(), mostFiles);
    stream << version << qint32(count);
    for (const KeptTerminal &one : kept().first(count)) {
        stream << one.tab << qint32(one.index) << one.process << one.folder << one.toWrite << one.screen;
        files.append(one.file);
    }
    files[0] = count > 0 ? makeFile(data) : -1;
    int sockets[2];
    if (files[0] >= 0 && socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0 && sendFiles(sockets[1], files)) {
        // Both ends stay open, or the message would be gone
        qputenv(variable, QByteArray::number(getpid()) + ' ' + QByteArray::number(sockets[0]) + ' ' + QByteArray::number(sockets[1]));
    }
    QByteArray name = QFile::encodeName(path);
    char *arguments[] = {name.data(), nullptr};
    execv(name.constData(), arguments);
}

void receiveKeptTerminals()
{
    const QList<QByteArray> parts = qgetenv(variable).split(' ');
    qunsetenv(variable); // Not for the programs that are started from here
    const qint64 process = parts[0].toLongLong();
    const bool isThis = process == getpid(); // Something between the two can have started this one in a process of its own
    if (parts.size() != 3 || (!isThis && process != getppid())) {
        return;
    }
    const QList<int> files = receiveFiles(parts[1].toInt());
    ::close(parts[1].toInt());
    ::close(parts[2].toInt());
    if (files.isEmpty()) {
        return;
    }
    QFile file;
    QByteArray data;
    if (lseek(files[0], 0, SEEK_SET) == 0 && file.open(files[0], QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        data = file.readAll();
    }
    QDataStream stream(data);
    quint32 found = 0;
    qint32 count = 0;
    stream >> found >> count;
    for (int i = 1; i < files.size(); i++) {
        KeptTerminal one;
        qint32 index = 0;
        if (found == version && i <= count) {
            stream >> one.tab >> index >> one.process >> one.folder >> one.toWrite >> one.screen;
        }
        one.index = index;
        one.file = files[i];
        if (isThis && one.process > 0 && stream.status() == QDataStream::Ok) {
            kept().append(one);
        } else {
            ::close(files[i]); // The terminal ends
        }
    }
}

KeptTerminal takeKeptTerminal(const QString &tab, int index)
{
    for (int i = 0; i < kept().size(); i++) {
        if (kept()[i].tab == tab && kept()[i].index == index) {
            return kept().takeAt(i);
        }
    }
    return KeptTerminal();
}

void endKeptTerminals()
{
    while (!kept().isEmpty()) {
        Shell shell;
        shell.takeOver(kept().takeLast()); // Which ends with it
    }
}
