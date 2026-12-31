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

#include "nearby.h"
#include "remotetab.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QSysInfo>
#include <QUdpSocket>
#include <QUuid>
#include <pwd.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {
constexpr int announceMs = 2000;
constexpr int goneMs = 7000;
constexpr qsizetype mostComputers = 8;
constexpr qsizetype longestName = 40;
constexpr qsizetype largestMessage = 1000;
}

Nearby::Nearby(QObject *parent, quint16 port) : QObject(parent), mPort(port), mId(QUuid::createUuid().toString(QUuid::Id128))
{
    mAnnounceTimer.setInterval(announceMs);
    connect(&mAnnounceTimer, &QTimer::timeout, this, &Nearby::announce);
    mUpdateTimer.setInterval(announceMs);
    connect(&mUpdateTimer, &QTimer::timeout, this, &Nearby::update);
}

bool Nearby::isLocal(const QHostAddress &address)
{
    return address.isLoopback() || address.isPrivateUse() || address.isLinkLocal();
}

void Nearby::setAnnounced(bool announced)
{
    if (announced && !isAnnounced()) {
        mAnnounceTimer.start();
        announce();
    } else if (!announced) {
        mAnnounceTimer.stop();
    }
}

void Nearby::announce()
{
    const passwd *user = getpwuid(getuid());
    const QJsonObject message{{u"vesc_desk"_s, mId}, {u"name"_s, QSysInfo::machineHostName()}, {u"user"_s, QString::fromLocal8Bit(user ? user->pw_name : "")}};
    const QByteArray bytes = QJsonDocument(message).toJson(QJsonDocument::Compact);
    QList<QHostAddress> all = targets;
    if (all.isEmpty()) {
        const QList<QNetworkInterface> networks = QNetworkInterface::allInterfaces(); // They can change
        for (const QNetworkInterface &network : networks) {
            const auto flags = network.flags();
            if (flags & QNetworkInterface::IsRunning && flags & QNetworkInterface::CanBroadcast && !(flags & QNetworkInterface::IsLoopBack)) {
                const QList<QNetworkAddressEntry> entries = network.addressEntries();
                for (const QNetworkAddressEntry &entry : entries) {
                    if (isLocal(entry.ip())) {
                        all.append(entry.broadcast());
                    }
                }
            }
        }
    }
    QUdpSocket socket; // It is gone again after that
    for (const QHostAddress &address : std::as_const(all)) {
        if (!address.isNull()) {
            socket.writeDatagram(bytes, address, mPort);
        }
    }
}

void Nearby::setLooking(bool looking)
{
    if (looking == (mSocket != nullptr)) {
        return;
    } else if (looking) {
        mSocket = new QUdpSocket(this);
        connect(mSocket, &QUdpSocket::readyRead, this, &Nearby::read);
        mSocket->bind(QHostAddress::AnyIPv4, mPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
        mUpdateTimer.start();
    } else {
        mSocket->deleteLater();
        mSocket = nullptr;
        mUpdateTimer.stop();
        for (Heard &one : mHeard) { // What was found is still shown when the user comes back, and gets the time to be heard again
            one.last.invalidate();
        }
    }
}

void Nearby::read()
{
    while (mSocket && mSocket->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = mSocket->receiveDatagram(largestMessage);
        if (!isLocal(datagram.senderAddress())) {
            continue;
        }
        const QJsonObject message = QJsonDocument::fromJson(datagram.data()).object();
        const QString id = message["vesc_desk"_L1].toString();
        const QString address = message["user"_L1].toString() + u'@' + datagram.senderAddress().toString();
        const QString name = message["name"_L1].toString().simplified();
        if (id.isEmpty() || id == mId || name.isEmpty() || address.count(u'@') != 1 || !RemoteTab::isAddress(address)
                || (!mHeard.contains(id) && mHeard.size() >= mostComputers)) {
            continue;
        }
        Heard &heard = mHeard[id];
        if (heard.computer.address.isEmpty()) { // The first one when it is in several networks
            heard.computer = {name.left(longestName), address};
        }
        heard.last.start();
    }
    update();
}

void Nearby::update()
{
    for (Heard &one : mHeard) {
        if (!one.last.isValid()) {
            one.last.start();
        }
    }
    mHeard.removeIf([](const auto &one) { return one.value().last.elapsed() > goneMs; });
    QList<Computer> computers;
    for (const Heard &one : std::as_const(mHeard)) {
        computers.append(one.computer);
    }
    std::sort(computers.begin(), computers.end(), [](const Computer &a, const Computer &b) { return std::pair(a.name, a.address) < std::pair(b.name, b.address); });
    if (computers != mComputers) {
        mComputers = computers;
        emit changed();
    }
}
