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

#ifndef TERMINALPANEL_H
#define TERMINALPANEL_H

#include "codingagents.h"
#include "filelink.h"
#include "lowerpanel.h"
#include <QColor>
#include <QDeadlineTimer>
#include <QMap>
#include <QPointer>
#include <QProcessEnvironment>
#include <QTimer>
#include <functional>

class QLabel;
class QSettings;
class QToolButton;
class Repo;
class RepoModel;
class Shell;
class TabBar;
class Terminal;

// Terminals at the bottom of a tab. Each repository has one, and the user can add more. The shells start when they are seen for the
// first time.
class TerminalPanel : public LowerPanel
{
    Q_OBJECT

public:
    explicit TerminalPanel(const RepoModel *model, QWidget *parent = nullptr);
    ~TerminalPanel() override;

    void load(QSettings &settings); // When the repositories are there. Without anything saved each one gets a terminal.
    void save(QSettings &settings) const;
    void keep(const QString &tab); // What runs goes on in the program that replaces this one, as they were saved

    void addRepo(const Repo *repo);
    void removeRepo(const Repo *repo); // Not when a program runs in its terminal
    void reset(); // One for each repository

    void setOpen(bool open, bool takeFocus = true);
    void toggle(); // With the keyboard: also goes to the terminal when it is open already
    void openAt(const Repo *repo);
    void openIn(const QString &repo, const QString &folder); // A new one
    // Such as claude, or what installs it or logs in, see tools::task(). In a terminal that is not used. The environment is for a shell
    // that is started for it, as with the ones below.
    Terminal *startTask(const QString &name, const QString &repo, const QString &folder, const QProcessEnvironment &environment = {});
    void setTab(const QString &id) { mTab = id; } // Before load
    void colorsChanged();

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
        QColor color; // Of the repository that it is in now
    };
    QList<Shared> shared() const;
    void startShared(Terminal *terminal, const QProcessEnvironment &environment); // When it was not seen yet
    void noticeShown(const Terminal *terminal); // On another computer, where the user can be about to type in it
    void noticeUse(const Terminal *terminal); // The user typed in it, here or there
    Terminal *addShared(const Terminal *terminal, const QProcessEnvironment &environment);
    void closeShared(const Terminal *terminal, const QString &program); // Not when another program runs in it than the user knows
    void moveShared(const Terminal *terminal, const Terminal *before); // Or to the end without one
    bool isOnePerRepo() const;
    // Closes the others when the user knows what runs in them, which is the result otherwise. One that is good stays, and what runs
    // in the one that stays is told too when it is not.
    QString closeOthers(const QString &known, const std::function<bool(const Shell *shell)> &isGood = {});
    bool isIdle(const Terminal *terminal) const;
    QString runningIn(const Terminal *terminal) const; // Also in the background
    void renew(const Terminal *terminal, const QProcessEnvironment &environment); // Empty, with a new shell in the same folder
    Terminal *sharedFor(const QString &repo, const QProcessEnvironment &environment); // Any one when it is empty
    Terminal *addIn(const QString &repo, const QString &folder, const QProcessEnvironment &environment = {});
    FileLink find(const Terminal *terminal, const QString &link) const; // That the program in it wrote
    QString endQuestion(const QString &question, const QStringList &chats); // When programs run or chats work, and empty otherwise

signals:
    void changed(); // What is saved
    void programsChanged();
    void chatWanted(const QString &agent, const QString &repo, const QString &folder); // Instead of a terminal
    void agentStarted(); // By the user, who wants it to use this window
    void taskEnded(); // Something can be installed or logged in now
    void fileWanted(const QString &path, int line); // 0 for no line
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
        bool isForTask = false; // See taskEnded()
        bool isTyped = false; // By the user, before a command that was asked for could be written
    };

    void add(const QString &repo, const QString &folder, int at = -1, const QProcessEnvironment &environment = {});
    Shell *makeShell(Terminal *terminal, const QProcessEnvironment &environment);
    void point(const Terminal *terminal); // Out that it wants something, when it can not be seen
    QString folderOf(const Page &page) const; // Where it is now
    void addBeside(); // Where the current one is
    void remove(int index);
    void start(int index);
    QTimer *whenQuiet(int index, bool isNew, const std::function<void()> &then); // The shell has written its prompt
    void currentChanged();
    void updatePages();
    QString updateSession(Page &page); // The agent that runs in it now
    void openLink(const Terminal *terminal, const QString &link);
    int find(const QWidget *terminal) const;
    void showAgents();
    bool isUntouched(const Page &page) const; // The user did not type in it and nothing runs in it
    int findUntouched(const QString &folder, const QWidget *except = nullptr) const; // That was opened there. -1 when there is none.
    QString programIn(const Page &page) const; // That runs now. Empty when the shell waits for a command.
    void updateInBackground(); // Without those that ended

    const RepoModel *mModel;
    QLabel *mSummary; // What runs while they can not be seen
    TabBar *mTabs;
    QToolButton *mAdd;
    QToolButton *mAgent;
    QToolButton *mHelp;
    QToolButton *mReset;
    QString mTab;
    QMap<QString, QString> mInBackground; // Sessions of Claude Code from here that go on by themselves, and the names of their tabs
    QList<Page> mPages; // As the tabs
    QTimer mTimer; // For the names of the programs
    QPointer<QTimer> mWriting; // While a command is written
    std::function<void(const QString &error)> mWritingDone;
};

#endif // TERMINALPANEL_H
