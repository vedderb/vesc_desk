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

#ifndef TERMINALPANEL_H
#define TERMINALPANEL_H

#include "codingagents.h"
#include "filelink.h"
#include <QDeadlineTimer>
#include <QMap>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>
#include <functional>

class PartSplitter;
class QBoxLayout;
class QLabel;
class QSettings;
class QSplitter;
class QStackedWidget;
class QToolButton;
class Repo;
class RepoModel;
class Shell;
class TabBar;
class Terminal;

// Terminals at the bottom of a tab. Only a button is there until it is clicked. Then they slide up below the button, which hides
// them again. Each repository has one, and the user can add more. The shells start when they are seen for the first time.
class TerminalPanel : public QWidget
{
    Q_OBJECT

public:
    explicit TerminalPanel(const RepoModel *model, QWidget *parent = nullptr);
    ~TerminalPanel() override;

    void setSplitter(QSplitter *splitter) { mSplitter = splitter; } // That has the panel as the last one
    void load(QSettings &settings); // When the repositories are there. Without anything saved each one gets a terminal.
    void save(QSettings &settings) const;
    void keep(const QString &tab); // What runs goes on in the program that replaces this one, as they were saved

    void addRepo(const Repo *repo);
    void removeRepo(const Repo *repo); // Not when a program runs in its terminal
    void reset(); // One for each repository

    bool isOpen() const { return mOpen; }
    void setOpen(bool open, bool takeFocus = true);
    void toggle(); // With the keyboard: also goes to the terminal when it is open already
    void openAt(const Repo *repo);
    Terminal *startAgent(const QString &agent, const QString &repo, const QString &folder); // claude or codex, in a terminal that is not used
    void setTab(const QString &id) { mTab = id; } // Before load
    void colorsChanged();

    // Something else beside the terminals. Its button is beside theirs, and both are in the bar of the first one that is shown.
    void addButton(QWidget *button);
    void setGuest(QWidget *guest, QBoxLayout *bar); // nullptr takes it out, and then it needs another place
    void showGuest(bool shown);

    struct Program {
        Terminal *terminal;
        QString name; // Such as "claude"
        QString place; // The name of the tab
        bool isAgent;
    };
    QList<Program> programs() const; // That run in the shells
    bool paste(Terminal *terminal, const QString &text);
    // For agents: writes it at the prompt of a shell in this folder that nobody used yet, or in a new one. Only the user can run
    // it, so nothing here sends Enter, and the keyboard never goes there by itself. Done gets what went wrong, or nothing.
    void writeCommand(const QString &command, const QString &folder, const QString &from, const std::function<void(const QString &error)> &done);
    void cancelCommand(); // One that is not written yet
    // For a window on another computer, see RemoteHost
    struct Shared {
        Terminal *terminal;
        Shell *shell;
        QString name, program;
        QString writtenBy; // The agent that wrote what is at the prompt
    };
    QList<Shared> shared() const;
    void startShared(Terminal *terminal); // When it was not seen yet
    void noticeShown(const Terminal *terminal); // On another computer, where the user can be about to type in it
    void noticeUse(const Terminal *terminal); // The user typed in it, here or there
    Terminal *addShared(const Terminal *terminal);
    void closeShared(const Terminal *terminal, const QString &program); // Not when another program runs in it than the user knows
    Terminal *sharedFor(const QString &repo); // Any one when it is empty
    FileLink find(const Terminal *terminal, const QString &link) const; // That the program in it wrote
    bool mayEnd(const QString &question, const QStringList &chats); // Asks the user when programs run or chats work

signals:
    void changed(); // What is saved
    void programsChanged();
    void chatWanted(const QString &agent, const QString &repo, const QString &folder); // Instead of a terminal
    void agentStarted(); // By the user, who wants it to use this window
    void fileWanted(const QString &path, int line); // 0 for no line
    void guestDraggedAway();
    void closed(); // The focus has to go somewhere else

private:
    struct Page {
        Terminal *terminal;
        Shell *shell;
        QString repo; // Its path, empty when it is for none
        QString folder;
        QString program;
        AgentSession session = {}; // Of the agent that runs in it, or that goes on when it is started
        QDeadlineTimer resuming = QDeadlineTimer(0); // Until then the session stays, also when no agent is seen
        QString toRun = {}; // When the shell is there
        bool isUsed = false; // Something was typed in it, so it is not known what is at the prompt
        QString writtenBy = {}; // The agent that wrote what is at the prompt, until the user does something with it
    };

    void add(const QString &repo, const QString &folder, int at = -1);
    void point(const Terminal *terminal); // Out that it wants something, when it can not be seen
    QString folderOf(const Page &page) const; // Where it is now
    void addBeside(); // Where the current one is
    void remove(int index);
    void start(int index);
    void currentChanged();
    void updatePages();
    QString updateSession(Page &page); // The agent that runs in it now
    void openLink(const Terminal *terminal, const QString &link);
    int find(const QWidget *terminal) const;
    void showAgents();
    bool isUntouched(const Page &page) const; // The user did not type in it and nothing runs in it
    int findUntouched(const QString &folder, const QWidget *except = nullptr) const; // That was opened there. -1 when there is none.
    QString programIn(const Page &page) const; // That runs now. Empty when the shell waits for a command.
    int barHeight() const;
    bool isOnePerRepo() const;
    bool isUp() const { return mOpen || mGuestShown; }
    void updateParts(bool wasUp); // After one of them was shown or hidden
    void showParts();
    void updateInBackground(); // Without those that ended

    const RepoModel *mModel;
    QSplitter *mSplitter = nullptr;
    PartSplitter *mParts; // The terminals and the guest
    QWidget *mOwn; // The terminals with their bar
    QBoxLayout *mBar;
    QWidget *mGuest = nullptr;
    QBoxLayout *mGuestBar = nullptr;
    bool mGuestShown = false;
    QWidget *mButtons;
    QToolButton *mButton;
    QLabel *mSummary; // What runs while they can not be seen
    TabBar *mTabs;
    QToolButton *mAdd;
    QToolButton *mAgent;
    QToolButton *mReset;
    QString mTab;
    QMap<QString, QString> mInBackground; // Sessions of Claude Code from here that go on by themselves, and the names of their tabs
    QStackedWidget *mStack;
    QList<Page> mPages; // As the tabs
    QVariantAnimation mSlide;
    QTimer mTimer; // For the names of the programs
    QPointer<QTimer> mWriting; // While a command is written
    std::function<void(const QString &error)> mWritingDone;
    bool mOpen = false;
    int mHeight = 0; // When something is shown
};

#endif // TERMINALPANEL_H
