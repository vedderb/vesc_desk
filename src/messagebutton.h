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

#ifndef MESSAGEBUTTON_H
#define MESSAGEBUTTON_H

#include <QPersistentModelIndex>
#include <QTimer>
#include <QToolButton>
#include <functional>

class QTreeView;

// Shows the whole message of a commit in a list. There is one for the list, on the commit under the mouse, or else on the selected one.
class MessageButton : public QToolButton
{
    Q_OBJECT

public:
    // The rows below a commit belong to it. With counts there are the added and removed lines before the age.
    MessageButton(QTreeView *tree, bool hasCounts, const std::function<bool(const QModelIndex &)> &isCommit);

    QModelIndex commit() const { return mCommit; } // The one that it is on
    QRect place(const QRect &row, const QFontMetrics &metrics) const;

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void setUnderMouse(const QPoint &pos);
    void updatePlace();

    QTreeView *mTree;
    bool mHasCounts;
    std::function<bool(const QModelIndex &)> mIsCommit;
    QPersistentModelIndex mUnderMouse, mCommit;
    QTimer mPlaceTimer;
};

#endif // MESSAGEBUTTON_H
