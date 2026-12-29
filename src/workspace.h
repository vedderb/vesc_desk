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

#ifndef WORKSPACE_H
#define WORKSPACE_H

#include "agents.h"
#include "repomodel.h"
#include "viewer.h"
#include <QSettings>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

class CommentPanel;
class QCheckBox;
class QLabel;
class QListWidget;
class QSplitter;
class QTreeView;

// A tab of the window: some repositories with everything that is open for them. All of it is in the state file, which is
// written all the time, so that the next one goes on where this one was.
class Workspace : public QWidget
{
    Q_OBJECT

public:
    explicit Workspace(const QString &stateFile, QWidget *parent = nullptr);
    ~Workspace() override;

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

    QString stateFile() const { return mSettings.fileName(); }
    QString title() const;
    QString place() const; // The file or the folder that this is for
    void readSet(bool all); // The file with the repositories, and also those that the user removed when it is opened by name
    const QList<QAction *> &menuActions() const { return mMenuActions; }
    void saveAll();
    void setPaused(bool paused);
    void refresh();
    void colorsChanged();

signals:
    void titleChanged();
    void attention(bool places); // An agent shows places, or asks for something

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void fillPlaces(const QString &title, const QList<Location> &places);

    struct Offer { QString path, note; };

    void makeMenu();
    void load();
    void save();
    void saveSoon();
    void loadSession();
    void saveSession();
    void saveCopy();
    void saveSet();
    void chooseFolder();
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
    QString mSetFile; // The Markdown file that this tab is for, if any
    QString mSetTitle;
    QString mSearchText;
    QString mWish; // What was written to an agent but not sent
    bool mLoading = true;
    bool mUpdatingTree = false; // The selection does not come from the user

    QSplitter *mSplitter;
    QTreeView *mTree;
    QCheckBox *mFollow;
    QList<QAction *> mMenuActions;
    Viewer *mViewer;

    Agents *mAgents;
    QCheckBox *mAllowAgents;
    QLabel *mAgentStatus;
    QWidget *mAskedBar; // When an agent that is not allowed yet wants something
    QLabel *mAsked;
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

#endif // WORKSPACE_H
