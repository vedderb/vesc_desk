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

#ifndef LOGPANEL_H
#define LOGPANEL_H

#include "location.h"
#include "logmodel.h"
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

class CommitDialog;
class LogDelegate;
class QComboBox;
class QLabel;
class QLineEdit;
class QSettings;
class QToolButton;
class RepoBox;
class RepoModel;
class RepoTree;

// The history of a repository, or of one file or folder in it, with a filter. Instead of the list with the files.
class LogPanel : public QWidget
{
    Q_OBJECT

public:
    explicit LogPanel(const RepoModel *model, QWidget *parent = nullptr);
    ~LogPanel() override;

    Repo *repo() const { return mRepo; }
    void setRepo(Repo *repo); // All of its history, when it is another one
    void showOnly(Repo *repo, const QString &path, bool isFile); // All of it again without a path
    void updateRepos(); // They were added, removed or moved
    void repoUpdated(const Repo *repo);
    void setCurrent(const Location &location); // What is shown
    void showMessage(const QString &hash); // Of a commit, in a dialog that stays open and also shows those that are chosen next
    void load(QSettings &settings);
    void save(QSettings &settings) const;

signals:
    void opened(const Location &location, bool keep);
    void menuWanted(const QString &hash, const QString &path, const QPoint &pos); // For a commit without a path
    void changed(); // Something that is saved

protected:
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    LogRequest request() const;
    void read();
    void readOther(); // Without waiting for what is read now
    void fill(const LogRequest &wanted, const Log &log);
    void readFiles(const QString &hash);
    void updateBranches();
    void updateOnly();
    void updateSummary();
    void markCurrent();
    Location locationOf(const QModelIndex &index) const;
    void placeButton(); // On the commit under the mouse, or else on the one that is chosen
    void setUnderMouse(const QPoint &pos); // In the list
    template<typename Change> void keepPlace(Change change); // The rows that are open and what the user sees

    const RepoModel *mRepoModel;
    LogModel mModel;
    QPointer<Repo> mRepo;
    LogRequest mWanted; // What the user chose
    LogRequest mShown; // What is in the list, with its key
    QByteArray mKey;
    bool mIsAll = true;
    QString mError;
    QList<Branch> mBranches;
    Location mCurrent;
    RepoBox *mRepos;
    QComboBox *mBranchBox;
    QLineEdit *mFilter;
    QLabel *mSummary;
    QWidget *mOnly;
    QLabel *mOnlyText;
    RepoTree *mTree;
    LogDelegate *mDelegate;
    QToolButton *mMessageButton;
    QPersistentModelIndex mUnderMouse;
    QTimer mPlaceTimer;
    QPointer<CommitDialog> mMessage;
    QString mMessageHash; // Of the one that it shows, or will when it was read
    bool mMessageWanted = false; // Until it is closed
    QThreadPool mPool;
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
    CancelFlag mCancel; // For what is read now
    bool mReading = false;
    bool mAgain = false;
    bool mUpdating = false; // What is selected does not come from the user
};

class LogDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void setButton(const QModelIndex &index) { mButton = index; } // The commit that has it
    static QRect buttonRect(const QRect &row, const QFontMetrics &metrics);
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

private:
    QPersistentModelIndex mButton;
};

#endif // LOGPANEL_H
