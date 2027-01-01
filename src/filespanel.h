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

#ifndef FILESPANEL_H
#define FILESPANEL_H

#include "filesmodel.h"
#include "location.h"
#include <QSet>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QWidget>

class QSettings;
class RepoModel;
class RepoTree;

// All files of the repositories in their folders, also those that did not change. Instead of the list with the changes.
class FilesPanel : public QWidget
{
    Q_OBJECT

public:
    FilesPanel(const RepoModel *repos, const std::shared_ptr<RepoSource> &source, QWidget *parent = nullptr);
    ~FilesPanel() override;

    void repoUpdated(Repo *repo);
    void setIgnored(bool ignored); // Whether files that git ignores are there too
    void setCurrent(const Location &location); // What is shown. Opens the folders that it is in, but only once.
    void load(QSettings &settings); // Which folders are open
    void save(QSettings &settings) const;

signals:
    void opened(const Location &location, bool keep);
    void menuWanted(Repo *repo, const QString &path, bool isFolder, const QPoint &pos); // Without a path for the repository
    void programWanted(Repo *repo, const QString &path); // To open it
    void changed(); // Which folders are open

protected:
    void showEvent(QShowEvent *event) override;

private:
    void updateRepos();
    void read(Repo *repo);
    void fill(Repo *repo, FileNode &files);
    void markCurrent();
    void addOpenFolders(const QModelIndex &index, QStringList &open) const;
    void openFolders(const QModelIndex &index, const QStringList &open); // Only these, in what is in this one

    const RepoModel *mRepos;
    FilesModel mModel;
    RepoTree *mTree;
    Location mCurrent;
    bool mIgnored = false;
    bool mRevealed = false; // The folders of the current one were opened
    QHash<QString, QStringList> mOpen; // For each repository that was not read yet
    QHash<Repo *, QString> mFolders; // The one that each repository was read with
    QThreadPool mPool;
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
    QSet<Repo *> mReading, mAgain;
    bool mUpdating = false; // What is selected or open does not come from the user
};

class FilesDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
};

#endif // FILESPANEL_H
