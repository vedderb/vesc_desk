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

#ifndef CHATPANEL_H
#define CHATPANEL_H

#include "remotelink.h"
#include <QWidget>

class ChatPage;
class QSettings;
class LowerPanel;
class PartSplitter;
class QBoxLayout;
class QStackedWidget;
class QToolButton;
class Repo;
class RepoModel;
class TabBar;

// The chats of a tab with coding agents, at the right side of the files or below beside the terminals. The panel is hidden until a
// chat is started. An agent starts when its chat is seen for the first time.
class ChatPanel : public QWidget
{
    Q_OBJECT

public:
    // The splitter has the files. The agents of a copy run on another computer.
    ChatPanel(const RepoModel *model, const QString &tab, PartSplitter *splitter, bool isCopy);
    void setLower(LowerPanel *lower); // Where they are when they are not at the right side. None while another tab uses it.
    ~ChatPanel() override;

    // Hides the panel, or asks where to show it. It is for another place, where it is always seen.
    QToolButton *button() const { return mButton; }
    void load(QSettings &settings); // When the repositories are there
    void save(QSettings &settings) const;
    void take(QSettings &settings); // Which chats there are and what is written in them, from a window on another computer

    void start(const QString &agent, const QString &repo, const QString &folder); // In a new chat, for claude or codex
    void removeRepo(const Repo *repo); // Not a chat that works
    bool isEmpty() const { return mChats.isEmpty(); }
    bool isOpen() const { return mOpen; }
    void setOpen(bool open, bool giveFocus = true); // Only with a chat in it
    void toggle(); // With the keyboard: also goes to the chat when it is open already
    void showAgain(); // With other colors or another size of the text

    struct Chat {
        ChatPage *page;
        QString repo; // Its path, empty when it is for none
        QString folder;
        QString id; // Stays the same, also in the window on another computer
    };
    const QList<Chat> &chats() const { return mChats; } // As the tabs
    QString nameOf(const Chat &chat) const; // Of its repository or folder
    bool send(ChatPage *page, const QString &text); // False when it is gone or not ready
    const Chat *find(const QString &id) const;
    void connected(); // To the other computer, also when it was before
    void tryAgain(); // Those that miss something or have no login
    QStringList working() const; // Such as "Claude in kettle"
    bool mayRestart(); // Asks when some are working, as the program that replaces this one starts them again

signals:
    void changed(); // What is saved, and which chats there are
    void started(); // By the user, who wants the agent to use this window
    void fileWanted(const QString &path, int line); // 0 for no line
    void terminalWanted(const QString &task, const QString &repo, const QString &folder); // See tools::task()
    void openWanted(); // The user chose where, and there can be no chat yet
    void closed(); // The focus has to go somewhere else
    void sendWanted(const QString &chat, MessageLink::Type type, const QByteArray &bytes); // To the computer where it runs

private:
    ChatPage *add(const QString &agent, const QString &repo, const QString &folder, const QString &session, const QString &id);
    void takeDrafts(const QSettings &settings);
    void close(int index); // Asks when it is working
    void remove(int index);
    void currentChanged();
    void updateTabs();
    void point(const ChatPage *page); // Out that it wants something, when it can not be seen
    void showAgents();
    void openLink(const Chat &chat, const QString &link);
    void openFile(const QString &path, int line); // Asks first when it is not in a repository of this tab
    int find(const ChatPage *page) const;

    void showPlaces();
    void setAtRight(bool right);
    void settle(); // In its place
    void leave(); // The place below
    void setShown(bool shown);

    const RepoModel *mModel;
    const QString mTab;
    PartSplitter *mSplitter;
    LowerPanel *mLower = nullptr;
    bool mIsCopy;
    QBoxLayout *mBar;
    QToolButton *mButton;
    TabBar *mTabs;
    QToolButton *mAdd;
    QToolButton *mSide;
    QToolButton *mHide;
    QStackedWidget *mStack;
    QList<Chat> mChats;
    bool mOpen = false;
    bool mAtRight = true;
    bool mIsGuest = false; // Of the terminals
};

#endif // CHATPANEL_H
