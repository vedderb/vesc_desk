#ifndef REPO_H
#define REPO_H

#include "folderwatcher.h"
#include "git.h"
#include <QColor>
#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QTimer>

// Keeps the state of one repository up to date
class Repo : public QObject
{
    Q_OBJECT

public:
    Repo(const QString &path, bool wholeBranch, const QString &base, QThreadPool *pool, QObject *parent = nullptr);
    ~Repo() override;

    const QString &path() const { return mPath; }
    QString name() const { return mPath.section(u'/', -1); }
    const RepoState &state() const { return mState; }
    bool hasState() const { return mHasState; }
    const FileChange *file(const QString &path) const;
    QString place() const; // Which repository, worktree and branch this is, in words

    // Each one has a color, so that files from different worktrees can be told apart everywhere
    int colorIndex() const { return mColorIndex; }
    void setColorIndex(int index) { mColorIndex = index; }
    QColor color() const;

    bool wholeBranch() const { return mWholeBranch; }
    QString wantedBase() const { return mWantedBase; } // Empty when it is found automatically
    void setCompare(bool wholeBranch, const QString &wantedBase);

    void refresh(); // Now, or when the one that is running is done
    void setPaused(bool paused);
    int watchedFolders() const { return mWatcher.count(); }
    bool watchesAll() const { return mWatchesAll; }

signals:
    // changedFiles are those that are new or different since the last time, and newest is the one of them that was
    // just written, if any
    void updated(Repo *repo, const QSet<QString> &changedFiles, const QString &newest);

private:
    void filesChanged(bool folders);
    void schedule();
    void start();
    void startRead();
    void readDone(bool isNew, const RepoState &state);

    template <typename Work, typename Done> void runJob(Work work, Done done);

    QString mPath;
    bool mWholeBranch;
    QString mWantedBase;
    QThreadPool *mPool;
    CancelFlag mCancel;
    std::shared_ptr<StateReader> mReader; // Used by one job at a time

    int mColorIndex = 0;
    RepoState mState;
    bool mHasState = false;
    bool mIsFirstRead = true; // After a new setting, when nothing was just written
    bool mFirstReadAgain = false;
    FolderWatcher mWatcher;
    bool mWatchesAll = true;
    bool mFoldersChanged = true;
    QString mWatchedGitDir;

    QTimer mTimer; // To the next read after something was written
    QTimer mSlowTimer; // For what the watcher does not notice
    QElapsedTimer mSinceStart;
    int mBusyMs = 0; // How long the last read took
    int mWaitMs;
    bool mBusy = false;
    bool mAgain = false;
    bool mPaused = false;
};

#endif // REPO_H
