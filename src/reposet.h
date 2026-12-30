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

#ifndef REPOSET_H
#define REPOSET_H

#include "git.h"
#include <QList>
#include <QString>

// Repositories that belong together, described in a Markdown file. Each list item that starts with a link to a folder is
// one of them, and the text after it says what it is. The rest of the file is for those who read it.
//
//     # Our project
//     - [firmware](../firmware): What runs on the board
struct RepoSet {
    struct Entry {
        QString path; // Absolute
        QString about;
    };
    QString title;
    QList<Entry> repos;
};

bool isMarkdown(const QString &file); // By its name
// Windows connects to the computer in it as soon as anything asks for such a file, so those from pages are left alone
bool isNetworkPath(const QString &path);
RepoSet readRepoSet(const QString &file);

// Adds the repositories that are not in the file yet, and makes it when it is not there. The rest of it stays as it is.
bool addToRepoSet(const QString &file, const QList<RepoSet::Entry> &repos, QString *error);

struct RepoSetFile {
    QString path; // To open
    QString where; // For the user: also the file, or the first repository when only folders were opened
    QString title;
    int repos = 0;
    qint64 changed = 0;
};
// What was opened before and the sets around the folder: some levels down, and beside it in the folders above.
// The one that changed last is first. Reads many files, so not for the thread of the user interface.
QList<RepoSetFile> findRepoSets(const QString &folder, const CancelFlag &cancel);

#endif // REPOSET_H
