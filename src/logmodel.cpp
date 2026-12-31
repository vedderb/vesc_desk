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

#include "logmodel.h"
#include "dialogs.h"
#include <QDateTime>
#include <QLocale>
#include <QSet>

using namespace Qt::StringLiterals;

QList<LogLines> findLines(const QList<Log::Entry> &entries)
{
    QList<LogLines> list;
    list.reserve(entries.size());
    QStringList columns; // The commit that each line goes to. Empty when nothing is there.
    const auto bit = [](qsizetype column) { return column < LogLines::most ? quint64(1) << column : 0; };
    const auto freeColumn = [&]() {
        const qsizetype column = columns.indexOf(QString());
        if (column >= 0) {
            return column;
        }
        columns.append(QString());
        return columns.size() - 1;
    };
    for (const Log::Entry &entry : entries) {
        LogLines lines;
        qsizetype column = columns.indexOf(entry.hash);
        for (qsizetype i = 0; i < columns.size(); i++) {
            if (columns[i] == entry.hash) {
                lines.up |= bit(i);
                columns[i].clear();
            } else if (!columns[i].isEmpty()) {
                lines.past |= bit(i);
            }
        }
        if (column < 0) { // Nothing comes after it
            column = freeColumn();
        }
        lines.column = int(column);
        for (qsizetype i = 0; i < entry.parents.size(); i++) {
            qsizetype to = columns.indexOf(entry.parents[i]);
            if (to < 0) {
                to = i == 0 ? column : freeColumn();
                columns[to] = entry.parents[i];
            }
            lines.down |= bit(to);
        }
        while (!columns.isEmpty() && columns.last().isEmpty()) {
            columns.removeLast();
        }
        list.append(lines);
    }
    return list;
}

void LogModel::setEntries(const QList<Log::Entry> &entries, bool withLines, bool withFiles)
{
    beginResetModel();
    mEntries = entries;
    mLines = withLines ? findLines(entries) : QList<LogLines>();
    mWithFiles = withFiles;
    applyFilter();
    endResetModel();
}

void LogModel::forgetFiles()
{
    beginResetModel();
    mFiles.clear();
    mAsked.clear();
    endResetModel();
}

void LogModel::setFilter(const QString &text)
{
    const QStringList words = text.split(u' ', Qt::SkipEmptyParts);
    if (words != mWords) {
        beginResetModel();
        mWords = words;
        applyFilter();
        endResetModel();
    }
}

void LogModel::applyFilter()
{
    mRows.clear();
    mRows.reserve(mEntries.size());
    for (int i = 0; i < mEntries.size(); i++) {
        const Log::Entry &entry = mEntries[i];
        const auto isIn = [&](const QString &word) {
            const auto has = [&](const QStringList &names) { return !names.filter(word, Qt::CaseInsensitive).isEmpty(); };
            return entry.subject.contains(word, Qt::CaseInsensitive) || entry.author.contains(word, Qt::CaseInsensitive)
                   || entry.hash.startsWith(word, Qt::CaseInsensitive) || (word.size() > entry.hash.size() && word.startsWith(entry.hash, Qt::CaseInsensitive))
                   || has(entry.branches) || has(entry.remotes) || has(entry.tags);
        };
        if (std::all_of(mWords.cbegin(), mWords.cend(), isIn)) {
            mRows.append(i);
        }
    }
}

void LogModel::setFiles(const QString &hash, const QList<FileChange> &files)
{
    const QModelIndex index = find(hash);
    if (!mAsked.contains(hash) || mFiles.contains(hash)) {
        return; // From before the entries were set
    }
    if (index.isValid() && !files.isEmpty()) {
        beginInsertRows(index, 0, int(files.size()) - 1);
        mFiles.insert(hash, files);
        endInsertRows();
    } else {
        mFiles.insert(hash, files);
    }
}

