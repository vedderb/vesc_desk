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

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "agents.h"
#include "repomodel.h"
#include "viewer.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QSettings>
#include <QThreadPool>
#include <QTimer>

class CommentPanel;
class QCheckBox;
class QLabel;
class QListWidget;
class QMenu;
class QSplitter;
class QStackedWidget;
class QTreeView;
class StartPage;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    // Everything is remembered in the settings file: what is open, where it is scrolled to and how the window looks. It is
    // written all the time, so that the next one goes on where this one was.
    explicit MainWindow(const QString &settingsFile = QString(), QWidget *parent = nullptr);
    ~MainWindow() override;

    // Adds the repositories that the folders are in. Other worktrees of them are offered in a dialog.
    void addFolders(const QStringList &folders, bool offerMore = true);
    Repo *addRepo(const QString &path, bool wholeBranch = true, const QString &base = QString(), bool expanded = true);

    void showChanges(Repo *repo, const QString &path); // Without a path those of all files
    void setFollow(bool follow);
    bool follow() const;
    const RepoModel *model() const { return &mModel; }
    Viewer *viewer() const { return mViewer; }
    Agents *agents() const { return mAgents; }

    // Places from an agent or a search, in a list that the user can step through
    void showPlaces(const QString &title, const QList<Location> &places);
    void clearPlaces();
    void bringForward();

    // A .md file with a set of repositories or a .repowatch file that was saved. Both have their own window.
    void openFile(const QString &file);
    void readSet(bool all); // Again, or all of them when it is opened by its name

    // Whether the program should be started again after the window is gone
    bool wantsRestart() const { return mWantsRestart; }
    QStringList restartArguments() const;

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void fillPlaces(const QString &title, const QList<Location> &places);

    struct Offer { QString path, note; };

    void makeMenu();
    void addToMenu();
    void load();
    void save();
    void saveSoon();
    void loadSession();
    void saveSession();
    void saveCopy();
    void saveSet();
    void chooseFile();
    void chooseFolder();
    void showStart(); // Instead of the viewer when there is nothing in the list
    void restart();
    void checkProgram(); // Whether there is a newer one to change to
    void offerRepos(const QString &text, const QList<Offer> &offers);
    void removeRepo(Repo *repo);
    void repoUpdated(Repo *repo, const QSet<QString> &changedFiles, const QString &newest);
    void selectInTree(Repo *repo, const QString &path, bool scroll);
    void selectCurrent(); // What the viewer shows
    void showContextMenu(const QPoint &pos);
    void userMoved(); // The view stays where the user went
    void goToNewest(bool onlyWhenAllAreRead);
    void followTo(Repo *repo, const QString &path);
    void search();
    void changeFile(int step); // To the next one in the list
    QWidget *makePlacesPanel();
    void changePlace(int step);
    void leavePlaces(); // Back to where the user was before the agent came
    void ask();
    void updateAgents();

    QSettings mSettings;
    RepoModel mModel;
    QThreadPool mStatePool;
    QThreadPool mAddPool;
    QTimer mAgeTimer;
    QTimer mSaveTimer;
    QString mSettingsFile; // Empty for the usual one
    QString mSetFile; // The Markdown file that this window is for, if any
    QDateTime mProgramTime; // Of the file of this program when it was started
    bool mWantsRestart = false;
    QString mSearchText;
    QString mWish; // What was written to an agent but not sent
    QElapsedTimer mSinceRefresh;
    bool mLoading = true;
    bool mUpdatingTree = false; // The selection does not come from the user

    QSplitter *mSplitter;
    QTreeView *mTree;
    QCheckBox *mFollow;
    QMenu *mMenu;
    Viewer *mViewer;
    StartPage *mStart;
    QWidget *mLeft; // Everything beside the viewer
    QStackedWidget *mRight;

    Agents *mAgents;
    QCheckBox *mAllowAgents;
    QLabel *mAgentStatus;
    QWidget *mAskedBar; // When an agent that is not allowed yet wants something
    QLabel *mAsked;
    QWidget *mRestartBar; // When there is a newer program
    QWidget *mPlacesPanel;
    QLabel *mPlacesTitle;
    QListWidget *mPlacesList;
    QList<Location> mPlaces;
    CommentPanel *mCommentPanel;
    Location mBefore; // Where the user was
    bool mFollowBefore = false;

    QTimer mFollowTimer; // Runs for a moment after each jump, so that two agents do not make it flicker
    QPointer<Repo> mFollowRepo; // Where to go when it is done
    QString mFollowPath;
};

#endif // MAINWINDOW_H
