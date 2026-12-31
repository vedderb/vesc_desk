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

#include "commands.h"
#include "reposet.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QSet>
#include <QTimer>

class QStackedWidget;
class QToolButton;
class Computers;
class Nearby;
class PageTab;
class RemoteHost;
class Repo;
class StartPage;
class Tab;
class TabBar;
class UpdateBar;
class Workspace;

// Home, and a tab for each set of repositories, folder or page that is open. Which ones are open is remembered, and a new window
// goes on in the tab that was in front.
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    // Repository sets (.md) and saved tabs (.repowatch) get a tab each, and all folders one together
    void open(const QStringList &paths);
    void openFolders(const QStringList &folders, bool offerMore = true); // Such as their other worktrees
    Workspace *tabForFolders(const QStringList &folders); // Which can still be empty
    Tab *openFile(const QString &file, bool inFront = true); // Not in front when it was opened from another computer
    void openComputer(const QString &address); // Its terminals, see RemoteTab
    RemoteHost *host() const { return mHost; } // Nothing on Windows, as the next one
    Nearby *nearby() const { return mNearby; }
    Computers *computers() const { return mComputers; }
    PageTab *openPage(const QString &file, bool inFront = true); // Also when it has a list of repositories
    PageTab *openDescription(const Repo *repo); // Of the pull request for its branch, for a window on another computer
    PageTab *openLink(PageTab *from, const QString &file, const QString &anchor, bool newTab, bool inFront = true);

    const QList<Tab *> &tabs() const { return mOpen; }
    Tab *tabFor(const QString &id) const; // See tabIdFor
    QList<Workspace *> workspaces() const; // The tabs with repositories
    const QList<RepoSetFile> &openedBefore() const; // Or nearby
    Workspace *agentsFor(const PageTab *page) const;
    Workspace *current() const; // None when something else is in front
    Tab *currentTab() const; // None when Home is
    void setCurrent(Tab *tab);
    // The one that an agent means: with this ID, or else the one with the repository that it works in
    Workspace *workspaceFor(const QString &id, const QString &folder) const;
    void closeTab(int index, bool ask = true);
    void moveTab(Tab *tab, Tab *before); // Or to the end without one
    void bringForward();

    void lookForUpdates(); // From now on, when that is possible and wanted
    void keepTerminals(); // For the program that comes after a restart
    bool wantsRestart() const { return mWantsRestart; } // After the window is gone

protected:
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override; // Ctrl+scroll anywhere in the program
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void makeCommands();
    void showMenu(const QPoint &corner);
    void showAddMenu();
    void showTabMenu(const QPoint &pos);
    Tab *addTab(const QString &stateFile);
    void tabChanged();
    void updateTab(Tab *tab);
    void updatePaused();
    void chooseFolder();
    void chooseFile();
    void chooseComputer();
    void showComputers(); // At Home
    void lookForComputers();
    void addToMenu(); // Of the desktop
    void removeFromMenu();
    void updateMenuEntry(); // Which of the two can be done
    void restart();
    void showTools(); // What is installed, and how to log in
    bool mayEnd();
    void checkProgram(); // Whether there is a newer one to change to
    void saveTabs();
    void zoom(int steps); // The size of all text. 0 is back to normal
    void saveLook(); // Where the window is, and the size of the text
    void saveLookSoon();

    TabBar *mTabs; // The first one is Home, and the others are as in the list
    QStackedWidget *mPages;
    StartPage *mStart;
    RemoteHost *mHost = nullptr;
    Nearby *mNearby = nullptr;
    Computers *mComputers = nullptr; // Those that were used before
    Commands mAddCommands{this}; // What a new tab can be
    Commands mCommands{this}; // After those of the tab in the menu
    QAction *mNormalSize;
    QAction *mMenuEntry = nullptr;
    QToolButton *mAdd;
    UpdateBar *mUpdates;
    QList<Tab *> mOpen;
    QSet<Tab *> mMarked; // Something happened in them

    QTimer mProgramTimer;
    QTimer mLookTimer;
    QTimer mZoomTimer; // Steps that come quickly are made together
    double mZoom;
    int mWheel = 0; // Less than a step
    QElapsedTimer mSinceRefresh;
    QDateTime mProgramTime; // Of the file of this program when it was started
    bool mWantsRestart = false;
    bool mLoading = true;
};

#endif // MAINWINDOW_H