const Log::Entry *LogModel::entry(const QModelIndex &index) const
{
    return !index.isValid() ? nullptr : &mEntries[isFile(index) ? qsizetype(index.internalId()) - 1 : mRows[index.row()]];
}

const FileChange *LogModel::file(const QModelIndex &index) const
{
    if (!index.isValid() || !isFile(index)) {
        return nullptr;
    }
    const auto files = mFiles.constFind(entry(index)->hash);
    return files != mFiles.cend() && index.row() < files->size() ? &files->at(index.row()) : nullptr;
}

const LogLines *LogModel::lines(const QModelIndex &index) const
{
    return !index.isValid() || isFile(index) || mLines.isEmpty() || !mWords.isEmpty() ? nullptr : &mLines[mRows[index.row()]];
}

QModelIndex LogModel::find(const QString &hash, const QString &path) const
{
    for (int row = 0; row < mRows.size() && !hash.isEmpty(); row++) {
        const QString &one = mEntries[mRows[row]].hash;
        if (one.startsWith(hash) || hash.startsWith(one)) { // They can be longer or shorter
            const QList<FileChange> files = path.isEmpty() ? QList<FileChange>() : mFiles.value(one);
            const auto file = std::find_if(files.cbegin(), files.cend(), [&](const FileChange &other) { return other.path == path; });
            const QModelIndex commit = index(row, 0);
            return file == files.cend() ? commit : index(int(file - files.cbegin()), 0, commit);
        }
    }
    return QModelIndex();
}

QModelIndex LogModel::index(int row, int column, const QModelIndex &parent) const
{
    return !hasIndex(row, column, parent) ? QModelIndex() : createIndex(row, column, quintptr(parent.isValid() ? mRows[parent.row()] + 1 : 0));
}

QModelIndex LogModel::parent(const QModelIndex &index) const
{
    if (!index.isValid() || !isFile(index)) {
        return QModelIndex();
    }
    const auto row = std::lower_bound(mRows.cbegin(), mRows.cend(), int(index.internalId()) - 1);
    return createIndex(int(row - mRows.cbegin()), 0, quintptr(0));
}

int LogModel::rowCount(const QModelIndex &parent) const
{
    if (!parent.isValid()) {
        return int(mRows.size());
    }
    return isFile(parent) ? 0 : int(mFiles.value(entry(parent)->hash).size());
}

int LogModel::columnCount(const QModelIndex &) const
{
    return 1;
}

bool LogModel::hasChildren(const QModelIndex &parent) const
{
    return !parent.isValid() || rowCount(parent) > 0 || canFetchMore(parent);
}

bool LogModel::canFetchMore(const QModelIndex &parent) const
{
    return parent.isValid() && !isFile(parent) && mWithFiles && !mFiles.contains(entry(parent)->hash);
}

void LogModel::fetchMore(const QModelIndex &parent)
{
    if (canFetchMore(parent) && !mAsked.contains(entry(parent)->hash)) {
        mAsked.insert(entry(parent)->hash);
        emit filesWanted(entry(parent)->hash);
    }
}

QVariant LogModel::data(const QModelIndex &index, int role) const
{
    const Log::Entry *entry = this->entry(index);
    const FileChange *file = this->file(index);
    if (!entry) {
        return QVariant();
    } else if (role == Qt::DisplayRole) {
        return file ? file->path : entry->subject;
    } else if (role == Qt::ToolTipRole && file) {
        return plainTip(file->oldPath.isEmpty() ? file->path : tr("%1, before %2").arg(file->path, file->oldPath));
    } else if (role == Qt::ToolTipRole) {
        QString text = u"%1\n%2, %3  %4"_s.arg(entry->subject, entry->author, QLocale().toString(QDateTime::fromMSecsSinceEpoch(entry->time), QLocale::ShortFormat),
                                               entry->hash);
        const QStringList names = entry->branches + entry->remotes + entry->tags;
        if (!names.isEmpty()) {
            text += u'\n' + names.join(u", "_s);
        }
        return plainTip(text);
    }
    return QVariant();
}
