#include "repo.h"
#include <QCoreApplication>
#include <QPointer>

namespace {
constexpr int waitMs = 150; // Collects many changes into one update
constexpr int maxWaitMs = 2000;
constexpr int slowCheckMs = 60000;
constexpr int slowCheckUnwatchedMs = 3000;
}

Repo::Repo(const QString &path, bool wholeBranch, const QString &base, QThreadPool *pool, QObject *parent)
    : QObject(parent), mPath(path), mWholeBranch(wholeBranch), mWantedBase(base), mPool(pool),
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

const FileChange *Repo::file(const QString &path) const
{
    for (const FileChange &file : mState.files) {
        if (file.path == path) {
            return &file;
        }
    }
    return nullptr;
}

void Repo::setCompare(bool wholeBranch, const QString &wantedBase)
{
    if (wholeBranch != mWholeBranch || wantedBase != mWantedBase) {
        mWholeBranch = wholeBranch;
        mWantedBase = wantedBase;
        mIsFirstRead = true;
        mFirstReadAgain = mBusy; // The one that is running still has the old choice
        refresh();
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
    if (mPaused) {
        return; // It is read when it goes on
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
    runJob([path = mPath, wholeBranch = mWholeBranch, base = mWantedBase, reader = mReader, cancel = mCancel]() {
        Read read;
        read.isNew = reader->read(path, wholeBranch, base, read.state, cancel);
        return read;
    }, [this](const Read &read) { readDone(read.isNew, read.state); });
}

void Repo::readDone(bool isNew, const RepoState &state)
{
    mBusy = false;
    mBusyMs = int(mSinceStart.elapsed());

    // Something that git ignores can be written all the time, such as a log. Look less often then.
    mWaitMs = isNew ? waitMs : std::min(2 * mWaitMs, maxWaitMs);

    if (isNew) {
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
        if (state.gitDir != mWatchedGitDir) { // The first time, or when the folder is back
            mWatchedGitDir = state.gitDir;
            mFoldersChanged = true;
            mAgain = mAgain || !state.gitDir.isEmpty();
        }
        mState = state;
        mHasState = true;
        emit updated(this, changedFiles, newest);
    }

    mIsFirstRead = mFirstReadAgain;
    mFirstReadAgain = false;

    bool unwatched = !mWatchesAll || mState.gitDir.isEmpty();
    if (!mPaused) {
        mSlowTimer.start(unwatched ? slowCheckUnwatchedMs : slowCheckMs);
    }
    if (mAgain) {
        if (mFoldersChanged && isNew) {
            start(); // Watch it as soon as possible
        } else {
            schedule();
        }
    }
}
