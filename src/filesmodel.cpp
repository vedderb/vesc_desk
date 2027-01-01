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

#include "filesmodel.h"
#include "dialogs.h"
#include "repomodel.h"
#include <QHash>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

bool isBefore(const FileNode &a, const FileNode &b)
{
    if (a.isFolder != b.isFolder) {
        return a.isFolder;
    }
    const int names = a.name.compare(b.name, Qt::CaseInsensitive);
    return names != 0 ? names < 0 : a.name < b.name;
}

void setRows(FileNode *node, size_t from)
{
    for (size_t i = from; i < node->children.size(); i++) {
        node->children[i]->row = int(i);
        node->children[i]->parent = node;
    }
}

void sortAll(FileNode *node)
{
    std::sort(node->children.begin(), node->children.end(), [](const auto &a, const auto &b) { return isBefore(*a, *b); });
    setRows(node, 0);
    for (const auto &child : node->children) {
        sortAll(child.get());
    }
}

FileNode *addNode(FileNode *parent, const QString &name, bool isFolder)
{
    parent->children.push_back(std::make_unique<FileNode>());
    FileNode *node = parent->children.back().get();
    node->name = name;
    node->isFolder = isFolder;
    node->parent = parent;
    return node;
}

// Makes it and those above it when they are not there yet
FileNode *folderNode(const QString &path, QHash<QString, FileNode *> &folders, char status = 0)
{
    FileNode *node = folders.value(path);
    if (!node) {
        const qsizetype slash = path.lastIndexOf(u'/');
        node = addNode(folderNode(path.left(qMax(slash, 0)), folders, status), path.sliced(slash + 1), true);
        node->status = status;
        folders.insert(path, node);
    }
    return node;
}

} // namespace

std::shared_ptr<FileNode> makeFileTree(const QStringList &paths, const QList<FileChange> &changes, const QString &folder,
                                       const QStringList &ignored)
{
    QHash<QString, const FileChange *> changed;
    for (const FileChange &file : changes) {
        changed.insert(file.path, &file);
    }
    auto top = std::make_shared<FileNode>();
    QHash<QString, FileNode *> folders{{QString(), top.get()}};
    const auto isLeftOut = [&folder](const QString &path) { return !folder.isEmpty() && !path.startsWith(folder + u'/'); };
    for (const QString &path : paths) {
        const FileChange *change = changed.value(path);
        if ((change && change->status == 'D') || isLeftOut(path)) {
            continue;
        }
        const qsizetype slash = path.lastIndexOf(u'/');
        FileNode *node = addNode(folderNode(path.left(qMax(slash, 0)), folders), path.sliced(slash + 1), false);
        if (change) {
            node->status = change->status;
            for (; node; node = node->parent) {
                node->added += std::max(change->added, 0);
                node->removed += std::max(change->removed, 0);
            }
        }
    }
    for (const QString &path : ignored) { // Last, so that only folders with nothing else are marked
        if (!isLeftOut(path)) {
            const qsizetype slash = path.lastIndexOf(u'/');
            addNode(folderNode(path.left(qMax(slash, 0)), folders, '!'), path.sliced(slash + 1), false)->status = '!';
        }
    }
    sortAll(top.get());
    return top;
}

// The same ones in the same order. Those that are there already keep what is known about them.
void FilesModel::setRepos(const QList<Repo *> &repos)
{
    auto &tops = mTop.children;
    for (size_t i = tops.size(); i-- > 0;) {
        if (!repos.contains(tops[i]->repo)) {
            beginRemoveRows({}, int(i), int(i));
            tops.erase(tops.begin() + qsizetype(i));
            setRows(&mTop, i);
            endRemoveRows();
        }
    }
    for (int i = 0; i < repos.size(); i++) {
        const auto found = std::find_if(tops.begin() + i, tops.end(), [&](const auto &top) { return top->repo == repos[i]; });
        if (found == tops.end()) {
            beginInsertRows({}, i, i);
            auto top = std::make_unique<FileNode>();
            top->name = repos[i]->name();
            top->isFolder = true;
            top->repo = repos[i];
            tops.insert(tops.begin() + i, std::move(top));
            setRows(&mTop, size_t(i));
            endInsertRows();
        } else if (found != tops.begin() + i) {
            const int from = int(found - tops.begin());
            beginMoveRows({}, from, from, {}, i);
            std::rotate(tops.begin() + i, found, found + 1);
            setRows(&mTop, size_t(i));
            endMoveRows();
        }
    }
}

