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

#ifndef REVIEWPANEL_H
#define REVIEWPANEL_H

#include "git.h"
#include "location.h"
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QWidget>

class CommitDialog;
class MessageButton;
class QLabel;
class QStandardItem;
class QStandardItemModel;
class RepoBox;
class RepoModel;
class RepoTree;

// The commits of a branch with the files that each one changed, and above them the description for the pull request and all changes
// together. Instead of the list with the files.
class ReviewPanel : public QWidget
{
    Q_OBJECT

public:
    explicit ReviewPanel(const RepoModel *model, QWidget *parent = nullptr);
    ~ReviewPanel() override;

    Repo *repo() const { return mRepo; }
    void setRepo(Repo *repo);
    void updateRepos(); // They were added, removed or moved
    void repoUpdated(const Repo *repo);
    void setCurrent(const Location &location); // What is shown
    void setDescriptionCurrent();
    static QString about(const Repo *repo); // The commits of its branch, for an agent

signals:
    void menuWanted(const QString &path, const QPoint &pos); // For a file, or the repository without one
    void opened(const Location &location);
    void descriptionWanted();
    void repoChanged();
    void filled(); // For the first time, so that something can be marked

private:
    void read();
    void fill(const QList<Commit> &commits);
    void select(QStandardItem *item);
    void openRow(const QModelIndex &index);
    void showMessage(const QString &hash); // In a dialog that stays open and also shows those that are chosen next

    const RepoModel *mModel;
    QPointer<Repo> mRepo;
    RepoBox *mRepos;
    QLabel *mSummary;
    RepoTree *mTree;
    MessageButton *mMessageButton;
    QPointer<CommitDialog> mMessage;
    QStandardItemModel *mItems;
    QList<Commit> mCommits;
    QThreadPool mPool;
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
    bool mReading = false;
    bool mAgain = false;
    bool mUpdating = false; // What is selected does not come from the user
};

class ReviewDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    ReviewDelegate(const MessageButton *button, QObject *parent) : QStyledItemDelegate(parent), mButton(button) {}
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

private:
    const MessageButton *mButton;
};

#endif // REVIEWPANEL_H
