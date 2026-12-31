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

#include "partsplitter.h"
#include <QEvent>
#include <QTimer>

constexpr double least = 0.1;

PartSplitter::PartSplitter(double part, QWidget *parent) : QSplitter(parent), mPart(part)
{
}

void PartSplitter::setPart(double part)
{
    mPart = qBound(least, part, 1 - least);
    place();
}

void PartSplitter::place()
{
    const int all = width() - handleWidth(), right = qRound(all * mPart);
    if (count() == 2) {
        setSizes({all - right, right});
    }
}

void PartSplitter::resizeEvent(QResizeEvent *event)
{
    place();
    QSplitter::resizeEvent(event);
}

QSplitterHandle *PartSplitter::createHandle()
{
    QSplitterHandle *handle = QSplitter::createHandle();
    handle->installEventFilter(this);
    return handle;
}

bool PartSplitter::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonRelease) {
        QTimer::singleShot(0, this, &PartSplitter::released); // The handle is still busy with it
    }
    return QSplitter::eventFilter(object, event);
}

void PartSplitter::released()
{
    if (count() != 2 || widget(0)->isHidden() || widget(1)->isHidden()) {
        return;
    }
    const QList<int> both = sizes();
    if (both[0] == 0 || both[1] == 0) {
        emit draggedAway(widget(both[0] == 0 ? 0 : 1)); // It gets the part from before when it is shown again
    } else if (both[0] + both[1] > 0) {
        mPart = qBound(least, double(both[1]) / (both[0] + both[1]), 1 - least);
        emit partChanged();
    }
}
