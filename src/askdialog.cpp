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

#include "askdialog.h"
#include "actionlog.h"
#include "diffview.h"
#include "dialogs.h"
#include "chatpanel.h"
#include "terminalpanel.h"
#include "theme.h"
#ifdef HAS_TERMINAL
#include "chatpage.h"
#include "terminal.h"
#endif
#include <QClipboard>
#include <QComboBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

AskDialog::AskDialog(Agents *agents, TerminalPanel *terminals, ChatPanel *chats, Viewer *viewer, const QList<Location> &places, const QString &wish,
                     QWidget *parent, const QList<AskText> &texts)
    : QDialog(parent), mAgents(agents), mTerminals(terminals), mChats(chats), mViewer(viewer)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Ask an Agent"));
    mWish = new QPlainTextEdit;
    mWish->setObjectName(u"wish"_s);
    mWish->setPlaceholderText(tr("What do you want?"));
    mWish->setTabChangesFocus(true);
    mList = new QListWidget;
    mList->setIconSize(QSize(10, 10));
    mTo = new QComboBox;
    mTo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    mTo->setPlaceholderText(tr("Choose an agent")); // When the one that was chosen is gone
    mSend = new QPushButton(tr("Send"));
    mSend->setToolTip(tr("Send it to the agent that is chosen at the left"));
    mCopy = new QPushButton;
    mHint = new QLabel;
    mHint->setObjectName(u"askHint"_s);
    mHint->setTextFormat(Qt::PlainText);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(5);
    layout->addWidget(mWish, 2);
    layout->addWidget(new QLabel(tr("It is about:")));
    layout->addWidget(mList, 2);
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(mHint, 1);
    bottom->addWidget(mTo, 1);
    bottom->addWidget(mSend);
    bottom->addSpacing(12);
    bottom->addWidget(mCopy);
    layout->addLayout(bottom);
    resize(620, 380);

    auto add = [this](const Location &location, const QString &note, bool checked, const std::optional<Comment> &comment = {}, const QString &more = {}) {
        const QString name = (location.path.isEmpty() ? tr("All changes") : location.path) + rangeText(location);
        auto *item = new QListWidgetItem(colorIcon(location.repo->color()), name + u"  –  "_s + location.repo->name()
                                         + (note.isEmpty() ? QString() : u"  –  "_s + note), mList);
        item->setToolTip(plainTip(location.repo->place()));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        mEntries.append({location, comment, more});
    };
    for (const AskText &text : texts) {
        auto *item = new QListWidgetItem(text.name, mList);
        item->setToolTip(plainTip(text.tip));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        mEntries.append({{}, {}, text.text});
    }
    bool hasComments = false;
    const QList<Comment> comments = viewer ? viewer->comments() : QList<Comment>();
    for (const Comment &comment : comments) {
        if (!comment.sent) {
            add(comment.location, tr("your comment: %1").arg(comment.text.section(u'\n', 0, 0)), texts.isEmpty(), comment);
            hasComments = texts.isEmpty();
        }
    }
    if (hasComments) {
        mWish->setPlaceholderText(tr("Anything about all of it? This can be empty."));
    }
    Location current = viewer ? viewer->current() : Location();
    if (current.repo) {
        const DiffView::Selection selected = viewer->selectedView()->selection();
        if (viewer->selectedView()->textCursor().hasSelection() && !selected.code.isEmpty()) {
            Location lines = current;
            lines.path = selected.file.isEmpty() ? current.path : selected.file;
            lines.firstLine = selected.firstLine;
            lines.lastLine = selected.lastLine;
            constexpr qsizetype most = 8000;
            const QString code = selected.code.size() > most ? selected.code.left(most) + u"\n…"_s : selected.code;
            add(lines, tr("selected lines"), texts.isEmpty(), {}, u"  the lines:\n"_s + codeBlock(code));
        }
        current.firstLine = current.lastLine = 0;
        const auto visible = viewer->view()->visibleNumbers();
        add(current, texts.isEmpty() ? tr("shown now") : tr("open in the viewer"), texts.isEmpty(), {}, current.path.isEmpty() || visible.first <= 0 ? QString()
            : u"  I see the lines %1 to %2\n"_s.arg(visible.first).arg(visible.second));
        const QList<Location> tabs = viewer->openTabs();
        for (Location tab : tabs) {
            tab.firstLine = tab.lastLine = 0;
            if (!tab.isSameFile(current)) {
                add(tab, tr("open in a tab"), false);
            }
        }
        if (!current.path.isEmpty()) {
            add({current.repo}, QString(), false);
        }
    }
    for (const Location &place : places) {
        if (place.repo) {
            add(place, tr("shown by an agent"), false);
        }
    }

    mWish->setPlainText(wish);
    mWish->moveCursor(QTextCursor::End);
    connect(mWish, &QPlainTextEdit::textChanged, this, [this]() {
        emit wishChanged(mWish->toPlainText());
        setCopied(false);
    });
    connect(mList, &QListWidget::itemChanged, this, [this]() { setCopied(false); });
    connect(this, &QDialog::accepted, this, [this]() { emit wishChanged(QString()); });
    connect(mTo, &QComboBox::currentIndexChanged, this, [this](int index) { mSend->setEnabled(index >= 0 && !mIsSending); });
    connect(mSend, &QPushButton::clicked, this, &AskDialog::send);
    connect(mCopy, &QPushButton::clicked, this, &AskDialog::copy);
    if (agents) {
        connect(agents, &Agents::changed, this, &AskDialog::updateWaiting);
    }
