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

#ifndef CHATENTRIES_H
#define CHATENTRIES_H

#include "agentchat.h"
#include <QBoxLayout>
#include <QFrame>
#include <QTextBrowser>

class QLabel;
class QToolButton;

// The parts that a chat is made of, from the top to the bottom. What comes from the agent is only shown: no pictures or pages
// are loaded for it, and links open when the user clicks on them.

// Markdown, as high as it needs to be
class ChatText : public QTextBrowser
{
    Q_OBJECT

public:
    explicit ChatText(QWidget *parent = nullptr);

    void setMarkdown(const QString &text);
    void showAgain(); // With the colors and the size that all text has now
    void setMostLines(int lines) { mMostLines = lines; } // More of them are scrolled

signals:
    void linkClicked(const QString &link);

protected:
    bool event(QEvent *event) override;
    void changeEvent(QEvent *event) override;
    QVariant loadResource(int type, const QUrl &url) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void fit();

    QString mText;
    QString mPressed; // The link
    QPoint mPressedAt;
    int mMostLines = 0;
};

// One entry of the chat
class ChatEntryView : public QFrame
{
    Q_OBJECT

public:
    explicit ChatEntryView(const AgentChat::Entry &entry, QWidget *parent = nullptr);

    void setEntry(const AgentChat::Entry &entry);
    void setAsking(const QStringList &steps); // Those that wait for the user
    void showAgain();

signals:
    void linkClicked(const QString &link);
    void fileWanted(const QString &path, int line);

private:
    void setOpen(bool open);
    void updateStep();
    void updateAttached(); // Pictures and files

    AgentChat::Entry mEntry;
    bool mAsks = false;
    QBoxLayout *mLayout;
    ChatText *mText = nullptr;
    QWidget *mAttached = nullptr;
    qsizetype mAttachedCount = 0;
    // Of a step, or of what the agent thinks
    QToolButton *mHead = nullptr;
    QToolButton *mPlace = nullptr;
    QLabel *mCounts = nullptr;
    QLabel *mStatus = nullptr;
    QWidget *mMore = nullptr; // Only when it is open
};

// What a step is about, for when it is opened and for the question whether it is allowed
// A question has to show all that is allowed with it.
QWidget *makeDetails(const AgentChat::Entry &step, bool isQuestion);
QLabel *makePicture(const AgentChat::Thumbnail &picture);
QLabel *plainLabel(const QString &text, const char *name = nullptr);
void removeWidget(QWidget *widget); // Also when text is dragged out of it or it was clicked

// Beside each other, or below when there is not enough room
class ButtonRow : public QWidget
{
    Q_OBJECT

public:
    explicit ButtonRow(QWidget *parent = nullptr);
    void add(QWidget *button);
    bool isEmpty() const { return mLayout->count() == 1; } // Only the stretch
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    QBoxLayout *mLayout;
};

// Asks the user, and is gone when there is an answer
class ChatQuestion : public QFrame
{
    Q_OBJECT

public:
    ChatQuestion(const AgentChat::Question &question, const AgentChat::Entry *step, const QString &agent, QWidget *parent = nullptr);

    const QJsonValue &id() const { return mId; }

signals:
    void chosen(const QString &choice);
    void filled(const QJsonObject &fields);
    void skipped();

private:
    void addChoices(const AgentChat::Question &question, QBoxLayout *layout);
    void addForm(const AgentChat::Question &question, QBoxLayout *layout);

    QJsonValue mId;
};

#endif // CHATENTRIES_H
