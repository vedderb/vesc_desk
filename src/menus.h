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

#ifndef MENUS_H
#define MENUS_H

#include <QString>

class QAction;
class QActionGroup;
class QMenu;
class QWidget;

// What all menus have in common: they stay open when something is switched on or chosen in them, so that more can be changed, and
// what is behind them can be seen a bit. A command, Escape or a click beside them closes them. Needed once.
void setUpMenus();

QMenu *makeMenu(QWidget *parent, const QString &name = {}); // Removes itself when it is closed
void popupBelow(QMenu *menu, const QWidget *button);

// What the choices after it are about. The titles of addSection() are not drawn with a style sheet.
void addMenuTitle(QMenu *menu, const QString &text, const QString &toolTip = QString());
// One of several of which one is chosen. It still has to be added to the menu.
QAction *addMenuChoice(QActionGroup *group, const QString &text, bool checked);

#endif // MENUS_H