#ifdef HAS_TERMINAL
    if (terminals) {
        connect(terminals, &TerminalPanel::programsChanged, this, &AskDialog::updateWaiting);
    }
    if (chats) {
        connect(chats, &ChatPanel::changed, this, &AskDialog::updateWaiting);
    }
#endif
    auto *enter = new QShortcut(Qt::CTRL | Qt::Key_Return, this);
    connect(enter, &QShortcut::activated, this, [this]() { mCopied || mTo->count() == 0 ? copy() : send(); });
    setCopied(false);
    mWish->setFocus();
}

void AskDialog::updateWaiting()
{
    const bool wasEmpty = mTo->count() == 0;
    const QVariant before = mTo->currentData();
    mTo->clear();
    mTargets.clear();
    const auto add = [this](const QString &name, const QVariant &data, const QString &tip, const Send &send) {
        mTo->addItem(name, data);
        mTo->setItemData(mTo->count() - 1, tip, Qt::ToolTipRole);
        mTargets.append(send);
    };
    const QString terminalTip = tr("It is written there, and you press Enter");
    const auto addWaiting = [&](bool inTerminals) {
        for (const Agents::Waiting &waiting : mAgents ? mAgents->waiting() : QList<Agents::Waiting>()) {
            if (waiting.isInTerminal == inTerminals) {
                add(waiting.name, waiting.id, inTerminals ? terminalTip : plainTip(waiting.folder), [this, waiting](const QString &text, const Agents::Done &done) {
                    if (mAgents) {
                        mAgents->send(waiting, text, done);
                    } else {
                        done(Agents::NotTaken);
                    }
                });
            }
        }
    };
    addWaiting(false);
#ifdef HAS_TERMINAL
    const auto addProgram = [&](const QString &name, const QString &tip, const std::function<bool(const QString &text)> &write) {
        add(name, name, tip, [this, write](const QString &text, const Agents::Done &done) {
            const bool isThere = write(text.trimmed());
            if (isThere) {
                emit sentToTerminal();
            }
            done(isThere ? Agents::Taken : Agents::NotTaken);
        });
    };
    for (const ChatPanel::Chat &chat : mChats ? mChats->chats() : QList<ChatPanel::Chat>()) {
        addProgram(tr("%1 in the chat %2").arg(chat.page->chat()->name(), mChats->nameOf(chat)), tr("It is sent there"),
                   [this, page = QPointer<ChatPage>(chat.page)](const QString &text) { return mChats && page && mChats->send(page, text); });
    }
    addWaiting(true);
    for (const TerminalPanel::Program &program : mTerminals ? mTerminals->programs() : QList<TerminalPanel::Program>()) {
        if (program.isAgent) {
            addProgram(tr("%1 in the terminal %2").arg(program.name, program.place), terminalTip,
                       [this, terminal = QPointer<Terminal>(program.terminal)](const QString &text) { return mTerminals && terminal && mTerminals->paste(terminal, text); });
        }
    }
#endif
    mTo->setCurrentIndex(wasEmpty ? 0 : mTo->findData(before)); // None when it is gone, as another one can be about something else
    if (mCopied && mTo->count() > mKnown) {
        mHint->setText(tr("An agent is connected now."));
        mHint->setToolTip(QString());
    }
    if (!mCopied) {
        mHint->setText(mAgents && !mAgents->allowed() ? tr("Agents is off in this tab. Turn it on, or copy this and paste it into an agent.")
                       : tr("No agent is connected. Copy this and paste it into Claude Code, Codex or another one."));
    }
    const bool any = mTo->count() > 0 && !mCopied;
    mHint->setVisible(!any);
    mTo->setVisible(any);
    mSend->setVisible(any);
    mSend->setEnabled(mTo->currentIndex() >= 0 && !mIsSending);
    (any ? mSend : mCopy)->setDefault(true);
}

