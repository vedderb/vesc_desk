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

#ifndef REPOSOURCE_H
#define REPOSOURCE_H

#include "diff.h"
#include "fileprogram.h"
#include "search.h"
#include <QDateTime>
#include <memory>

// What is found where the user wants to add repositories
struct FoundRepos {
    struct Repo {
        QString path;
        QString branch; // When it is known
        qint64 changed = 0; // When its last commit was made, as in FileChange
    };
    QStringList repos;
    QStringList without; // Folders that are in no repository
    QList<Repo> worktrees; // Others of those that were found
    QList<Repo> inside; // In the folders that are in none
};

// To choose one on another computer
struct FolderNow {
    enum Kind : quint8 { Folder, Repository, File };
    struct Entry {
        QString name;
        Kind kind;
    };
    QString path; // Empty when it is not there
    QList<Entry> entries; // By name, and files are last
};

struct FileNow {
    QDateTime time; // None when it can not be read
    QByteArray bytes; // Only when it is not as it was at the time that is known
};

// Where the repositories of a tab are: here, or on another computer, see RemoteSource. Everything else waits until it is there,
// so it is not for the thread of the user interface.
class RepoSource
{
public:
    virtual ~RepoSource() = default;
    static const std::shared_ptr<RepoSource> &local();
    virtual bool isLocal() const { return true; } // Or else nothing can be read from the paths
    // That opens the file where it is. This does not wait, and is only for the thread of the user interface.
    virtual const FileProgram &program(const QString &file) { return programFor(file); }

    virtual Diff diff(const DiffRequest &request, const CancelFlag &cancel);
    virtual QList<Branch> branches(const QString &path, const CancelFlag &cancel);
    virtual QList<Commit> commits(const QString &path, const QString &since, int most, const QString &folder, const CancelFlag &cancel);
    virtual QList<FileChange> commitFiles(const QString &path, const QString &commit, const QString &folder, const CancelFlag &cancel);
    virtual Commit message(const QString &path, const QString &commit, const CancelFlag &cancel); // See readMessage
    virtual Log log(const QString &path, const LogRequest &request, const QByteArray &known, const CancelFlag &cancel);
    virtual QStringList files(const QString &path, bool untracked, bool &ok, const CancelFlag &cancel);
    virtual QStringList ignoredFiles(const QString &path, const CancelFlag &cancel);
    virtual QList<CommitInfo> subjects(const QString &path, const CancelFlag &cancel);
    virtual QList<SearchHit> lines(const QString &path, const SearchQuery &query, bool allowMistake, const CancelFlag &cancel);
    virtual FoundRepos find(const QStringList &folders, bool withWorktrees, const CancelFlag &cancel);
    // The home folder without a path. The files are Markdown and saved tabs.
    virtual FolderNow folder(const QString &path, bool withFiles, const CancelFlag &cancel);
    virtual FileNow picture(const QString &path, const QDateTime &known, const CancelFlag &cancel); // Of a page
};

#endif // REPOSOURCE_H
