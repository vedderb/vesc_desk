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

#include "repo.h"
#include <QFileInfo>
#include <QCoreApplication>
#include <QPointer>

using namespace Qt::StringLiterals;

namespace {
constexpr int waitMs = 150; // Collects many changes into one update
constexpr int maxWaitMs = 2000;
constexpr int slowCheckMs = 60000;
constexpr int slowCheckUnwatchedMs = 3000;
}

Repo::Repo(const QString &path, const Compare &compare, QThreadPool *pool, QObject *parent, const std::shared_ptr<RepoSource> &source)
    : QObject(parent), mPath(path), mCompare(compare), mPool(pool), mSource(source),
      mCancel(std::make_shared<std::atomic_bool>(false)), mReader(std::make_shared<StateReader>()), mWaitMs(waitMs)
{
    mTimer.setSingleShot(true);
    connect(&mTimer, &QTimer::timeout, this, &Repo::start);
    mSlowTimer.setSingleShot(true);
    mSlowTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&mSlowTimer, &QTimer::timeout, this, &Repo::refresh);
    connect(&mWatcher, &FolderWatcher::changed, this, &Repo::filesChanged);
    start();
}

Repo::~Repo()
{
    *mCancel = true;
}

bool Repo::hasFile(const QString &path) const
{
    const FileChange *change = file(path);
    return isLocal() ? QFileInfo::exists(mPath + u'/' + path) : !change || change->status != 'D';
}

const FileChange *Repo::file(const QString &path) const
{
    for (const QList<FileChange> *list : {&mState.files, &mState.others}) {
        for (const FileChange &file : *list) {
            if (file.path == path) {
                return &file;
            }
        }
    }
    return nullptr;
}

QString Repo::place() const
{
    QString text = name();
    if (!mState.project.isEmpty() && mState.project != name()) {
        text += u" · worktree of "_s + mState.project;
    }
    if (!mState.branch.isEmpty()) {
        text += (mState.branch.startsWith("detached"_L1) ? u" · "_s : u" · branch "_s) + mState.branch;
    }
    if (!mState.operation.isEmpty()) {
        text += u" · "_s + mState.operation;
    }
    return text;
}

QString Repo::comparedWith() const
{
    const QString base = !mCompare.wholeBranch ? QString() : !mCompare.base.isEmpty() ? mCompare.base : mState.base;
    return base.isEmpty() ? u"vs last commit"_s : (mCompare.direct ? u"vs "_s : u"since "_s) + base;
}

QColor Repo::color() const
{
    static const QColor colors[] = {{0x3d, 0x8b, 0xe8}, {0xe8, 0x8a, 0x1a}, {0x2f, 0xa8, 0x5c}, {0xb0, 0x5f, 0xd8},
                                    {0xd9, 0x4f, 0x7e}, {0x1f, 0xa8, 0xb0}, {0xb8, 0x96, 0x10}, {0x8a, 0x76, 0x62}};
    return colors[mColorIndex % 8];
}

void Repo::setCompare(const Compare &compare)
{
    if (compare != mCompare) {
        mCompare = compare;
        mIsFirstRead = true;
        mFirstReadAgain = mBusy; // The one that is running still has the old choice
        refresh();
        if (mTaken && mTaken->first == compare) { // It came before the choice did
            take(compare, RepoState(mTaken->second));
        }
    }
}

void Repo::take(const Compare &compare, const RepoState &state)
{
    if (compare == mCompare) {
        mTaken.reset();
        takeState(state);
        mIsFirstRead = false;
    } else {
        mTaken = {compare, state}; // Something else was chosen here or there, and the other one does not know it yet
    }
}

void Repo::refresh()
{
    mTimer.stop();
    start();
}

void Repo::setPaused(bool paused)
{
    if (paused != mPaused) {
        mPaused = paused;
        if (!paused) {
            refresh();
        } else {
            mSlowTimer.stop();
        }
    }
}

