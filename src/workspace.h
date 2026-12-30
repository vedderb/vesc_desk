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
#include "tab.h"
#include "viewer.h"
#include <QDateTime>
#include <QSettings>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>
#include <functional>

class CommentPanel;
class QLabel;
class QMenu;
class PageTab;
class QListWidget;
class QStackedWidget;
class ReviewPanel;
class TerminalPanel;
class QPushButton;
class SideSplitter;
class QTreeView;

// A tab of the window: some repositories with everything that is open for them. All of it is in the state file, which is
// written all the time, so that the next one goes on where this one was.
class Workspace : public Tab
{
    Q_OBJECT

public:
    explicit Workspace(const QString &stateFile, QWidget *parent = nullptr);
    ~Workspace() override;

    // Adds the repositories that the folders are in. Other worktrees of them are offered in a dialog.
    void addFolders(const QStringList &folders, bool offerMore = true);
    Repo *addRepo(const QString &path, const Compare &compare = {}, bool expanded = true);

    void showChanges(Repo *repo, const QString &path); // Without a path those of all files
    void setFollow(bool follow);
    bool follow() const;
    const RepoModel *model() const { return &mModel; }
    Viewer *viewer() const { return mViewer; }
    Agents *agents() const { return mAgents; }
    bool hasAgents() const; // That wait, or run in a terminal

    // Places from an agent or a search, in a list that the user can step through
    void showPlaces(const QString &title, const QList<Location> &places);
    void clearPlaces(); // They also go when they are not used any more
    // For agents, see TerminalPanel. Only the user can run it.
    void cancelCommand();
    void writeCommand(const QString &command, const QString &folder, const QString &from, const std::function<void(const QString &error)> &done);

    QString file() const override { return mSettings.fileName(); }
    QString title() const override;
    QString usualTitle() const; // Without a name from the user
    void rename(const QString &name); // Empty for the usual title
    QString place() const override; // The file or the folder that this is for
    void readSet(bool all); // The file with the repositories, and also those that the user removed when it is opened by name
    void saveAll() override;
    void keepTerminals(); // For the program that replaces this one. After it was saved.
    void setPaused(bool paused) override;
    void refresh() override;
    void colorsChanged() override;
    bool mayClose() override { return mayEnd(); }
    bool mayEnd() override;
    void zoomChanged() override;
    bool isReviewing() const;
    void setReviewing(bool on); // The commits and their description, instead of the files
    void showDescription();
    void ask(); // An agent, about what is open
    PageTab *description() const { return mDescription; } // When it is open
    TerminalPanel *terminals() const { return mTerminals; } // Nothing on Windows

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
    void showListMenu(); // What the list has, and in which order
    void addFolderActions(QMenu *menu, Repo *repo, const QString &path); // To see only the folders that a file is in
    void updateSymbols(); // In the colors of now
    void updateFolders(); // The rows that say which repositories only show one
    void addAges(QMenu *menu); // After which files are older ones
    void setOrder(const ListOrder &order);
    void setUntracked(bool untracked);
    void placesUsed(const QDateTime &when = QDateTime::currentDateTime());
    void userMoved(); // The view stays where the user went
    void goToNewest(bool onlyWhenAllAreRead);
    void followTo(Repo *repo, const QString &path);
    void search();
    void changeFile(int step); // To the next one in the list
    QWidget *makePlacesPanel();
    void changePlace(int step);
    void leavePlaces(); // Back to where the user was before the agent came
    void updateAgents();
    void hideDescription();
    void showFile(const QString &path, int line); // From a terminal

    QSettings mSettings;
    RepoModel mModel;
    QThreadPool mStatePool;
    QThreadPool mAddPool;
    QTimer mAgeTimer;
    QTimer mPlacesTimer;
    QDateTime mPlacesUsed;
    QTimer mSaveTimer;
    QString mSetFile; // The Markdown file that this tab is for, if any
    QString mSetTitle;
    QString mSearchText;
    QString mWish; // What was written to an agent but not sent
    bool mLoading = true;
    bool mUntracked = true; // Files that git does not track are in the list
    bool mUpdatingTree = false; // The selection does not come from the user

    SideSplitter *mSplitter;
    TerminalPanel *mTerminals = nullptr;
    QTreeView *mTree;
    QPushButton *mView;
    QPushButton *mFollow;
    QPushButton *mReviewButton;
    ReviewPanel *mReview;
    QWidget *mFolders;
    QStackedWidget *mRight; // The viewer or the description
    PageTab *mDescription = nullptr;
    bool mDescriptionWanted = false; // As soon as the branch is known
    Viewer *mViewer;

    Agents *mAgents;
    QPushButton *mAllowAgents;
    QPushButton *mAllowPictures; // Only for when agents are allowed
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
