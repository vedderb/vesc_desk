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

#include "messagebutton.h"
#include "repomodel.h"
#include "symbols.h"
#include <QCursor>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTreeView>

using namespace Qt::StringLiterals;

MessageButton::MessageButton(QTreeView *tree, bool hasCounts, const std::function<bool(const QModelIndex &)> &isCommit)
    : QToolButton(tree->viewport()), mTree(tree), mHasCounts(hasCounts), mIsCommit(isCommit)
{
    setObjectName(u"rowButton"_s);
    setIcon(symbolIcon(u"page"_s));
    setAutoRaise(true);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setToolTip(tr("Show the whole message"));
    setAccessibleName(tr("Show Message"));
    hide();
    installEventFilter(this);
    mTree->viewport()->installEventFilter(this);

    // When the rows have their places
    mPlaceTimer.setSingleShot(true);
    connect(&mPlaceTimer, &QTimer::timeout, this, &MessageButton::updatePlace);
    const auto placeSoon = [this]() { mPlaceTimer.start(0); };
    connect(mTree->model(), &QAbstractItemModel::modelReset, this, placeSoon);
    connect(mTree->model(), &QAbstractItemModel::rowsInserted, this, placeSoon);
    connect(mTree->model(), &QAbstractItemModel::rowsRemoved, this, placeSoon);
    connect(mTree, &QTreeView::expanded, this, placeSoon);
    connect(mTree, &QTreeView::collapsed, this, placeSoon);
    connect(mTree->selectionModel(), &QItemSelectionModel::selectionChanged, this, placeSoon);
    connect(mTree->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        if (mUnderMouse.isValid()) {
            setUnderMouse(mTree->viewport()->mapFromGlobal(QCursor::pos()));
        }
        updatePlace();
    });
}

QRect MessageButton::place(const QRect &row, const QFontMetrics &metrics) const
{
    // As in RowPainter
    const int age = metrics.horizontalAdvance(u"000 min"_s), counts = mHasCounts ? 2 * metrics.horizontalAdvance(u"−0000 "_s) : 0;
    return {row.right() - rowMargin - age - counts - row.height(), row.top(), row.height(), row.height()};
}

bool MessageButton::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::MouseMove && object == mTree->viewport()) {
        setUnderMouse(static_cast<QMouseEvent *>(event)->pos());
    } else if (event->type() == QEvent::Leave) {
        setUnderMouse(mTree->viewport()->mapFromGlobal(QCursor::pos())); // It can be on the button now
    } else if (event->type() == QEvent::Resize && object == mTree->viewport()) {
        mPlaceTimer.start(0);
    }
    return QToolButton::eventFilter(object, event);
}

void MessageButton::setUnderMouse(const QPoint &pos)
{
    const QModelIndex index = mTree->viewport()->rect().contains(pos) ? mTree->indexAt(pos) : QModelIndex();
    if (index != mUnderMouse) {
        mUnderMouse = index;
        updatePlace();
    }
}

void MessageButton::updatePlace()
{
    const QModelIndex index = mUnderMouse.isValid() ? QModelIndex(mUnderMouse) : mTree->currentIndex();
    const QModelIndex commit = index.parent().isValid() ? index.parent() : index;
    mCommit = commit.isValid() && mIsCommit(commit) ? commit : QModelIndex();
    const QRect row = mTree->visualRect(mCommit);
    if (row.isValid()) {
        setGeometry(place(row, mTree->fontMetrics()));
    }
    setVisible(row.isValid());
    mTree->viewport()->update();
}