void FilesModel::setFiles(Repo *repo, FileNode &files)
{
    for (const auto &top : mTop.children) {
        if (top->repo == repo) {
            merge(top.get(), files);
        }
    }
}

// Only what is different, so that the view keeps what is open and where it is
void FilesModel::merge(FileNode *node, FileNode &wanted)
{
    if (node->status != wanted.status || node->added != wanted.added || node->removed != wanted.removed) {
        node->status = wanted.status;
        node->added = wanted.added;
        node->removed = wanted.removed;
        emit dataChanged(indexOf(node), indexOf(node));
    }
    auto &now = node->children;
    auto &next = wanted.children;
    // Both have the same order, and are the same before i
    for (size_t i = 0; i < now.size() || i < next.size();) {
        size_t end = i;
        if (i < now.size() && (i == next.size() || isBefore(*now[i], *next[i]))) {
            while (end < now.size() && (i == next.size() || isBefore(*now[end], *next[i]))) {
                end++;
            }
            beginRemoveRows(indexOf(node), int(i), int(end) - 1);
            now.erase(now.begin() + qsizetype(i), now.begin() + qsizetype(end));
            setRows(node, i);
            endRemoveRows();
        } else if (i == now.size() || isBefore(*next[i], *now[i])) {
            while (end < next.size() && (i == now.size() || isBefore(*next[end], *now[i]))) {
                end++;
            }
            beginInsertRows(indexOf(node), int(i), int(end) - 1);
            now.insert(now.begin() + qsizetype(i), std::make_move_iterator(next.begin() + qsizetype(i)),
                       std::make_move_iterator(next.begin() + qsizetype(end)));
            setRows(node, i);
            endInsertRows();
            i = end;
        } else {
            merge(now[i].get(), *next[i]);
            i++;
        }
    }
}

Repo *FilesModel::repo(const QModelIndex &index) const
{
    const FileNode *one = node(index);
    while (one && !one->repo) {
        one = one->parent;
    }
    return one ? one->repo : nullptr;
}

QString FilesModel::path(const QModelIndex &index) const
{
    QString path;
    for (const FileNode *one = node(index); one && !one->repo; one = one->parent) {
        path = path.isEmpty() ? one->name : one->name + u'/' + path;
    }
    return path;
}

QModelIndex FilesModel::find(const Repo *repo, const QString &path) const
{
    FileNode *found = nullptr;
    for (const auto &top : mTop.children) {
        found = top->repo == repo ? top.get() : found;
    }
    const QStringList names = path.split(u'/', Qt::SkipEmptyParts);
    for (const QString &name : names) {
        if (!found) {
            break;
        }
        const auto &children = found->children;
        const auto child = std::find_if(children.cbegin(), children.cend(), [&](const auto &one) { return one->name == name; });
        found = child == children.cend() ? nullptr : child->get();
    }
    return found ? indexOf(found) : QModelIndex();
}

QModelIndex FilesModel::index(int row, int column, const QModelIndex &parent) const
{
    if (row < 0 || column != 0 || row >= rowCount(parent)) {
        return QModelIndex();
    }
    return createIndex(row, 0, (parent.isValid() ? node(parent) : &mTop)->children[size_t(row)].get());
}

QModelIndex FilesModel::parent(const QModelIndex &index) const
{
    return index.isValid() ? indexOf(node(index)->parent) : QModelIndex();
}

int FilesModel::rowCount(const QModelIndex &parent) const
{
    return int((parent.isValid() ? node(parent) : &mTop)->children.size());
}

int FilesModel::columnCount(const QModelIndex &) const
{
    return 1;
}

QVariant FilesModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return QVariant();
    } else if (role == Qt::DisplayRole) {
        return node(index)->name;
    } else if (role == Qt::ToolTipRole) {
        const Repo *repo = this->repo(index);
        if (node(index)->repo) {
            return plainTip(aboutRepo(repo));
        }
        const QString path = this->path(index);
        const FileChange *change = node(index)->isFolder ? nullptr : repo->file(path);
        return plainTip(change ? path + u'\n' + statusText(*change) : node(index)->status == '!' ? path + u'\n' + tr("Git ignores it") : path);
    }
    return QVariant();
}