void Repo::filesChanged(bool folders)
{
    mFoldersChanged = mFoldersChanged || folders;
    schedule();
}

void Repo::schedule()
{
    if (mBusy) {
        mAgain = true;
    } else if (!mTimer.isActive()) {
        // Do not use more than about a tenth of the time, however slow the repository is
        int next = std::max(mWaitMs, 10 * mBusyMs - int(mSinceStart.elapsed()));
        mTimer.start(next);
    }
}

// Runs work on another thread and done with its result on this one, unless this is gone by then
template <typename Work, typename Done> void Repo::runJob(Work work, Done done)
{
    mPool->start([work, done, self = QPointer<Repo>(this)]() {
        auto result = work();
        QMetaObject::invokeMethod(qApp, [done, self, result]() {
            if (self) {
                done(result);
            }
        }, Qt::QueuedConnection);
    });
}

void Repo::start()
{
    if (mBusy) {
        mAgain = true;
        return;
    }
    if (mPaused || !isLocal()) {
        return; // It is read when it goes on, or on the other computer
    }
    mBusy = true;
    mAgain = false;
    mSlowTimer.stop();
    mSinceStart.start();

    // The folders are watched before the state is read, so that nothing is missed in between
    if (!mFoldersChanged || mWatchedGitDir.isEmpty()) {
        startRead();
        return;
    }
    mFoldersChanged = false;
    struct Folders { QStringList list; bool complete; };
    runJob([path = mPath, cancel = mCancel]() {
        Folders folders;
        folders.list = listFolders(path, folders.complete, cancel);
        return folders;
    }, [this](const Folders &folders) {
        mWatchesAll = mWatcher.setFolders(folders.list, mWatchedGitDir) && folders.complete;
        startRead();
    });
}

void Repo::startRead()
{
    struct Read { bool isNew; RepoState state; };
    runJob([path = mPath, compare = mCompare, reader = mReader, cancel = mCancel]() {
        Read read;
        read.isNew = reader->read(path, compare, read.state, cancel);
        return read;
    }, [this](const Read &read) { readDone(read.isNew, read.state); });
}

void Repo::takeState(const RepoState &state)
{
    QHash<QString, const FileChange *> before;
    qint64 newestBefore = 0;
    for (const FileChange &file : std::as_const(mState.files)) {
        before.insert(file.path, &file);
        newestBefore = std::max(newestBefore, file.changed);
    }
    QSet<QString> changedFiles;
    QString newest; // They are sorted, so it is the first one
    for (const FileChange &file : state.files) {
        const FileChange *old = before.value(file.path);
        if (!old || *old != file) {
            changedFiles.insert(file.path);
            if (newest.isEmpty() && !mIsFirstRead && file.changed > newestBefore) {
                newest = file.path;
            }
        }
    }
    mState = state;
    mHasState = true;
    emit updated(this, changedFiles, newest);
}

void Repo::readDone(bool isNew, const RepoState &state)
{
    mBusy = false;
    mBusyMs = int(mSinceStart.elapsed());

    // Something that git ignores can be written all the time, such as a log. Look less often then.
    mWaitMs = isNew ? waitMs : std::min(2 * mWaitMs, maxWaitMs);

    if (isNew) {
        if (state.gitDir != mWatchedGitDir) { // The first time, or when the folder is back
            mWatchedGitDir = state.gitDir;
            mFoldersChanged = true;
            mAgain = mAgain || !state.gitDir.isEmpty();
        }
        takeState(state);
    }

    mIsFirstRead = mFirstReadAgain;
    mFirstReadAgain = false;

    bool unwatched = !mWatchesAll || mState.gitDir.isEmpty();
    if (!mPaused) {
        mSlowTimer.start(unwatched ? std::max(slowCheckUnwatchedMs, 10 * mBusyMs) : slowCheckMs);
    }
    if (mAgain) {
        if (mFoldersChanged && isNew) {
            start(); // Watch it as soon as possible
        } else {
            schedule();
        }
    }
}
