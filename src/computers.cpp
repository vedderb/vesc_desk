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

#include "computers.h"
#include "config.h"
#include "remotelink.h"
#include "shell.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSettings>
#include <csignal>
#include <cstring>

using namespace Qt::StringLiterals;

namespace {
constexpr int askMs = 60000; // Each time is a line in the log of the SSH server there
constexpr int longestMs = 12000;
constexpr qsizetype most = 10;

void end(const QProcess *ssh) // And what it started
{
    if (ssh->processId() > 0) {
        kill(-pid_t(ssh->processId()), SIGKILL);
    }
}
}

QStringList sshCommand(const QString &address, const QStringList &options)
{
    // SSH wants the port apart, and no brackets
    static const QRegularExpression withPort(u"^([^:]+@)?(?:\\[([^\\]]+)\\]|([^:]+))(?::(\\d+))?$"_s);
    const QRegularExpressionMatch match = withPort.match(address);
    const QString computer = match.hasMatch() ? match.captured(1) + match.captured(2) + match.captured(3) : address;
    QStringList command{u"ssh"_s, u"-T"_s, u"-a"_s, u"-x"_s};
    for (const QString &option : options + QStringList{u"ClearAllForwardings=yes"_s, u"ConnectTimeout=10"_s, u"ServerAliveInterval=3"_s, u"ServerAliveCountMax=2"_s,
                                  u"EscapeChar=none"_s}) {
        command << u"-o"_s << option;
    }
    if (!match.captured(4).isEmpty()) {
        command << u"-p"_s << match.captured(4);
    }
    return command << u"--"_s << computer << u"exec ~/.local/share/vesc_desk/vesc_desk link"_s;
}

Computers::Computers(QObject *parent) : QObject(parent)
{
    mTimer.setInterval(askMs / 10);
    connect(&mTimer, &QTimer::timeout, this, &Computers::askAll);
}

Computers::~Computers()
{
    for (const Asked &one : std::as_const(mAsked)) {
        if (one.ssh) {
            one.ssh->disconnect(this);
            end(one.ssh);
            one.ssh->waitForFinished(1000);
        }
    }
}

QStringList Computers::addresses()
{
    return settings().value("computers"_L1).toStringList();
}

void Computers::add(const QString &address)
{
    QStringList all = addresses();
    all.removeAll(address);
    all.prepend(address);
    settings().setValue("computers"_L1, QStringList(all.first(qMin(most, all.size()))));
    emit changed();
}

void Computers::remove(const QString &address)
{
    QStringList all = addresses();
    all.removeAll(address);
    settings().setValue("computers"_L1, all);
    setHasKey(address, false);
    emit changed();
}

bool Computers::hasKey(const QString &address)
{
    return settings().value("computersWithKey"_L1).toStringList().contains(address);
}

void Computers::setHasKey(const QString &address, bool hasKey)
{
    if (hasKey != Computers::hasKey(address)) {
        QStringList all = settings().value("computersWithKey"_L1).toStringList();
        if (hasKey) {
            all.append(address);
        } else {
            all.removeAll(address);
        }
        settings().setValue("computersWithKey"_L1, all);
    }
}

Computers::State Computers::state(const QString &address) const
{
    return connected && connected().contains(address) ? Open : mAsked.value(address).state;
}

void Computers::setLooking(bool looking)
{
    if (looking && !mTimer.isActive()) {
        mTimer.start();
        askAll();
    } else if (!looking) {
        mTimer.stop();
    }
}

void Computers::askAll()
{
    const QStringList all = addresses();
    const QStringList known = connected ? connected() : QStringList();
    for (const QString &address : all) {
        const Asked &one = mAsked[address];
        if (!known.contains(address) && !one.ssh && (!one.last.isValid() || one.last.elapsed() > askMs)) {
            ask(address);
        }
    }
}

// It does not say which version it has, so VESC Desk there only answers which one it is and ends the connection
void Computers::ask(const QString &address)
{
    QStringList options{u"BatchMode=yes"_s, u"ConnectTimeout=5"_s, u"ControlMaster=no"_s};
    if (!hasKey(address)) {
        options.append(u"PreferredAuthentications=none"_s);
    }
    const QStringList command = sshCommand(address, options);
    auto *ssh = new QProcess(this);
    QProcessEnvironment environment = shellEnvironment();
    environment.insert(u"SSH_ASKPASS_REQUIRE"_s, u"never"_s); // To get to it, SSH can start another one that does not have these options
    ssh->setProcessEnvironment(environment);
    ssh->setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession); // Without a terminal, and all of them end together
    mAsked[address].ssh = ssh;
    mAsked[address].last.start();
    connect(ssh, &QProcess::finished, this, [this, ssh, address](int exitCode) {
        answered(address, ssh->readAllStandardOutput(), ssh->readAllStandardError(), exitCode);
        ssh->deleteLater();
    });
    connect(ssh, &QProcess::errorOccurred, this, [this, ssh, address](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            mAsked[address].ssh = nullptr;
            ssh->deleteLater();
        }
    });
    QTimer::singleShot(longestMs, ssh, [ssh]() { end(ssh); });
    ssh->start(command[0], command.mid(1));
    ssh->write(QJsonDocument(QJsonObject{{u"command"_s, u"link"_s}}).toJson(QJsonDocument::Compact) + '\n');
}

void Computers::answered(const QString &address, const QByteArray &answer, const QByteArray &errors, int exitCode)
{
    constexpr int sshFailed = 255; // Otherwise it is from the command there
    const qsizetype start = answer.indexOf(linkStart);
    const bool needsUser = errors.contains("Permission denied") || errors.contains("Host key verification failed") || errors.contains("Too many authentication failures");
    if (needsUser) {
        setHasKey(address, false);
    }
    Asked &one = mAsked[address];
    one.ssh = nullptr;
    one.state = start >= 0 && QJsonDocument::fromJson(answer.mid(start + qsizetype(strlen(linkStart)))).object().contains("program"_L1) ? Open
                : needsUser || start >= 0 || exitCode != sshFailed ? On : Silent;
    emit changed();
}
