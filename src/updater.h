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

#ifndef UPDATER_H
#define UPDATER_H

#include "programcopy.h"
#include <QNetworkAccessManager>
#include <QTimer>

// Looks for a newer build in the release of the automatic builds, and gets it when the user wants that. Only the programs that were
// built there know where that is, see UPDATE_REPOSITORY in CMakeLists.txt. Those that are built somewhere else never ask.
//
// The release has a file that says what is in it, which scripts/release.sh writes.
class Updater : public QObject
{
    Q_OBJECT

public:
    explicit Updater(QObject *parent = nullptr);

    static bool isPossible();
    static bool isWanted(); // By the user. It is unless they turned it off.
    void setWanted(bool wanted);

    void start(); // To look for one now and then, when that is possible and wanted
    void check();
    QString state() const { return mState; } // What came of it, for the user
    bool hasNewer() const { return mNewer.time > 0; }
    const Program &newer() const { return mNewer; }
    bool canReplace() const; // Or the user has to get it from page()
    static QString page();
    void replace(); // This program with the newer one, which is used after a restart
    bool isReplacing() const { return mReceiver; }

    // For the tests
    QString address; // Of the files in the release
    Program program = Program::own(); // The one that runs
    QString system; // Whose package it needs

signals:
    void checked(); // See hasNewer() and state()
    void progress(int percent);
    void ended(const QString &error); // Nothing when it was replaced

private:
    QNetworkReply *get(const QString &file);
    void take(const QByteArray &list);

    QNetworkAccessManager mNetwork;
    QTimer mTimer;
    Program mNewer; // Its file is the name in the release
    QByteArray mHash;
    QString mState;
    ProgramReceiver *mReceiver = nullptr;
    bool mIsAsking = false;
};

#endif // UPDATER_H
