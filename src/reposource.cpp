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

#include "reposource.h"
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

using namespace Qt::StringLiterals;

const std::shared_ptr<RepoSource> &RepoSource::local()
{
    static const auto source = std::make_shared<RepoSource>();
    return source;
}

Diff RepoSource::diff(const DiffRequest &request, const CancelFlag &cancel)
{
    return readDiff(request, cancel);
}

QList<Branch> RepoSource::branches(const QString &path, const CancelFlag &)
{
    return listBranches(path);
}

QList<Commit> RepoSource::commits(const QString &path, const QString &since, int most, const QString &folder, const CancelFlag &cancel)
{
    return listCommits(path, since, most, folder, cancel);
}

QList<FileChange> RepoSource::commitFiles(const QString &path, const QString &commit, const QString &folder, const CancelFlag &cancel)
{
    return listCommitFiles(path, commit, folder, cancel);
}

Commit RepoSource::message(const QString &path, const QString &commit, const CancelFlag &cancel)
{
    return readMessage(path, commit, cancel);
}

Log RepoSource::log(const QString &path, const LogRequest &request, const QByteArray &known, const CancelFlag &cancel)
{
    return readLog(path, request, known, cancel);
}

QStringList RepoSource::files(const QString &path, bool untracked, bool &ok, const CancelFlag &cancel)
{
    return listFiles(path, cancel, untracked, &ok);
}

QStringList RepoSource::ignoredFiles(const QString &path, const CancelFlag &cancel)
{
    return listIgnored(path, cancel);
}

QList<CommitInfo> RepoSource::subjects(const QString &path, const CancelFlag &cancel)
{
    return listSubjects(path, cancel);
}

QList<SearchHit> RepoSource::lines(const QString &path, const SearchQuery &query, bool allowMistake, const CancelFlag &cancel)
{
    return searchLines(path, query, allowMistake, cancel);
}

FoundRepos RepoSource::find(const QStringList &folders, bool withWorktrees, const CancelFlag &)
{
    FoundRepos found;
    for (const QString &folder : folders) {
        const QString path = findRepository(folder);
        if (!path.isEmpty()) {
            found.repos.append(path);
            const QList<Worktree> worktrees = withWorktrees ? listWorktrees(path) : QList<Worktree>();
            for (const Worktree &worktree : worktrees) {
                found.worktrees.append({worktree.path, worktree.branch, lastCommitTime(worktree.path)});
            }
            continue;
        }
        // Maybe it is the folder that all of them are in
        found.without.append(folder);
        QDirIterator it(folder, QDir::Dirs | QDir::NoDotAndDotDot);
        while (it.hasNext()) {
            const QString inside = it.next();
            if (QFileInfo::exists(inside + "/.git"_L1)) {
                found.inside.append({QDir::cleanPath(inside), QString(), lastCommitTime(inside)});
            }
        }
    }
    return found;
}

FolderNow RepoSource::folder(const QString &path, bool withFiles, const CancelFlag &)
{
    const QString home = QDir::homePath();
    const QDir folder(path.isEmpty() || path == "~"_L1 ? home : path.startsWith("~/"_L1) ? home + path.sliced(1) : path);
    if (!folder.isAbsolute() || !folder.exists()) {
        return {};
    }
    FolderNow now{QDir::cleanPath(folder.path()), {}};
    const QStringList folders = folder.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);
    for (const QString &name : folders) {
        now.entries.append({name, QFileInfo::exists(folder.filePath(name) + "/.git"_L1) ? FolderNow::Repository : FolderNow::Folder});
    }
    const QStringList files = withFiles ? folder.entryList({u"*.md"_s, u"*.markdown"_s, u"*.vesc_desk"_s}, QDir::Files, QDir::Name | QDir::IgnoreCase | QDir::LocaleAware) : QStringList();
    for (const QString &name : files) {
        now.entries.append({name, FolderNow::File});
    }
    return now;
}

FileNow RepoSource::picture(const QString &path, const QDateTime &known, const CancelFlag &)
{
    constexpr qint64 largest = 50 * 1024 * 1024;
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || info.size() > largest || (info.lastModified() != known && !file.open(QIODevice::ReadOnly))) {
        return {};
    }
    return {info.lastModified(), file.isOpen() ? file.readAll() : QByteArray()};
}
