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

#ifndef REPO_H
#define REPO_H

#include "folderwatcher.h"
#include "git.h"
#include "reposource.h"
#include <QColor>
#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <optional>

// Keeps the state of one repository up to date. One on another computer is read there, and take() gets what comes from it.
class Repo : public QObject
{
    Q_OBJECT

public:
    Repo(const QString &path, const Compare &compare, QThreadPool *pool, QObject *parent = nullptr,
         const std::shared_ptr<RepoSource> &source = RepoSource::local());
    ~Repo() override;

    const QString &path() const { return mPath; }
    const std::shared_ptr<RepoSource> &source() const { return mSource; } // That reads what is in it
    bool isLocal() const { return mSource->isLocal(); }
    QString name() const { return mPath.section(u'/', -1); }
    const RepoState &state() const { return mState; }
    bool hasState() const { return mHasState; }
    const FileChange *file(const QString &path) const;
    bool hasFile(const QString &path) const; // Now
    bool contains(const QString &path) const { return path == mPath || path.startsWith(mPath + u'/'); } // A file or a folder
    QString place() const; // Which repository, worktree and branch this is, in words
    QString comparedWith() const; // Such as "since main"

    // What it is, from the file with the set of repositories
    const QString &about() const { return mAbout; }
    void setAbout(const QString &about) { mAbout = about; }

    // Each one has a color, so that files from different worktrees can be told apart everywhere
    int colorIndex() const { return mColorIndex; }
    void setColorIndex(int index) { mColorIndex = index; }
    QColor color() const;

    const Compare &compare() const { return mCompare; }
    void setCompare(const Compare &compare);

    void refresh(); // Now, or when the one that is running is done
    void take(const Compare &compare, const RepoState &state);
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
    void takeState(const RepoState &state);

    template <typename Work, typename Done> void runJob(Work work, Done done);

    QString mPath;
    QString mAbout;
    Compare mCompare;
    QThreadPool *mPool;
    std::shared_ptr<RepoSource> mSource;
    std::optional<std::pair<Compare, RepoState>> mTaken; // The last one from there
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
