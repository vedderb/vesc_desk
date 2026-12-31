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

#ifndef VIEWER_H
#define VIEWER_H

#include "diff.h"
#include "location.h"
#include <QLabel>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>
#include <functional>

class CommentBox;
class DiffPanes;
class DiffView;
class FindBar;
class QMenu;
class QCheckBox;
class QPushButton;
class QTabBar;
class PlaceLabel;
class QToolButton;

// The right side of the window: tabs, what is shown and where it is from. Keeps it up to date.
class Viewer : public QWidget
{
    Q_OBJECT

public:
    explicit Viewer(QWidget *parent = nullptr);
    ~Viewer() override;

    enum Mode {
        Preview, // In the tab that is used again for the next one
        Keep, // In a tab that stays
        Follow // As Preview, and jumps by themselves do not fill the history
    };
    void open(const Location &location, Mode mode = Preview);
    Location current() const; // Also with where it is scrolled to
    QList<Location> openTabs() const; // In their order
    QList<Location> keptTabs() const;
    DiffView *view() const { return mView; } // With what is there now
    DiffView *selectedView() const; // Side by side it can be the other one
    // Markdown files have a choice of their own, as they can also be beside their page
    Sides sides() const { return sidesOf(isMarkdownShown()); }
    Sides sidesOf(bool markdown) const { return markdown ? mMarkdownSides : mSides; }
    void setSides(Sides sides, bool markdown);
    void chooseSides(Sides sides); // By the user
    void toggleSides(); // The same, between one text and how it was side by side the last time

    struct Tab {
        Location location;
        bool kept = false;
    };
    // Everything that is open, to go on with it after a restart
    struct Session {
        QList<Tab> tabs;
        int current = -1;
        QList<Location> history;
        int historyIndex = -1;
        QString findText = {};
        bool findOpen = false;
    };
    Session session() const;
    void restore(const Session &session);
    void takeOver(const Session &session); // From the same tab on another computer, where what is shown can be the same

    // The comments stay at their lines when the file changes
    const QList<Comment> &comments() const { return mComments; }
    void setComments(const QList<Comment> &comments);
    void startComment(); // On the selected lines
    void editComment(int index);

    void goBack() { goInHistory(-1); }
    void goForward() { goInHistory(1); }
    bool canGoBack() const { return findHistory(-1) >= 0; }
    bool canGoForward() const { return findHistory(1) >= 0; }
    void changeTab(int step);
    void closeTab(int index = -1); // The current one without an index
    void startFind();
    void toggleWholeFile();

    void colorsChanged();
    void zoomChanged();
    void repoUpdated(Repo *repo);
    void repoRemoved(Repo *repo); // Before it is gone
    void setFolder(Repo *repo, const QString &folder); // Shows only what is in it, or everything when it is empty
    void addFolders(QMenu *menu, Repo *repo); // A menu in it to choose one
    void readBranches(Repo *repo, const std::function<void(const QList<Branch> &)> &done);
    void addBases(QMenu *menu, Repo *shown, const QList<Branch> &branches); // To choose what it is compared with
    void scrollToChange(const QString &path); // For following: to what changes with the next update

signals:
    void opened(); // Also when it was shown already
    void currentChanged();
    void userMoved();
    void askClicked();
    void pageWanted(const QString &file); // To read or edit a Markdown file
    void compareChanged(); // Of the repository
    void commentsChanged();
    void sidesChanged(); // Also with another file
    void sessionChanged(); // Something in it that the others do not tell

private:
    void makeTabBar();
    QLayout *makeBar(); // With the place and the buttons for it
    int findHistory(int step) const;
    void goInHistory(int step);
    void addToHistory(const Location &location, bool follow);
    void saveTop();
    void load(); // Another location is shown
    void updateTabs();
    void updateHeader();
    bool isMarkdownShown() const;
    void openLink(const QUrl &url); // In a page
    void setCompare(Repo *repo, const Compare &compare);
    void updateSymbols();
    void reloadHere(); // Another way to show the same, at the same line
    void showSides(); // How they can be shown
    void startDiff();
    void showMore(const ShownLines &lines); // Around the changes
    void diffDone(int target, const Diff &diff);
    void placeComments(); // Where they are in the text that is shown

    QTabBar *mTabBar;
    PlaceLabel *mPlace;
    QToolButton *mBack;
    QToolButton *mForward;
    QPushButton *mPage;
    QCheckBox *mPicture; // Only for drawings, which are text too
    QCheckBox *mWholeFile;
    QPushButton *mFolder; // Which one of the repository is shown, beside all changes
    QPushButton *mSidesButton;
    Sides mSides = Sides::One;
    Sides mMarkdownSides = Sides::One;
    DiffPanes *mPanes;
    DiffView *mView; // Of the panes
    FindBar *mFind;

    QList<Tab> mTabs; // As in the tab bar
    int mCurrent = -1;
    bool mUpdatingTabs = false;
    QList<Comment> mComments;
    CommentBox *mCommentBox;
    int mEdited = -1; // The comment that is in the box, or -1 for a new one
    QList<Location> mHistory;
    int mHistoryIndex = -1;
    bool mLastWasFollow = false;

    QThreadPool mPool;
    FileChange mShownFile; // As it was when it was read
    QString mShownAgainst;
    QString mShownFolder;
    int mTarget = 0; // Counts up each time something else is shown
    int mTargetInView = -1; // The one that the text in the view belongs to
    int mRunningTarget = -1; // The one that is being read
    CancelFlag mCancel;
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
    bool mRunning = false;
    bool mAgain = false;
    QTimer mSlow;
    bool mScrollToChange = false;
    QString mScrollToFile;
    int mScrollToLine = 0; // In this file, or in the only one
};

#endif // VIEWER_H
