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

#ifndef SHAREDTAB_H
#define SHAREDTAB_H

#include <QElapsedTimer>
#include <QMap>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

class Repo;
class Tab;

// One side of the link knows with this what the other one has of a tab. Both count what they send, and say which one they took last.
class SharedPeer
{
public:
    QByteArray pack(const QString &tab, const QVariantMap &state); // MessageLink::State
    static bool read(const QByteArray &bytes, QString &tab, quint32 &number, quint32 &taken, QVariantMap &state);
    void wasTaken(quint32 number); // By the other one
    bool isUpToDate(quint32 taken) const { return taken == mSent; } // Whether the other one had all from here
    // What both have after this one came. What the user wrote or added here, and the other one did not know, is not lost.
    QVariantMap merge(quint32 number, const QVariantMap &theirs, const QVariantMap &mine);
    void startAgain(); // In a new connection
    const QVariantMap &agreed() const { return mAgreed; }

private:
    quint32 mSent = 0, mTaken = 0;
    QMap<quint32, QVariantMap> mOnTheWay;
    QVariantMap mAgreed; // The last one that both had
    QList<QVariantMap> mUnsure; // Sent before the connection was lost, so the other one can have one of them
};

// Keeps a tab the same in two windows. Only the one where the user did something last tells the other one what is
// open, and that one shows it. Otherwise each of them would also answer what it only does because of the other one.
class SharedTab : public QObject
{
    Q_OBJECT

public:
    SharedTab(Tab *tab, bool leads);

    QVariantMap state();
    void take(const QVariantMap &state); // From another window
    void tellNow(); // What changed, and not only soon
    bool isBeingUsed() const; // The user changed something just now, which is not told yet
    bool isKnown(const Repo *repo) const; // Also in the other window

signals:
    void changed(const QVariantMap &state);

protected:
    bool eventFilter(QObject *object, QEvent *event) override; // What the user does

private:
    Tab *mTab;
    QVariantMap mKnown; // By both
    bool mLeads;
    QTimer mTimer;
    QElapsedTimer mSinceUse;
};

#endif // SHAREDTAB_H
