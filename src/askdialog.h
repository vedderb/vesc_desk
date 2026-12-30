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

#ifndef ASKDIALOG_H
#define ASKDIALOG_H

#include "agents.h"
#include <QDialog>
#include <optional>

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class ChatPage;
class ChatPanel;
class Terminal;
class TerminalPanel;

// Something that is not in a repository, such as a page
struct AskText {
    QString name; // In the list
    QString tip;
    QString text; // For the agent
};

// The user writes what they want and chooses what it is about. It goes to an agent that waits or to the clipboard.
class AskDialog : public QDialog
{
    Q_OBJECT

public:
    AskDialog(Agents *agents, TerminalPanel *terminals, ChatPanel *chats, Viewer *viewer, const QList<Location> &places, const QString &wish,
              QWidget *parent = nullptr, const QList<AskText> &texts = {});

    QString text() const; // The request without how to connect

signals:
    void sentToTerminal(); // Or to a chat
    void wishChanged(const QString &wish); // Empty when it was sent

private:
    void updateWaiting();
    void send();
    bool sendTo(int index);
    void copy();

    void markSent(const QString &to);
    void setCopied(bool copied);

    QPointer<Agents> mAgents; // Can be nullptr as the viewer, and then it can only be copied
    QPointer<TerminalPanel> mTerminals; // nullptr where there are none
    QPointer<ChatPanel> mChats;
    QList<Agents::Waiting> mWaiting; // As they are in mTo
    QList<std::function<bool(const QString &text)>> mPrograms; // Write to the chats and the terminals, as they are in the list after those
    QPointer<Viewer> mViewer;
    QPlainTextEdit *mWish;
    QListWidget *mList;
    struct Entry {
        Location location;
        std::optional<Comment> comment; // When it is one, as it was then
        QString more = {}; // What the agent is told besides where it is, or all of it without a repository
    };
    QList<Entry> mEntries; // As in the list
    QComboBox *mTo;
    QPushButton *mSend;
    QPushButton *mCopy;
    QLabel *mHint; // What to do when no agent waits, or after it was copied
    int mKnown = 0; // How many could be chosen when it was copied
    bool mCopied = false; // The user has to paste it, so the dialog stays to say that
};

#endif // ASKDIALOG_H
