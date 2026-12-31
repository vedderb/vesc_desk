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

#ifndef XPRA_H
#define XPRA_H

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QProcessEnvironment>
#include <QTimer>

class QProcess;

// Xpra shows the windows of programs on another computer than the one they run on. Its server is a screen that nobody sees, and
// a viewer shows the windows that are on it. See WindowHost for how the two find each other.

// Whether it is installed, and new enough
class Xpra : public QObject
{
    Q_OBJECT

public:
    static constexpr int oldestVersion = 6;

    explicit Xpra(QObject *parent = nullptr); // Looks until it is

    bool isKnown() const { return mIsReady || !mProblem.isEmpty(); } // It takes a moment at first
    bool isReady() const { return mIsReady; }
    QString problem() const { return mProblem; } // Such as that it is not installed
    static QString installCommand(const QString &release = QString()); // Empty where the user has to look at the page. The release is for tests.
    static QString installPage() { return QStringLiteral("https://github.com/Xpra-org/xpra/wiki/Download"); }

signals:
    void changed();

private:
    void look();
    void set(bool isReady, const QString &problem);

    QPointer<QProcess> mAsking;
    QTimer mTimer;
    QString mTooOld; // The file, and when it was written
    bool mIsReady = false;
    QString mProblem;
};

// The screen. It ends with this, also when this program crashes.
class XpraServer : public QObject
{
    Q_OBJECT

public:
    explicit XpraServer(int dpi = 0, QObject *parent = nullptr); // Starts it. Programs have the size of their text from the dpi.
    ~XpraServer() override;

    bool isReady() const { return mIsReady; }
    QString socket() const { return mFolder + QStringLiteral("/server"); }
    QProcessEnvironment environment() const; // For a program that has its windows there
    bool has(qint64 process) const; // Whether it was started with that
    bool isUsed() const; // By any program
    QStringList titles() const; // Of the windows that are open. It takes a moment.

    // It goes on when this program is replaced by a newer one, as the terminals do
    void keep(bool isShownHere);
    static XpraServer *takeKept(bool *isShownHere, QObject *parent); // nullptr when there is none

signals:
    void ready();
    void ended();

private:
    XpraServer(qint64 process, int display, const QString &folder, QObject *parent);
    void checkEnd(); // Of one that was kept

    QProcess *mProcess = nullptr; // Not for one that was kept
    qint64 mKept = 0; // Its process, 0 when it is not running
    QTimer mTimer;
    int mDisplay = 0;
    QString mFolder;
    bool mIsReady = false;
};

// Shows the windows here
class XpraViewer : public QObject
{
    Q_OBJECT

public:
    // The computer is for the titles, if any. Without a dpi it is that of the screen here.
    XpraViewer(const QString &socket, const QString &computer, int dpi = 0, QObject *parent = nullptr);
    ~XpraViewer() override;

signals:
    void ended(); // By itself

private:
    QProcess *mProcess;
};

#endif // XPRA_H
