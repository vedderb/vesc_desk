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

#ifndef PAGETAB_H
#define PAGETAB_H

#include "reposource.h"
#include "tab.h"
#include "textchanges.h"
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <optional>

class AskDialog;
class FindBar;
class MarkdownEdit;
class PageView;
class PlaceLabel;
class QButtonGroup;
class QLabel;
class QListWidget;
class QPushButton;
class SideSplitter;
class Workspace;
class QToolButton;

// A Markdown file to read and to edit. It is only written when the user saves it. What is not saved is in the state of the tab,
// so that it is still there after a restart.
// In a window on another computer it is a copy of the one that has the file, and what the user wants to do with the file is done there.
class PageTab : public Tab
{
    Q_OBJECT

public:
    enum Mode { Read, Both, Edit };

    enum Action : quint8 { Save, Load, KeepMine, Discard, Back, Forward, Follow, OpenSet, Ask, Close };

    explicit PageTab(const QString &stateFile, QWidget *parent = nullptr, const std::shared_ptr<RepoSource> &source = RepoSource::local());
    ~PageTab() override;

    // The state of a new tab for the page
    static QString newState(const QString &page);
    static QString pageIn(const QString &stateFile); // Nothing when it is one with repositories

    QString file() const override { return mSettings.fileName(); }
    QString title() const override;
    QString place() const override { return mPath; }
    void saveAll() override;
    void refresh() override { check(); }
    void colorsChanged() override;
    void zoomChanged() override;
    bool mayClose() override;
    bool mayEnd() override; // Only asks when the text could not be kept for the next time
    QVariantMap shared() override; // What is in the file and in the editor, and where the user is
    void setShared(const QVariantMap &state) override;
    QVariantMap alwaysTold(const QVariantMap &state) const override;
    // When both windows changed something since before, which has "page/" in front of all of its keys
    static QVariantMap merged(const QVariantMap &before, const QVariantMap &theirs, const QVariantMap &mine);
    void act(Action action); // For a copy of it. Those from Follow on are for the window.

    const QString &path() const { return mPath; }
    void go(const QString &path, const QString &anchor); // To another page, in the same tab
    void showAnchor(const QString &anchor);

    Mode mode() const { return mMode; }
    void setMode(Mode mode);
    bool isChanged() const;
    bool save();
    QFileInfo linked(const QUrl &url) const; // The file that a link is for

    // The page is the description of the pull request for a branch, which is saved by itself and can be copied. The tab remembers that.
    void setDescription(const QString &repo, const QString &branch);
    bool isDescription() const { return !mRepo.isEmpty(); }
    const QString &repo() const { return mRepo; }
    // Sends the page or what is selected in it. The workspace has the agents, and can be nullptr.
    AskDialog *ask(Workspace *workspace);

    double line() const; // At the top
    void showLine(double line);

    PageView *view() const { return mView; }
    MarkdownEdit *edit() const { return mEdit; }

signals:
    void askWanted();
    void linkWanted(const QString &path, const QString &anchor, bool newTab);
    void closeWanted();
    void actionWanted(PageTab::Action action, const QUrl &link = QUrl(), bool newTab = false); // From a copy

protected:
    void showEvent(QShowEvent *event) override;

private:
    // Where the user was, for going back
    struct Visit {
        QString path;
        double line = 1;
    };

    bool isLocal() const { return mSource->isLocal(); }
    void makeBar();
    void makeCommands();
    void load(const QString &path);
    void loaded(const QByteArray &data); // What is on the disk now
    void check(); // Whether it was changed there
    void watch();
    void render();
    void updateBar();
    void showOutline();
    void showPlace(); // The heading of what is in view
    void follow(const QUrl &url, bool newTab);
    void visit(int step); // Back or forward
    bool goTo(const QString &anchor); // False when there is none
    void scrolled();
    void showBar(const QString &text, const QString &load = QString(), const QString &keep = QString());
    void showMissing();
    void startFind();
    void showChanges(); // What another program changed
    void showNextPlace();

    QSettings mSettings;
    std::shared_ptr<RepoSource> mSource;
    QString mPath;
    QString mRepo; // Only for a description, as the branch
    QString mBranch;
    std::optional<QString> mBefore; // The text before another program changed it, until the user edits it
    QList<ChangedPlace> mPlaces; // Since then
    int mShownPlace = -1; // None of them yet
    QString mWish; // What was written to an agent but not sent
    QByteArray mDisk; // The file when it was read or saved
    QString mCannotEdit; // Why, or nothing when it can be edited
    bool mMissing = false;
    bool mUnreadable = false; // For now
    bool mHasSet = false; // It lists repositories
    bool mIsKept = true; // The state could be written
    Mode mMode = Read;
    QList<Visit> mVisits;
    int mVisit = 0;
    double mFirstLine = 1; // Where it is until it was shown, as the text has no places before that
    bool mWasShown = false;
    bool mSyncing = false;
    bool mLoading = false;
    bool mZoomChanged = false; // While another tab was in front
    double mRenderMs = 0;

    QToolButton *mBack;
    QToolButton *mForward;
    QToolButton *mOutlineButton;
    PlaceLabel *mPlace;
    QPushButton *mOpenSet;
    QWidget *mTools;
    QButtonGroup *mModes;
    QPushButton *mSave;
    QPushButton *mCopy;
    QWidget *mChangedBar;
    QLabel *mChangedText;
    QPushButton *mLoadIt;
    QPushButton *mKeepMine;
    QWidget *mPlacesBar;
    QLabel *mPlacesText;
    SideSplitter *mSplitter;
    QListWidget *mOutline;
    MarkdownEdit *mEdit;
    PageView *mView;
    FindBar *mFind;

    QFileSystemWatcher mWatcher;
    QTimer mCheckTimer;
    QTimer mRenderTimer;
    QTimer mSaveTimer; // Of the state
};

#endif // PAGETAB_H