QString AskDialog::text() const
{
    QString text = mWish->toPlainText().trimmed();
    text += (text.isEmpty() ? u""_s : u"\n\n"_s);
    QString about, comments, others;
    int number = 0;
    for (qsizetype i = 0; i < mEntries.size(); i++) {
        const Entry &entry = mEntries[i];
        if (mList->item(int(i))->checkState() != Qt::Checked) {
            continue;
        } else if (!entry.location.repo) { // Or it was removed meanwhile
            others += entry.comment ? QString() : entry.more;
        } else if (!entry.comment) {
            about += Agents::describe(entry.location) + entry.more;
        } else {
            comments += u"\nComment %1\n%2  the lines:\n%3%4\n"_s.arg(QString::number(++number), Agents::describe(entry.location),
                                                                    codeBlock(entry.comment->code), entry.comment->text);
        }
    }
    text += others;
    if (!about.isEmpty()) {
        text += u"This is about what I have open in RepoWatch, a window that shows the changes in git repositories:\n"_s + about;
    }
    if (!comments.isEmpty()) {
        text += u"I have comments on these lines. The files can have changed since, so look for the lines when the numbers do not "
                "fit.\n"_s + comments;
    }
    return text;
}

// The comments stay in the list, in case that they are needed again
void AskDialog::setCopied(bool copied)
{
    mCopied = copied;
    if (copied) {
        mHint->setText(tr("Copied, but not sent yet. Paste it into your agent."));
        mHint->setToolTip(tr("It is in the clipboard. In a terminal Ctrl+Shift+V pastes it."));
        mCopy->setText(tr("Close"));
        mCopy->setToolTip(QString());
    } else {
        mHint->setToolTip(tr("What you paste tells it what you want and how to connect. When it has done that, "
                             "it is listed here and you can send to it without copying."));
        mCopy->setText(tr("Copy for an Agent"));
        mCopy->setToolTip(tr("Copies this with how to connect to this window, for any agent. This also turns on Agents."));
    }
    setStyleProperty(mHint, "marked", copied);
    updateWaiting();
}

void AskDialog::markSent(const QString &to)
{
    int checked = 0;
    for (int i = 0; i < mList->count(); i++) {
        checked += mList->item(i)->checkState() == Qt::Checked;
    }
    ActionLog::add(u"send"_s, {{u"to"_s, to}, {u"places"_s, checked}, {u"letters"_s, text().size()}});
    if (!mViewer) {
        return;
    }
    QList<Comment> comments = mViewer->comments();
    for (qsizetype i = 0; i < mEntries.size(); i++) {
        const std::optional<Comment> &sent = mEntries[i].comment;
        if (sent && mList->item(int(i))->checkState() == Qt::Checked) {
            // They can have been changed or removed meanwhile
            const auto same = std::find_if(comments.begin(), comments.end(), [&](const Comment &comment) {
                return !comment.sent && comment.text == sent->text && comment.code == sent->code && comment.location.repo == sent->location.repo
                       && comment.location.path == sent->location.path;
            });
            if (same != comments.end()) {
                same->sent = true;
            }
        }
    }
    mViewer->setComments(comments);
}

void AskDialog::send()
{
    const QString name = mTo->currentText();
    const Send send = mTargets.value(mTo->currentIndex());
    if (!send || mIsSending) {
        return;
    }
    mIsSending = true;
    mSend->setEnabled(false);
    send(text(), [guarded = QPointer<AskDialog>(this), name](Agents::Result result) {
        if (!guarded) {
            return;
        }
        guarded->mIsSending = false;
        if (result == Agents::Taken) {
            guarded->markSent(name);
            guarded->accept();
            return;
        }
        guarded->updateWaiting();
        guarded->mHint->setText(result == Agents::NotKnown ? tr("It is not known if %1 got it").arg(name) : tr("%1 did not take it").arg(name));
        guarded->mHint->setToolTip(result == Agents::NotKnown ? tr("The connection was lost just then. Look at what it does before you send it again.")
                                   : tr("It ended, or it can not take several lines now. Choose another one, or try again."));
        guarded->mHint->show();
    });
}

void AskDialog::copy()
{
    if (mCopied) {
        accept();
        return;
    }
    if (mAgents) {
        mAgents->setAllowed(true);
    }
    QGuiApplication::clipboard()->setText(mAgents ? text() + u'\n' + mAgents->connectText() : text());
    markSent(u"clipboard"_s);
    mKnown = mTo->count();
    setCopied(true);
}
