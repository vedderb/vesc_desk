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

#include "updater.h"
#include "config.h"
#include <QJsonDocument>
#include <QLocale>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSysInfo>
#include <QTime>

using namespace Qt::StringLiterals;

#ifndef UPDATE_REPOSITORY
#define UPDATE_REPOSITORY "" // Such as vedderb/vesc_desk
#endif

constexpr int startMs = 10 * 1000; // Not while everything is opened
constexpr int againMs = 24 * 60 * 60 * 1000;
constexpr int longestMs = 30 * 1000; // Without anything that arrives
constexpr qint64 largestList = 64 * 1024;

static QString repositoryPage()
{
    return u"https://github.com/"_s + QStringLiteral(UPDATE_REPOSITORY);
}

Updater::Updater(QObject *parent) : QObject(parent), address(repositoryPage() + u"/releases/download/latest/"_s)
{
#ifdef Q_OS_WIN
    system = u"windows"_s;
#elif defined(Q_OS_MACOS)
    system = u"macos"_s;
#else
    system = u"linux-"_s + QSysInfo::buildCpuArchitecture();
#endif
    mNetwork.setTransferTimeout(longestMs);
    mTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&mTimer, &QTimer::timeout, this, [this]() {
        mTimer.start(againMs);
        check();
    });
}

void Updater::start()
{
    if (isPossible() && isWanted()) {
        mTimer.start(startMs);
    }
}

bool Updater::isPossible()
{
    return !QStringLiteral(UPDATE_REPOSITORY).isEmpty();
}

bool Updater::isWanted()
{
    return settings().value("updates"_L1, true).toBool();
}

void Updater::setWanted(bool wanted)
{
    settings().setValue("updates"_L1, wanted);
    if (wanted) {
        mTimer.start(0);
    } else {
        mTimer.stop();
    }
}

QString Updater::page()
{
    return repositoryPage() + u"/releases/latest"_s;
}

bool Updater::canReplace() const
{
    return program.canBeReplaced && !program.system.isEmpty();
}

QNetworkReply *Updater::get(const QString &file)
{
    QNetworkRequest request(QUrl(address + file));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(PROGRAM_NAME)); // And nothing about this computer
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    QNetworkReply *reply = mNetwork.get(request);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    return reply;
}

void Updater::check()
{
    if (mIsAsking || mReceiver) {
        return;
    }
    mIsAsking = true;
    QNetworkReply *reply = get(u"release.json"_s);
    connect(reply, &QNetworkReply::downloadProgress, this, [reply](qint64 received, qint64) {
        if (received > largestList) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        mIsAsking = false;
        const QString time = QLocale().toString(QTime::currentTime(), QLocale::ShortFormat);
        if (reply->error() == QNetworkReply::NoError) {
            take(reply->readAll());
            mState = hasNewer() ? tr("There is a newer one") : tr("This was the newest one at %1").arg(time);
        } else { // Being offline is nothing to interrupt the user for. It is asked again later.
            mState = tr("That did not work at %1: %2").arg(time, reply->errorString());
        }
        emit checked();
    });
}

void Updater::take(const QByteArray &list)
{
    static const QRegularExpression fileName(u"^\\w[\\w.-]{0,99}$"_s);
    const QJsonObject release = QJsonDocument::fromJson(list).object();
    const QJsonObject file = release["files"_L1][system].toObject();
    const qint64 time = program.now().time; // It can have been replaced already
    Program newer = Program::from(release);
    newer.system = program.system;
    newer.size = file["size"_L1].toInteger();
    newer.file = file["name"_L1].toString();
    const QByteArray hash = QByteArray::fromHex(file["sha256"_L1].toString().toLatin1());
    // One without a time was not built from git
    if (time <= 0 || newer.time <= qMax(time, mNewer.time) || newer.size <= 0 || !fileName.match(newer.file).hasMatch() || hash.isEmpty()) {
        return;
    }
    mNewer = newer;
    mHash = hash;
}

void Updater::replace()
{
    if (!hasNewer() || !canReplace() || mReceiver) {
        return;
    }
    QNetworkReply *reply = get(mNewer.file);
    mReceiver = new ProgramReceiver(reply, program, mNewer, mHash); // It is a part of the reply
    ProgramReceiver *receiver = mReceiver;
    connect(receiver, &ProgramReceiver::progress, this, &Updater::progress);
    const auto end = [this, reply](const QString &error) {
        if (!mReceiver) {
            return; // It was told already
        }
        mReceiver = nullptr;
        mNewer = {}; // It is looked for again, as another one can have taken its place
        reply->abort();
        reply->deleteLater();
        emit ended(error);
    };
    connect(receiver, &ProgramReceiver::ended, this, end);
    // The program is tested when all of it is there, so the reply has to stay until that is done
    disconnect(reply, &QNetworkReply::finished, reply, nullptr);
    connect(reply, &QNetworkReply::finished, this, [this, reply, end]() {
        if (reply->error() != QNetworkReply::NoError) {
            end(reply->errorString());
        } else if (mReceiver && !mReceiver->hasAll()) {
            end(tr("It ended too early."));
        }
    });
}
