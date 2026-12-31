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

#ifndef NEARBY_H
#define NEARBY_H

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTimer>

class QUdpSocket;

// Finds VESC Desk on other computers in the same network. One that wants to be found sends its name again and again to all others,
// and does not listen to anything. That is off each time the program starts. The others only listen while Home is open.
// Anybody in the network can send such a name, so it is only an address to try. SSH checks that it is the right computer.
class Nearby : public QObject
{
    Q_OBJECT

public:
    struct Computer {
        QString name;
        QString address; // For SSH
        bool operator==(const Computer &) const = default;
    };

    explicit Nearby(QObject *parent = nullptr, quint16 port = 47653);

    static bool isLocal(const QHostAddress &address); // Not one on the internet

    void setAnnounced(bool announced);
    bool isAnnounced() const { return mAnnounceTimer.isActive(); }
    void setLooking(bool looking);
    const QList<Computer> &computers() const { return mComputers; } // By name

    QList<QHostAddress> targets; // Instead of all networks, for tests

signals:
    void changed(); // Which computers there are

private:
    struct Heard {
        Computer computer;
        QElapsedTimer last;
    };

    void announce();
    void read();
    void update(); // Those that do not send any more are gone

    quint16 mPort;
    QString mId; // Another one each time, only to know the same computer in two networks and this one
    QUdpSocket *mSocket = nullptr; // While it looks
    QTimer mAnnounceTimer;
    QTimer mUpdateTimer;
    QHash<QString, Heard> mHeard;
    QList<Computer> mComputers;
};

#endif // NEARBY_H
