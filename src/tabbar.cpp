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

#include "tabbar.h"
#include "theme.h"
#include <QEvent>

void TabBar::sizeButton(int index)
{
    constexpr int size = 20; // With the margin around it in style.qss
    for (const ButtonPosition side : {LeftSide, RightSide}) {
        if (QWidget *button = tabButton(index, side)) {
            button->resize(qRound(size * textZoom()), qRound(size * textZoom()));
        }
    }
}

void TabBar::changeEvent(QEvent *event)
{
    for (int i = 0; i < count() && event->type() == QEvent::StyleChange; i++) {
        sizeButton(i);
    }
    QTabBar::changeEvent(event);
}

void TabBar::tabInserted(int index)
{
    QTabBar::tabInserted(index);
    sizeButton(index);
}
