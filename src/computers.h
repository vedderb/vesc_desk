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

#ifndef COMPUTERS_H
#define COMPUTERS_H

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <functional>

class QProcess;

// How SSH opens RepoWatch on another computer. With its own settings, so that names, keys and ports from ~/.ssh/config work.
QStringList sshCommand(const QString &address, const QStringList &options);

// The computers that were used before, and which of them answer while Home is open. Only SSH is asked. It logs in with a key where that
// worked before without any question, and sees if RepoWatch is open there. At the others it does not log in, so it is only known that
// they are on. Nothing is ever asked for that.
class Computers : public QObject
{
    Q_OBJECT

public:
    enum State { Unknown, Silent, On, Open };

    explicit Computers(QObject *parent = nullptr);
    ~Computers() override;

    static QStringList addresses(); // The one that was used last is first
    void add(const QString &address);
    void remove(const QString &address);
    static void setHasKey(const QString &address, bool hasKey);
    static bool hasKey(const QString &address);

    void setLooking(bool looking);
    State state(const QString &address) const;
    std::function<QStringList()> connected; // To these there is a connection already, so they are not asked

signals:
    void changed();

private:
    struct Asked {
        State state = Unknown;
        QElapsedTimer last;
        QProcess *ssh = nullptr; // While it is asked
    };

    void askAll();
    void ask(const QString &address);
    void answered(const QString &address, const QByteArray &answer, const QByteArray &errors, int exitCode);

    QTimer mTimer;
    QHash<QString, Asked> mAsked;
};

#endif // COMPUTERS_H
