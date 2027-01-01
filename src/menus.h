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

#ifndef MENUS_H
#define MENUS_H

#include <QFrame>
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

// Has the look of a menu, with anything in it. It is as large as that, and closes in the same ways.
// It can not be seen through, unless it sets WA_TranslucentBackground because it has settings that change what is behind it.
class PopupFrame : public QFrame
{
    Q_OBJECT

public:
    explicit PopupFrame(QWidget *parent);
    void popup(const QPoint &corner); // The upper left one, on the screen

protected:
    void paintEvent(QPaintEvent *event) override;
};

// What the choices after it are about. The titles of addSection() are not drawn with a style sheet.
void addMenuTitle(QMenu *menu, const QString &text, const QString &toolTip = QString());
// One of several of which one is chosen. It still has to be added to the menu.
QAction *addMenuChoice(QActionGroup *group, const QString &text, bool checked);

#endif // MENUS_H
