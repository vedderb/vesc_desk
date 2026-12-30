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

#include "programcopy.h"
#include "agentclient.h"
#include "version.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QProcess>
#include <QSysInfo>
#include <QTimer>
#include <cstdio>

using namespace Qt::StringLiterals;

constexpr qint64 partSize = 64 * 1024;
constexpr qint64 mostOnTheWay = 4 * partSize;
constexpr qint64 largestProgram = 500 << 20;
constexpr int startMs = 20000;

Program Program::own()
{
    Program program{QString::fromLatin1(buildVersion()), buildTime(), 0, {}, false, programPath()};
#ifdef Q_OS_LINUX
    if (program.file != QCoreApplication::applicationFilePath()) { // An AppImage, which is all of it in one file
        const QFileInfo info(program.file);
        program.file = info.canonicalFilePath();
        program.size = info.size();
        program.system = u"linux-"_s + QSysInfo::buildCpuArchitecture();
        program.canBeReplaced = QFileInfo(QFileInfo(program.file).path()).isWritable();
    }
#endif
    return program;
}

Program Program::from(const QJsonObject &object)
{
    return {object["version"_L1].toString().simplified().left(100), object["time"_L1].toInteger(), object["size"_L1].toInteger(),
            object["system"_L1].toString(), object["canBeReplaced"_L1].toBool(), {}};
}

QJsonObject Program::toJson() const
{
    return {{u"version"_s, version}, {u"time"_s, time}, {u"size"_s, size}, {u"system"_s, system}, {u"canBeReplaced"_s, canBeReplaced}};
}

bool Program::canReplace(const Program &other) const
{
    return !system.isEmpty() && system == other.system && other.canBeReplaced && other.time > 0 && time > other.time;
}

FileSender::FileSender(QIODevice *to, const QString &file) : QObject(to), mTo(to), mFile(file)
{
    connect(to, &QIODevice::bytesWritten, this, &FileSender::write);
    if (mFile.open(QIODevice::ReadOnly)) {
        QTimer::singleShot(0, this, &FileSender::write);
    }
}

QByteArray FileSender::hashOf(const QString &file)
{
    QFile device(file);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return device.open(QIODevice::ReadOnly) && hash.addData(&device) ? hash.result() : QByteArray();
}

void FileSender::write()
{
    if (mFile.atEnd()) {
        return;
    }
    while (!mFile.atEnd() && mTo->bytesToWrite() < mostOnTheWay) {
        mTo->write(mFile.read(partSize));
    }
    emit progress(int(mFile.pos() * 100 / qMax<qint64>(1, mFile.size())));
}

ProgramReceiver::ProgramReceiver(QIODevice *from, const QString &file, qint64 size, const QByteArray &hash)
    : QObject(from), mFrom(from), mTarget(file), mFile(file + u".new"_s), mSize(size), mLeft(size), mWanted(hash), mHash(QCryptographicHash::Sha256)
{
    connect(from, &QIODevice::readyRead, this, &ProgramReceiver::read);
    QTimer::singleShot(0, this, &ProgramReceiver::read);
}

ProgramReceiver::~ProgramReceiver()
{
    if (!mIsEnded) { // The connection was lost
        mFile.remove();
    }
}

void ProgramReceiver::read()
{
    if (mIsEnded || mLeft == 0) {
        return;
    } else if (mSize <= 0 || mSize > largestProgram || mWanted.isEmpty()) {
        end(tr("It has no size that makes sense."));
        return;
    } else if (!mFile.isOpen()) {
        mFile.remove(); // From another time
        if (!mFile.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) {
            end(tr("%1 can not be written: %2").arg(mFile.fileName(), mFile.errorString()));
            return;
        }
    }
    while (mLeft > 0 && mFrom->bytesAvailable() > 0) {
        const QByteArray part = mFrom->read(qMin(partSize, mLeft));
        if (part.isEmpty()) {
            break;
        } else if (mFile.write(part) != part.size()) {
            end(tr("%1 can not be written: %2").arg(mFile.fileName(), mFile.errorString()));
            return;
        }
        mHash.addData(part);
        mLeft -= part.size();
    }
    emit progress(int((mSize - mLeft) * 100 / mSize));
    if (mLeft == 0) {
        test();
    }
}

// As before a restart: it must not replace one that works when it does not start here, such as on an older system
void ProgramReceiver::test()
{
    if (!mFile.flush() || mHash.result() != mWanted) {
        end(tr("What arrived is not the same as what was sent."));
        return;
    }
    mFile.setPermissions(QFileInfo(mTarget).permissions() | QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    mFile.close();
    auto *process = new QProcess(this);
    connect(process, &QProcess::errorOccurred, this, [this, process]() { end(tr("It does not start here: %1").arg(process->errorString())); });
    connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (status != QProcess::NormalExit || code != 0) {
            end(tr("It does not start here."));
        } else {
            const bool isDone = std::rename(QFile::encodeName(mFile.fileName()).constData(), QFile::encodeName(mTarget).constData()) == 0;
            end(isDone ? QString() : tr("%1 can not be replaced.").arg(mTarget));
        }
    });
    QTimer::singleShot(startMs, process, &QProcess::kill);
    process->start(mFile.fileName(), {u"--version"_s});
}

void ProgramReceiver::end(const QString &error)
{
    if (!std::exchange(mIsEnded, true)) {
        if (!error.isEmpty()) {
            mFile.remove();
        }
        emit ended(error);
    }
}
