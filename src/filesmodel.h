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

#ifndef FILESMODEL_H
#define FILESMODEL_H

#include "repo.h"
#include <QAbstractItemModel>
#include <memory>
#include <vector>

// A repository, a folder or a file
struct FileNode {
    QString name;
    bool isFolder = false;
    char status = 0; // As in FileChange, and 0 when the file did not change. '!' when git ignores it, also for a folder.
    int added = 0; // In a folder those of all files in it
    int removed = 0;

    Repo *repo = nullptr; // Only at the top
    FileNode *parent = nullptr;
    int row = 0;
    std::vector<std::unique_ptr<FileNode>> children; // Folders first, and then by name
};

// Makes the folders for a list of files. Those that were removed are left out. With a folder only what is in it.
std::shared_ptr<FileNode> makeFileTree(const QStringList &paths, const QList<FileChange> &changes, const QString &folder = {},
                                       const QStringList &ignored = {});

// All files of the repositories in their folders, also those that did not change
class FilesModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    explicit FilesModel(QObject *parent = nullptr) : QAbstractItemModel(parent) {}

    void setRepos(const QList<Repo *> &repos);
    void setFiles(Repo *repo, FileNode &files); // Takes them out of it

    Repo *repo(const QModelIndex &index) const;
    QString path(const QModelIndex &index) const; // In the repository, so it is empty for the repository
    const FileNode *node(const QModelIndex &index) const { return static_cast<const FileNode *>(index.internalPointer()); }
    QModelIndex find(const Repo *repo, const QString &path = {}) const; // A file or a folder

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;

private:
    QModelIndex indexOf(FileNode *node) const { return node == &mTop ? QModelIndex() : createIndex(node->row, 0, node); }
    void merge(FileNode *node, FileNode &wanted);

    FileNode mTop; // The repositories are in it
};

#endif // FILESMODEL_H
