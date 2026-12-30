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

QStringList RepoSource::files(const QString &path, bool untracked, bool &ok, const CancelFlag &cancel)
{
    return listFiles(path, cancel, untracked, &ok);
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
                found.worktrees.append({worktree.path, worktree.branch});
            }
            continue;
        }
        // Maybe it is the folder that all of them are in
        found.without.append(folder);
        QDirIterator it(folder, QDir::Dirs | QDir::NoDotAndDotDot);
        while (it.hasNext()) {
            const QString inside = it.next();
            if (QFileInfo::exists(inside + "/.git"_L1)) {
                found.inside.append({QDir::cleanPath(inside), QString()});
            }
        }
    }
    return found;
}
