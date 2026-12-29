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

#ifndef REPOMODEL_H
#define REPOMODEL_H

#include "repo.h"
#include <QAbstractItemModel>
#include <QStyledItemDelegate>
#include <QTreeView>

// The repositories and under each one its changed files
class RepoModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    using QAbstractItemModel::QAbstractItemModel;

    void addRepo(Repo *repo);
    void removeRepo(Repo *repo);
    void moveRepo(int from, int to);
    void updateRepo(Repo *repo); // Takes over its state

    const QList<Repo *> &repos() const { return mRepos; }
    Repo *repo(const QModelIndex &index) const;
    const FileChange *file(const QModelIndex &index) const; // nullptr for a repository
    QModelIndex find(Repo *repo, const QString &path = QString()) const;
    bool isNewest(const FileChange &file) const { return file.changed > 0 && file.changed == mNewest; }

    QModelIndex index(int row, int column, const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    void findNewest();

    QList<Repo *> mRepos;
    QHash<Repo *, QList<FileChange>> mFiles;
    qint64 mNewest = 0; // When the last change of all repositories was
};

// The row of what is selected has its color over the whole width
class RepoTree : public QTreeView
{
    Q_OBJECT

public:
    using QTreeView::QTreeView;

protected:
    void drawRow(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

class RepoDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

QString ageText(qint64 changed); // Such as "4 min"

#endif // REPOMODEL_H
