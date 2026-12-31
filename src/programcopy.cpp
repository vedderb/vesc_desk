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
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QSet>
#include <QSysInfo>
#include <cstdio>

using namespace Qt::StringLiterals;

constexpr qint64 partSize = 64 * 1024;
constexpr qint64 mostOnTheWay = 4 * partSize;
constexpr qint64 largestProgram = 500 << 20;
constexpr int startMs = 20000;
constexpr int silentMs = 30000;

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
    const qint64 before = other.now().time;
    return !system.isEmpty() && system == other.system && other.canBeReplaced && before > 0 && time > before;
}

namespace {
struct Replaced {
    Program program;
    QDateTime changed;
};
} // namespace
static QHash<QString, Replaced> replaced; // By the file. Something else can have changed it after that.
static QSet<QString> written; // The files that something arrives in now

Program Program::now() const
{
    const Replaced last = replaced.value(file);
    const QFileInfo info(file);
    Program program = *this;
    if (!file.isEmpty() && last.program.time > time && info.size() == last.program.size && info.lastModified() == last.changed) {
        program.version = last.program.version;
        program.time = last.program.time;
        program.size = last.program.size;
    }
    return program;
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

ProgramReceiver::ProgramReceiver(QIODevice *from, const Program &older, const Program &newer, const QByteArray &hash)
    : QObject(from), mFrom(from), mOlder(older), mNewer(newer), mFile(older.file + u".new"_s), mLeft(newer.size), mWanted(hash), mHash(QCryptographicHash::Sha256)
{
    mSilence.setSingleShot(true);
    mSilence.setInterval(silentMs);
    connect(&mSilence, &QTimer::timeout, this, [this]() { end(tr("Nothing arrives any more.")); });
    connect(from, &QIODevice::readyRead, this, &ProgramReceiver::read);
    QTimer::singleShot(0, this, &ProgramReceiver::read);
}

ProgramReceiver::~ProgramReceiver()
{
    release(); // The connection was lost
}

// The file of another one stays
void ProgramReceiver::release()
{
    if (mFile.isOpen() || mIsTesting) {
        mFile.remove();
        written.remove(mFile.fileName());
        mIsTesting = false;
    }
}

void ProgramReceiver::read()
{
    if (mIsEnded || mLeft == 0) {
        return;
    } else if (mNewer.size <= 0 || mNewer.size > largestProgram || mWanted.isEmpty()) {
        end(tr("It has no size that makes sense."));
        return;
    } else if (!mFile.isOpen()) {
        if (written.contains(mFile.fileName())) {
            end(tr("Another one is being copied there already. Try again when that is done."));
            return;
        }
        mFile.remove(); // From another time
        if (!mFile.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) {
            end(tr("%1 can not be written: %2").arg(mFile.fileName(), mFile.errorString()));
            return;
        }
        written.insert(mFile.fileName());
    }
    mSilence.start();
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
    emit progress(int((mNewer.size - mLeft) * 100 / mNewer.size));
    if (mLeft == 0) {
        test();
    }
}

// As before a restart: it must not replace one that works when it does not start here, such as on an older system
void ProgramReceiver::test()
{
    mSilence.stop();
    if (!mFile.flush() || mHash.result() != mWanted) {
        end(tr("What arrived is not the same as what was sent."));
        return;
    }
    mFile.setPermissions(QFileInfo(mOlder.file).permissions() | QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    mIsTesting = true;
    mFile.close();
    auto *process = new QProcess(this);
    connect(process, &QProcess::errorOccurred, this, [this, process]() { end(tr("It does not start here: %1").arg(process->errorString())); });
    connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (mIsEnded) {
            return;
        } else if (status != QProcess::NormalExit || code != 0) {
            end(tr("It does not start here."));
        } else if (!mNewer.canReplace(mOlder)) {
            end(tr("There is a newer one already."));
        } else if (std::rename(QFile::encodeName(mFile.fileName()).constData(), QFile::encodeName(mOlder.file).constData()) != 0) {
            end(tr("%1 can not be replaced.").arg(mOlder.file));
        } else {
            replaced.insert(mOlder.file, {mNewer, QFileInfo(mOlder.file).lastModified()});
            end(QString());
        }
    });
    QTimer::singleShot(startMs, process, &QProcess::kill);
    process->start(mFile.fileName(), {u"--version"_s});
}

void ProgramReceiver::end(const QString &error)
{
    if (!mIsEnded) {
        mIsEnded = true;
        mSilence.stop();
        release();
        emit ended(error);
    }
}
