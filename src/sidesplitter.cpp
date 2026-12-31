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

#include "sidesplitter.h"
#include "theme.h"
#include <QEvent>

SideSplitter::SideSplitter(int side, QWidget *parent) : QSplitter(parent), mSide(side), mZoom(textZoom())
{
    setHandleWidth(2);
    setChildrenCollapsible(false);
    connect(this, &QSplitter::splitterMoved, this, &SideSplitter::remember);
}

void SideSplitter::restore(const QByteArray &state)
{
    if (restoreState(state)) {
        remember();
    }
}

void SideSplitter::remember()
{
    const int side = sizes().value(0);
    if (!mAdapting && side > 0) { // It can be hidden
        mSide = side / textZoom();
        mZoom = textZoom();
    }
}

void SideSplitter::adapt()
{
    if (mZoom == textZoom() || !isVisible()) {
        return;
    }
    // The handle, and not all sizes, as those of what is hidden now would be lost
    for (int i = 1; i < count() && !widget(0)->isHidden(); i++) {
        if (!widget(i)->isHidden()) {
            mAdapting = true;
            const int wanted = qMin(qRound(mSide * textZoom()), width() / 2);
            moveSplitter(wanted, i);
            mAdapting = false;
            if (sizes().value(0) == wanted) { // Or again when what is in it has got smaller
                mZoom = textZoom();
            }
            break;
        }
    }
}

bool SideSplitter::event(QEvent *event)
{
    const bool done = QSplitter::event(event);
    if (event->type() == QEvent::LayoutRequest) { // What is in it has the new size now, and how small it can get is known
        adapt();
    }
    return done;
}

void SideSplitter::showEvent(QShowEvent *event)
{
    QSplitter::showEvent(event);
    adapt();
}
