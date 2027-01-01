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

#ifndef CHATPAGE_H
#define CHATPAGE_H

#include "agentchat.h"
#include <QPlainTextEdit>
#include <QSet>
#include <QTimer>
#include <QWidget>

class ChatEntryView;
class QBoxLayout;
class QCompleter;
class QFrame;
class QLabel;
class QPushButton;
class QScrollArea;
class QToolButton;

// Where the user writes to the agent. It gets higher with the text.
class ChatInput : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit ChatInput(QWidget *parent = nullptr);

    void setCommands(const QList<AgentChat::Choice> &commands); // To choose from after a slash
    void fit();

signals:
    void sent();
    void stopWanted();
    void pasted(const QMimeData *data); // Pictures or files

protected:
    bool canInsertFromMimeData(const QMimeData *source) const override;
    void insertFromMimeData(const QMimeData *source) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void complete();

    QCompleter *mCompleter;
    QList<AgentChat::Choice> mCommands;
};

// A chat with a coding agent: what it says and does, what it asks, and where the user writes
class ChatPage : public QWidget
{
    Q_OBJECT

public:
    explicit ChatPage(AgentChat *chat, QWidget *parent = nullptr); // Which belongs to this then

    AgentChat *chat() const { return mChat; }
    void start(); // When it is seen for the first time
    bool isBusy() const { return mChat->state() == AgentChat::Working; }
    bool send(const QString &text); // From somewhere else in the window. False when it is not ready.
    QString draft() const { return mInput->toPlainText(); }
    void setDraft(const QString &text);
    void showAgain(); // With other colors or another size of the text. A hidden one waits until it is shown.

signals:
    void changed(); // What is saved
    void linkClicked(const QString &link);
    void fileWanted(const QString &path, int line);
    void terminalWanted(const QString &task); // To install something, to log in, or instead of the chat. See tools::task().

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void makeColumnOfEntries();
    void makeInput(); // And what is around it
    void followChat();
    void sendDraft();
    void attach(const QMimeData *data);
    void attachFiles(const QStringList &files);
    bool mayAttach(const QString &file); // To a chat on another computer
    void tell(const QString &title, const QString &text);
    void updateAttached();
    void updateState();
    void updateNotice();
    void deleteEarlier(const QStringList &sessions, const QString &question);
    void updateOptions();
    void updatePlan();
    void updateQuestions();
    void updateWaiting();
    void updateWorking();
    void updateUsage();
    void showUsage();
    void updateChanged();
    void rebuild(); // All entries
    void markAsking();
    void updateLook(bool withEntries); // Those that were just made have it already
    void addView(int index);
    void showOptions(const QString &id, QToolButton *button);
    void showEarlier();
    void placeColumn();

    AgentChat *mChat;
    QString mFolder;
    ChatMessage mDraft; // The pictures and files of it

    QScrollArea *mScroll;
    QWidget *mColumn;
    QPushButton *mOlder;
    QBoxLayout *mEntries, *mQuestions, *mWaiting, *mNotice, *mInputPlace;
    QList<ChatEntryView *> mViews; // From the entry mFirst on
    int mFirst = 0;
    QString mNoticeFor; // What the notice was made for
    QSet<int> mChanged; // Entries that are not shown as they are now
    QTimer mChangedTimer;
    bool mAtEnd = true; // It stays there when more comes
    int mFromEnd = -1; // The user stays there while earlier entries come above
    bool mIsOld = false; // The look changed while it was hidden

    QToolButton *mPlan;
    QToolButton *mUsage; // Of the account
    QLabel *mTasks;
    QWidget *mAttached;
    QFrame *mBox; // The input and what belongs to it
    ChatInput *mInput;
    QToolButton *mAttach;
    QBoxLayout *mOptions;
    QLabel *mWorking, *mContext;
    QPushButton *mStop, *mSend;
    QTimer mWorkingTimer;
    QTimer mSettled;
};

#endif // CHATPAGE_H
