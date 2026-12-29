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
#include "repo.h"
#include <QLabel>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

class DiffView;
class QCheckBox;
class QLineEdit;
class QPushButton;
class QTabBar;
class QToolButton;

// Something that can be shown: the changes of a repository or a file, or a whole file
struct Location {
    QPointer<Repo> repo;
    QString path = {}; // Empty for all changes of the repository
    bool wholeFile = false;
    QString commit = {}; // Empty for what is there now
    int firstLine = 0; // A range to point out
    int lastLine = 0;
    QString note = {}; // Shown above the range
    QString label = {}; // Only for a list of places
    int top = -1; // Where it was scrolled to

    bool isSameFile(const Location &other) const
    {
        return repo == other.repo && path == other.path && commit == other.commit;
    }
    bool isSamePlace(const Location &other) const
    {
        return isSameFile(other) && wholeFile == other.wholeFile && firstLine == other.firstLine
               && lastLine == other.lastLine && note == other.note;
    }
};

// Which repository and file is shown, in one row. When there is little space the end of the path stays there.
class PlaceLabel : public QLabel
{
    Q_OBJECT

public:
    using QLabel::QLabel;
    void setPlace(const QColor &color, const QString &repo, const QString &file, const QString &rest);

protected:
    void paintEvent(QPaintEvent *event) override;
    QSize minimumSizeHint() const override { return {60, QLabel::minimumSizeHint().height()}; }

private:
    QColor mColor;
    QString mRepo, mFile, mRest;
};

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
    DiffView *view() const { return mView; }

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

    void goBack();
    void goForward();
    bool canGoBack() const { return findHistory(-1) >= 0; }
    bool canGoForward() const { return findHistory(1) >= 0; }
    void changeTab(int step);
    void closeTab(int index = -1); // The current one without an index
    void startFind();
    void toggleWholeFile();

    void colorsChanged();
    void repoUpdated(Repo *repo);
    void repoRemoved(Repo *repo); // Before it is gone
    void scrollToChange(const QString &path); // For following: to what changes with the next update

signals:
    void currentChanged();
    void historyChanged();
    void userMoved();
    void askClicked();
    void compareChanged(); // Of the repository
    void sessionChanged(); // Something in it that the others do not tell

private:
    int findHistory(int step) const;
    void addToHistory(const Location &location, bool follow);
    void saveTop();
    void load(); // Another location is shown
    void updateTabs();
    void updateHeader();
    void showBases();
    void find(bool backward);
    void startDiff();
    void diffDone(int target, const Diff &diff);

    QTabBar *mTabBar;
    PlaceLabel *mPlace;
    QToolButton *mBack;
    QToolButton *mForward;
    QCheckBox *mWholeFile;
    QPushButton *mBase;
    DiffView *mView;
    QWidget *mFindBar;
    QLineEdit *mFindText;

    QList<Tab> mTabs; // As in the tab bar
    int mCurrent = -1;
    bool mUpdatingTabs = false;
    QList<Location> mHistory;
    int mHistoryIndex = -1;
    bool mLastWasFollow = false;

    QThreadPool mPool;
    FileChange mShownFile; // As it was when it was read
    QString mShownAgainst;
    int mTarget = 0; // Counts up each time something else is shown
    int mTargetInView = -1; // The one that the text in the view belongs to
    int mRunningTarget = -1; // The one that is being read
    CancelFlag mCancel;
    bool mRunning = false;
    bool mAgain = false;
    QTimer mSlow;
    bool mScrollToChange = false;
    QString mScrollToFile;
};

QIcon colorIcon(const QColor &color);

#endif // VIEWER_H
