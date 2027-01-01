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

#ifndef WORKSPACE_H
#define WORKSPACE_H

#include "agents.h"
#include "repomodel.h"
#include "tab.h"
#include "viewer.h"
#include <QElapsedTimer>
#include <QSettings>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>
#include <functional>

class CommentPanel;
class FilesPanel;
class QButtonGroup;
class QLabel;
class QMenu;
class PageTab;
class PlacesPanel;
class QStackedWidget;
class ListBar;
class LogPanel;
class ReviewPanel;
class ChatPanel;
class TerminalPanel;
class QPushButton;
class SideSplitter;
class QTreeView;

// A tab of the window: some repositories with everything that is open for them. All of it is in the state file, which is
// written all the time, so that the next one goes on where this one was. The repositories can be on another computer, where the same
// tab is open, see SharedTab. It has the terminals and agents then.
class Workspace : public Tab
{
    Q_OBJECT

public:
    explicit Workspace(const QString &stateFile, QWidget *parent = nullptr, const std::shared_ptr<RepoSource> &source = RepoSource::local());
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
    QVariantMap shared() override; // What is open
    void setShared(const QVariantMap &state) override;
    QVariantMap alwaysTold(const QVariantMap &state) const override; // Others can also be opened with a command
    static bool isShared(const QString &key); // Of the settings
    Agents::State agentsState() const; // For the same window
    void takeAgents(const Agents::State &state);
    void showFile(const QString &path, int line); // From a terminal. One in no repository gets a tab or another program.
    void readSet(bool all); // The file with the repositories, and also those that the user removed when it is opened by name
    void saveAll() override;
    void keepTerminals(); // For the program that replaces this one. After it was saved.
    void setPaused(bool paused) override;
    void refresh() override;
    void colorsChanged() override;
    bool mayClose() override { return mayEnd(); }
    QString endQuestion() const; // Before it is closed. Empty when nothing would be lost
    bool mayEnd() override;
    bool mayRestart(); // Asks when a chat would be interrupted
    void zoomChanged() override;
    enum List {
        Changes, // The files that are different
        Files, // All of them, in their folders
        Review, // The commits and their description
        History // All commits, of any branch or of one file
    };
    void showList(List list); // At the left
    List list() const { return mList; }
    void showDescription();
    void ask(); // An agent, about what is open
    static QString makeDescription(const Repo *repo); // The file for the branch that it is on, which is empty at first
    PageTab *description() const { return mDescription; } // When it is open
    void startTask(const QString &name, const QString &repo, const QString &folder); // In a terminal, see tools::task()
    TerminalPanel *terminals() const { return mTerminals; } // Nothing on Windows and for another computer
    ChatPanel *chats() const { return mChats; } // Nothing on Windows

signals:
    void repoChanged(Repo *repo); // It was read again
    void placesShown(); // By an agent or from a search
    void terminalWanted(const QString &repo, const QString &agent = QString(), const QString &folder = QString()); // On the other computer, and to start
                                                         // the agent in it. Without any of them the terminals are shown or hidden.
    void programWanted(const QString &path); // For a file on the other computer
    void descriptionWanted(const QString &repo); // Of the branch of one on the other computer

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    QWidget *makeTerminals();
    QWidget *makeLeft();
    QWidget *makeAskedBar();
    void connectList();
    void connectParts();
    void makeCommands();
    void load();
    void loadAgents();
    void loadChoices();
    void loadRepos();
    void loadList(); // Which one is shown at the left
    void save();
    void saveSoon();
    void loadSession(const std::function<bool(const QStringList &groups)> &isWanted = [](const QStringList &) { return true; });
    void saveSession();
    void saveCopy();
    void saveSet();
    void chooseFolder();
    void removeRepo(Repo *repo);
    void repoUpdated(Repo *repo, const QSet<QString> &changedFiles, const QString &newest);
    void selectInTree(Repo *repo, const QString &path, bool scroll);
    void selectCurrent(); // What the viewer shows
    void showContextMenu(const QPoint &pos);
    void addTerminalAction(QMenu *menu, const Repo *repo, const QString &folder, bool exists);
    void addLogAction(QMenu *menu, Repo *repo, const QString &path, bool isFile);
    void openInProgram(const Repo *repo, const QString &file);
    void showFileMenu(Repo *repo, const QString &path, const QPoint &pos);
    void addShowInFiles(QMenu *menu, Repo *repo, const QString &file);
    void showFolderMenu(Repo *repo, const QString &path, const QPoint &pos);
    void toggleChat(); // Starts one when there is none
    void showRepoMenu(Repo *repo, const QPoint &pos);
    Repo *shownRepo() const;
    void showListMenu(Repo *repo, const QList<Branch> &branches); // What the list has, and in which order
    void addFolderActions(QMenu *menu, Repo *repo, const QString &path); // To see only the folders that a file is in
    void updateSymbols(); // In the colors of now
    void updateFolders(); // The rows that say which repositories only show one
    void addAges(QMenu *menu); // After which files are older ones
    void setOrder(const ListOrder &order);
    void setUntracked(bool untracked);
    void setIgnored(bool ignored);
    void userMoved(); // The view stays where the user went
    void goToNewest(bool onlyWhenAllAreRead);
    void followTo(Repo *repo, const QString &path);
    void search();
    void changeFile(int step); // To the next one in the list
    void updateAgents();
    void hideDescription();

    bool isLocal() const { return mSource->isLocal(); }

    QSettings mSettings;
    std::shared_ptr<RepoSource> mSource;
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
    RepoModel mModel;
    QThreadPool mStatePool;
    QThreadPool mAddPool;
    QTimer mAgeTimer;
    QTimer mSaveTimer;
    QElapsedTimer mSinceChange; // The first one that is not saved
    QString mSetFile; // The Markdown file that this tab is for, if any
    QString mSetTitle;
    QString mSearchText;
    QString mWish; // What was written to an agent but not sent
    bool mLoading = true;
    bool mSharing = false; // Nothing changes, it is only written down
    bool mUntracked = true; // Files that git does not track are in the list
    bool mIgnored = false; // And those that it ignores, in the one with all files
    bool mUpdatingTree = false; // The selection does not come from the user

    SideSplitter *mSplitter;
    TerminalPanel *mTerminals = nullptr;
    ChatPanel *mChats = nullptr;
    RepoTree *mTree;
    QPushButton *mView;
    QPushButton *mFollow;
    List mList = Changes;
    QButtonGroup *mLists;
    FilesPanel *mFiles;
    ListBar *mListBar;
    ReviewPanel *mReview;
    LogPanel *mLog;
    QWidget *mFolders;
    QStackedWidget *mRight; // The viewer or the description
    PageTab *mDescription = nullptr;
    bool mDescriptionWanted = false; // As soon as the branch is known
    Viewer *mViewer;

    Agents *mAgents;
    QPushButton *mAllowAgents;
    QPushButton *mAllowPictures; // Only for when agents are allowed
    QLabel *mAgentStatus;
    quint32 mTimesAsked = 0;
    QString mAskedName;
    QWidget *mAskedBar; // When an agent that is not allowed yet wants something
    QLabel *mAsked;
    PlacesPanel *mPlaces;
    CommentPanel *mCommentPanel;

    QTimer mFollowTimer; // Runs for a moment after each jump, so that two agents do not make it flicker
    QPointer<Repo> mFollowRepo; // Where to go when it is done
    QString mFollowPath;
};

#endif // WORKSPACE_H
