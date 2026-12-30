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

#ifndef PAGETAB_H
#define PAGETAB_H

#include "tab.h"
#include <QFileSystemWatcher>
#include <QSettings>
#include <QTimer>
#include <functional>
#include <optional>

class AskDialog;
class MarkdownEdit;
class PageView;
class PlaceLabel;
class QButtonGroup;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class SideSplitter;
class Workspace;
class QToolButton;

// A Markdown file to read and to edit. It is only written when the user saves it. What is not saved is in the state of the tab,
// so that it is still there after a restart.
class PageTab : public Tab
{
    Q_OBJECT

public:
    enum Mode { Read, Both, Edit };

    explicit PageTab(const QString &stateFile, QWidget *parent = nullptr);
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

    const QString &path() const { return mPath; }
    void go(const QString &path, const QString &anchor); // To another page, in the same tab
    void showAnchor(const QString &anchor);

    Mode mode() const { return mMode; }
    void setMode(Mode mode);
    bool isChanged() const;
    bool save();

    // The page is the description of a pull request, which is saved by itself and can be copied. More is for the agent.
    void setDescription(const std::function<QString()> &more);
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

protected:
    void showEvent(QShowEvent *event) override;

private:
    // Where the user was, for going back
    struct Visit {
        QString path;
        double line = 1;
    };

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
    void showBar(const QString &text, const QString &load = QString(), const QString &keep = QString());
    void showMissing();
    void startFind();
    void find(bool backward);
    void showChanges(); // What another program changed

    QSettings mSettings;
    QString mPath;
    std::function<QString()> mMore; // Only for a description
    std::optional<QString> mBefore; // The text before another program changed it, until the user edits it
    QString mWish; // What was written to an agent but not sent
    QByteArray mDisk; // The file when it was read or saved
    QString mCannotEdit; // Why, or nothing when it can be edited
    bool mMissing = false;
    bool mUnreadable = false; // For now
    bool mIsKept = true; // The state could be written
    Mode mMode = Read;
    QList<Visit> mVisits;
    int mVisit = 0;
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
    SideSplitter *mSplitter;
    QListWidget *mOutline;
    MarkdownEdit *mEdit;
    PageView *mView;
    QWidget *mFindBar;
    QLineEdit *mFindText;

    QFileSystemWatcher mWatcher;
    QTimer mCheckTimer;
    QTimer mRenderTimer;
    QTimer mSaveTimer; // Of the state
};

#endif // PAGETAB_H
