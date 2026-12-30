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

#include "comments.h"
#include "messages.h"
#include "theme.h"
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <algorithm>

using namespace Qt::StringLiterals;

QString rangeText(const Location &location)
{
    if (location.firstLine <= 0) {
        return QString();
    }
    return u":%1"_s.arg(location.firstLine)
           + (location.lastLine > location.firstLine ? u"-%1"_s.arg(location.lastLine) : QString());
}

CommentBox::CommentBox(QWidget *parent) : QFrame(parent)
{
    setObjectName(u"commentBox"_s);
    mPlace = new QLabel;
    mPlace->setObjectName(u"hint"_s);
    mPlace->setTextFormat(Qt::PlainText);
    mText = new QPlainTextEdit;
    mText->setObjectName(u"wish"_s);
    mText->setPlaceholderText(tr("What about these lines? Enter adds it, Shift+Enter is a new line"));
    mText->setTabChangesFocus(true);
    mText->installEventFilter(this);
    auto *cancel = new QPushButton(tr("Cancel"));
    cancel->setToolTip(tr("Close this without a comment (Esc)"));
    auto *add = new QPushButton(tr("Add"));
    add->setToolTip(tr("Add it to the comments at the left, to send them all at once (Enter)"));
    add->setProperty("primary", true);

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(4);
    buttons->addWidget(mPlace, 1);
    buttons->addWidget(cancel);
    buttons->addWidget(add);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 5);
    layout->setSpacing(4);
    layout->addWidget(mText);
    layout->addLayout(buttons);
    hide();

    connect(cancel, &QPushButton::clicked, this, &QWidget::hide);
    connect(add, &QPushButton::clicked, this, &CommentBox::add);
}

void CommentBox::start(const Comment &comment, const QRect &lines)
{
    mComment = comment;
    mPlace->setText(comment.location.path.section(u'/', -1) + rangeText(comment.location));
    mText->setPlainText(comment.text);
    mText->moveCursor(QTextCursor::End);
    place(lines);
    show();
    raise();
    mText->setFocus();
}

void CommentBox::place(const QRect &lines)
{
    resize(std::min(qRound(520 * textZoom()), parentWidget()->width() - 20), qRound(118 * textZoom()));
    // Below them, or above them at the end of the window
    const int lowest = parentWidget()->height() - height() - 6;
    const int y = lines.bottom() + 4 <= lowest ? lines.bottom() + 4 : lines.top() - height() - 4;
    move(lines.left() + 4, std::clamp(y, 4, std::max(4, lowest)));
}

void CommentBox::add()
{
    mComment.text = mText->toPlainText().trimmed();
    if (!mComment.text.isEmpty()) {
        hide();
        emit done();
    }
}

bool CommentBox::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Escape) {
            hide();
            return true;
        } else if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && !(key->modifiers() & Qt::ShiftModifier)) {
            add();
            return true;
        }
    }
    return QFrame::eventFilter(object, event);
}

CommentPanel::CommentPanel(QWidget *parent) : QWidget(parent)
{
    mTitle = new QLabel;
    mTitle->setObjectName(u"commentsTitle"_s);
    mList = new QListWidget;
    mList->setObjectName(u"comments"_s);
    mList->setIconSize(QSize(10, 10));
    mList->setWordWrap(true);
    mList->setToolTip(tr("Click to go there, double-click to edit, right-click to remove"));
    mList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mList->setContextMenuPolicy(Qt::CustomContextMenu);
    mSend = new QPushButton(tr("Send…"));
    mSend->setProperty("primary", true);
    mSend->setToolTip(tr("Send the comments to an agent, or copy them for one (Ctrl+Return)"));
    auto *clear = new QPushButton(tr("Clear"));
    clear->setToolTip(tr("Remove all comments"));

    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(4, 2, 4, 3);
    buttons->setSpacing(4);
    buttons->addWidget(mSend);
    buttons->addStretch();
    buttons->addWidget(clear);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(mTitle);
    layout->addWidget(mList, 1);
    layout->addLayout(buttons);
    hide();

    connect(mSend, &QPushButton::clicked, this, &CommentPanel::sendWanted);
    connect(clear, &QPushButton::clicked, this, &CommentPanel::cleared);
    connect(mList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) { emit opened(mList->row(item)); });
    connect(mList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) { emit editWanted(mList->row(item)); });
    connect(mList, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int index = mList->row(mList->itemAt(pos));
        if (index >= 0) {
            auto *menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction(tr("Edit…"), this, [this, index]() { emit editWanted(index); });
            menu->addAction(tr("Remove"), this, [this, index]() { emit removed(index); });
            menu->popup(mList->viewport()->mapToGlobal(pos));
        }
    });
}

void CommentPanel::setComments(const QList<Comment> &comments)
{
    const int row = mList->currentRow();
    int unsent = 0;
    mList->clear();
    for (const Comment &comment : comments) {
        const Location &location = comment.location;
        unsent += !comment.sent;
        auto *item = new QListWidgetItem(location.repo ? colorIcon(location.repo->color()) : QIcon(),
                                         (comment.sent ? u"✓ "_s : QString()) + location.path.section(u'/', -1)
                                         + rangeText(location) + u'\n' + comment.text, mList);
        item->setToolTip(plainTip(location.path + (comment.sent ? u'\n' + tr("This was sent") : QString())));
        if (comment.sent) {
            item->setForeground(colors().muted);
        }
    }
    mList->setCurrentRow(std::min(row, int(comments.size()) - 1));
    mTitle->setText(unsent == 0 ? tr("Comments that were sent") : unsent == 1 ? tr("1 comment to send")
                                                                              : tr("%1 comments to send").arg(unsent));
    mSend->setEnabled(unsent > 0);
    setVisible(!comments.isEmpty());
}
