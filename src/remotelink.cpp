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

#include "remotelink.h"
#include "agentclient.h"
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QtEndian>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif

using namespace Qt::StringLiterals;

QString linkProgram()
{
    return QDir::homePath() + u"/.local/share/vesc_desk/vesc_desk"_s;
}

static bool writeAll(int file, const char *bytes, size_t count)
{
    while (count > 0) {
        const ssize_t part = write(file, bytes, count);
        if (part <= 0) {
            return false;
        }
        bytes += part;
        count -= size_t(part);
    }
    return true;
}

int runLink()
{
#ifdef Q_OS_LINUX
    prctl(PR_SET_DUMPABLE, 0); // So that other programs can not write in its input, which would be as if the user typed
#endif
    writeAll(STDOUT_FILENO, linkStart, strlen(linkStart));
    const QByteArray path = QFile::encodeName(socketPath());
    const int window = socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    qstrncpy(address.sun_path, path.constData(), sizeof(address.sun_path));
    if (path.size() >= qsizetype(sizeof(address.sun_path)) || connect(window, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0) {
        const char answer[] = "{\"ok\":false,\"text\":\"VESC Desk is not open there.\"}\n";
        writeAll(STDOUT_FILENO, answer, strlen(answer));
        return 1;
    }
    pollfd from[] = {{STDIN_FILENO, POLLIN, 0}, {window, POLLIN, 0}};
    const int to[] = {window, STDOUT_FILENO};
    static char bytes[65536];
    while (poll(from, 2, -1) > 0 || errno == EINTR) {
        for (int i = 0; i < 2; i++) {
            if (from[i].revents) {
                const ssize_t count = read(from[i].fd, bytes, sizeof(bytes));
                if (count <= 0 || !writeAll(to[i], bytes, size_t(count))) {
                    return 0; // One of the two is gone
                }
            }
        }
    }
    return 0;
}

MessageLink::MessageLink(QIODevice *device, qsizetype largest, QObject *parent) : QObject(parent), mDevice(device), mLargest(largest)
{
    connect(device, &QIODevice::readyRead, this, &MessageLink::read);
}

void MessageLink::write(Type type, const QByteArray &bytes)
{
    char start[5];
    qToBigEndian(quint32(bytes.size()), start);
    start[4] = char(type);
    mDevice->write(QByteArray(start, sizeof(start)) + bytes);
}

void MessageLink::sendLarge(Type type, const QByteArray &bytes, const QString &name)
{
    const auto same = std::find_if(mLarge.begin(), mLarge.end(), [&](const Large &one) { return !name.isEmpty() && one.name == name && one.sent == 0; });
    if (same != mLarge.end()) {
        same->bytes = bytes;
    } else {
        mLarge.append({type, name, bytes});
    }
    writeParts();
}

void MessageLink::writeParts()
{
    constexpr qsizetype partSize = 32 * 1024;
    constexpr qint64 mostOnTheWay = 256 * 1024;
    while (!mLarge.isEmpty() && mOnTheWay < mostOnTheWay) {
        Large &one = mLarge.first();
        const QByteArray part = one.bytes.mid(one.sent, partSize);
        one.sent += part.size();
        mOnTheWay += part.size();
        const bool isLast = one.sent >= one.bytes.size();
        send(Part, quint8(one.type), isLast, part);
        if (isLast) {
            mLarge.removeFirst();
        }
    }
}

bool MessageLink::takePart(const QByteArray &bytes)
{
    quint8 type = 0;
    bool isLast = false;
    QByteArray part;
    if (!readMessage(bytes, type, isLast, part) || mParts.size() + part.size() > mLargest || type == Part) {
        return false;
    }
    send(PartTaken, qint64(part.size()));
    mParts += part;
    if (isLast) {
        const QByteArray whole = mParts;
        mParts.clear(); // First, as another message can be read before this one is done
        emit received(Type(type), whole);
    }
    return true;
}

void MessageLink::read()
{
    constexpr qsizetype startSize = 5;
    mBytes += mDevice->readAll();
    const QPointer<MessageLink> self(this); // A message can end the connection
    qsizetype at = 0;
    while (mBytes.size() - at >= startSize) {
        const qsizetype size = qFromBigEndian<quint32>(mBytes.constData() + at);
        if (size > mLargest) {
            mBytes.clear();
            emit broken();
            return;
        } else if (mBytes.size() - at - startSize < size) {
            break;
        }
        const Type type = Type(mBytes[at + startSize - 1]);
        const QByteArray bytes = mBytes.mid(at + startSize, size);
        at += startSize + size;
        qint64 taken = 0;
        if (type == Part) {
            if (!takePart(bytes) && self) {
                mBytes.clear();
                emit broken();
                return;
            }
        } else if (type == PartTaken) {
            mOnTheWay -= readMessage(bytes, taken) ? taken : 0;
            writeParts();
        } else {
            emit received(type, bytes);
        }
        if (!self) {
            return;
        }
    }
    mBytes.remove(0, at);
}

QDataStream &operator<<(QDataStream &stream, const RemoteTerminal &terminal)
{
    return stream << terminal.id << terminal.tab << terminal.name << terminal.program << terminal.writtenBy << terminal.hasWindows << terminal.color;
}

QDataStream &operator>>(QDataStream &stream, RemoteTerminal &terminal)
{
    return stream >> terminal.id >> terminal.tab >> terminal.name >> terminal.program >> terminal.writtenBy >> terminal.hasWindows >> terminal.color;
}

QDataStream &operator<<(QDataStream &stream, const RemotePlace &place)
{
    return stream << place.id << place.title << place.place << place.isPage << place.usualTitle;
}

QDataStream &operator>>(QDataStream &stream, RemotePlace &place)
{
    return stream >> place.id >> place.title >> place.place >> place.isPage >> place.usualTitle;
}
