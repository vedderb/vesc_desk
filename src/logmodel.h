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

#ifndef LOGMODEL_H
#define LOGMODEL_H

#include "git.h"
#include <QAbstractItemModel>

// The lines beside a commit that show how branches split and merge. Each bit is a column, and those that do not fit are left out.
struct LogLines {
    int column = 0; // Of the commit
    quint64 past = 0; // Go by without anything to do with it
    quint64 up = 0; // From above to the commit
    quint64 down = 0; // From the commit to below

    static constexpr int most = 64;
};
QList<LogLines> findLines(const QList<Log::Entry> &entries);

// The commits of a log, and in each one the files that it changed, which are read when it is opened
class LogModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    using QAbstractItemModel::QAbstractItemModel;

    void setEntries(const QList<Log::Entry> &entries, bool withLines, bool withFiles);
    void forgetFiles(); // They can be others now, as they are for another folder
    void setFilter(const QString &text); // Words in the subject, the author, the hash or the names of branches and tags
    void setFiles(const QString &hash, const QList<FileChange> &files);
    int entryCount() const { return int(mEntries.size()); }

    const Log::Entry *entry(const QModelIndex &index) const; // Also for a file in it
    const FileChange *file(const QModelIndex &index) const; // nullptr for a commit
    const LogLines *lines(const QModelIndex &index) const; // nullptr when there are none
    QModelIndex find(const QString &hash, const QString &path = {}) const; // The commit when the file is not known

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &index) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    bool hasChildren(const QModelIndex &parent = {}) const override;
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;
    QVariant data(const QModelIndex &index, int role) const override;

signals:
    void filesWanted(const QString &hash);

private:
    void applyFilter();
    static bool isFile(const QModelIndex &index) { return index.internalId() > 0; } // Which is the number of its entry, from 1

    QList<Log::Entry> mEntries;
    QList<LogLines> mLines;
    QStringList mWords;
    QList<int> mRows; // The entries that are listed
    QHash<QString, QList<FileChange>> mFiles;
    QSet<QString> mAsked;
    bool mWithFiles = true;
};

#endif // LOGMODEL_H
