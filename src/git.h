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

#ifndef GIT_H
#define GIT_H

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <atomic>
#include <memory>

// Everything here waits for git, so it is not for the thread of the user interface, apart from findRepository, which is quick.
// Nothing here changes a repository, and no program is started that only the config of the repository asks for.

using CancelFlag = std::shared_ptr<std::atomic_bool>;

struct GitResult {
    bool ok = false;
    bool truncated = false; // There was more output than maxBytes
    QByteArray out;
    QString error;
};

GitResult runGit(const QString &folder, const QStringList &args, const CancelFlag &cancel = {},
                 qint64 maxBytes = 64 << 20);

// For commands that compare the files in the folder, which git first sends through the filters that are set for them
GitResult runGitOnFiles(const QString &folder, const QStringList &args, const CancelFlag &cancel = {}, qint64 maxBytes = 64 << 20);

constexpr qint64 maxCountSize = 2 << 20; // The lines of new files that are larger are not counted

struct FileChange {
    QString path; // Relative to the repository
    QString oldPath; // When it was renamed
    char status = 'M'; // A, D, M, R, T, U for a conflict and ? when git does not track it
    bool binary = false;
    int added = -1; // -1 when it is not known
    int removed = -1;
    qint64 changed = 0; // Milliseconds since 1970, 0 when it is not known
    qint64 size = 0;

    bool operator==(const FileChange &) const = default;
};

// What the files are compared with, and which ones count
struct Compare {
    bool wholeBranch = true; // With a base, and not only with the last commit
    QString base = {}; // Branch, tag or commit. Empty when it is found automatically.
    bool direct = false; // With the base as it is now, and not with where this branch left it
    bool untracked = true; // Also the files that git does not track
    QString folder = {}; // Only what is in it, relative to the repository. Empty for everything.

    bool operator==(const Compare &) const = default;
};

struct RepoState {
    bool missing = false; // The folder is gone
    QString error;
    QString project; // Name of the repository, also when this is one of its worktrees
    QString branch;
    QString operation; // Such as "merging"
    QString gitDir;
    QString base; // Name of the branch that it is compared with, empty for the last commit
    QString against; // The commit that the files are compared with
    QList<FileChange> files; // What changed last is first
    int fileCount = 0; // Can be more than there are in files
    QList<FileChange> others; // Those outside of the folder that was asked for, which are in none of the above

    static constexpr int maxFiles = 2000;
};

// Reads the state of one repository again and again and remembers what is needed to do that quickly
class StateReader {
public:
    // Returns false when nothing changed since the last time
    bool read(const QString &path, const Compare &compare, RepoState &state, const CancelFlag &cancel = {});

private:
    struct LineCount {
        qint64 changed, size;
        int lines; // -1 for binary files and those that are too large
        bool binary;
    };

    void findBase(const QString &path, const QString &head, const QString &branch, const Compare &compare,
                  const CancelFlag &cancel);
    void countLines(const QString &path, FileChange &file);

    QString mSettings;
    QByteArray mSignature;
    bool mHasPrevious = false;
    QHash<QString, qint64> mRemoved; // When files were seen to be gone
    QHash<QString, LineCount> mLineCounts;
    QString mGitDir;
    QString mProject;
    QByteArray mBaseKey;
    QString mBaseName;
    QString mBaseCommit;
    QString mBaseError;
};

struct Worktree {
    QString path;
    QString branch;
};

QString findRepository(const QString &folder); // Top folder of the repository, empty when there is none
qint64 lastCommitTime(const QString &path); // As in FileChange, and 0 when there is none
QList<Worktree> listWorktrees(const QString &path); // Only those that exist
struct Branch {
    QString name;
    qint64 changed = 0; // When its last commit was made, as in FileChange
};
QList<Branch> listBranches(const QString &path); // The most recent ones first

struct Commit {
    QString hash; // Short
    QString subject;
    QString body = {}; // The rest of the message
    QString author = {};
    qint64 time = 0; // As in FileChange
    QList<FileChange> files = {}; // Compared with the commit before it

    bool operator==(const Commit &) const = default;
};
// Those since another commit, or just the latest ones without it. The newest is first. With a folder only those that
// change something in it, with only those files.
QList<Commit> listCommits(const QString &path, const QString &since, int most, const QString &folder = {}, const CancelFlag &cancel = {});
QList<FileChange> listCommitFiles(const QString &path, const QString &commit, const QString &folder = {}, const CancelFlag &cancel = {});
Commit readMessage(const QString &path, const QString &commit, const CancelFlag &cancel = {}); // With the whole hash, and without files

// The history of a repository, or of a file or folder in it
struct LogRequest {
    enum Branches : quint8 { CheckedOut, All, One };
    Branches branches = CheckedOut;
    QString branch = {}; // When it is one of them
    QString only = {}; // A file or a folder. The names that a file had before are followed.
    bool isFile = false;

    bool operator==(const LogRequest &) const = default;
};

struct Log {
    struct Entry {
        QString hash; // Short, as those of the parents
        QString subject;
        QString author;
        qint64 time = 0; // As in FileChange
        QStringList parents = {};
        QStringList branches = {}; // That end here
        QStringList remotes = {}; // The same, for those of a remote
        QStringList tags = {};
        QList<FileChange> files = {}; // Only in the log of a file, which can have another name there

        bool operator==(const Entry &) const = default;
    };
    QByteArray key; // Another one when a branch, a tag or what is checked out changed
    bool isSame = false; // As the one that is known, so there is nothing else in this
    bool isAll = true; // Or else the oldest ones are left out
    QString error;
    QList<Entry> entries; // The newest is first

    static constexpr int most = 20000;
};
Log readLog(const QString &path, const LogRequest &request, const QByteArray &known = {}, const CancelFlag &cancel = {}, int most = Log::most);

// All of them that git does not ignore, or only those that it tracks. ok is false when git could not do it.
QStringList listFiles(const QString &path, const CancelFlag &cancel = {}, bool untracked = true, bool *ok = nullptr);
QStringList listIgnored(const QString &path, const CancelFlag &cancel = {}); // Those that it ignores, but not repositories in it

// All folders that can have files that matter. Not those that git ignores and not other repositories inside this one.
// complete is false when there are too many.
QStringList listFolders(const QString &path, bool &complete, const CancelFlag &cancel = {});

#endif // GIT_H
