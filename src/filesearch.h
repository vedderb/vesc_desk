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

#ifndef FILESEARCH_H
#define FILESEARCH_H

#include "repo.h"
#include <QDialog>
#include <QPointer>
#include <QThreadPool>

class QLabel;
class QLineEdit;
class QListWidget;

// Finds a repository or a file in any of them by a part of its name
class FileSearch : public QDialog
{
    Q_OBJECT

public:
    explicit FileSearch(const QList<Repo *> &repos, QWidget *parent = nullptr);

signals:
    void chosen(Repo *repo, const QString &path, int line, bool keep); // Without a path the repository

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    struct Entry {
        QPointer<Repo> repo;
        QString path; // Empty for the repository
        qint64 changed; // 0 when it has no changes
    };

    void search();
    void choose(bool keep);

    QList<Entry> mEntries;
    QLineEdit *mText;
    QListWidget *mList;
    QThreadPool mPool;
};

// How well a name fits to the words that were typed, or -1 when it does not. Lower is better.
int matchScore(const QString &path, const QStringList &words);

#endif // FILESEARCH_H
