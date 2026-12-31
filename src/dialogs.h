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

#ifndef DIALOGS_H
#define DIALOGS_H

#include <QMessageBox>

// What comes from repositories and programs is shown as it is, also when it looks like HTML. Qt would guess what it is.

QMessageBox::StandardButton showMessage(QWidget *parent, QMessageBox::Icon icon, const QString &title, const QString &text,
                                        QMessageBox::StandardButtons buttons = QMessageBox::Ok,
                                        QMessageBox::StandardButton normal = QMessageBox::NoButton);
void warn(QWidget *parent, const QString &title, const QString &text);
bool confirm(QWidget *parent, const QString &title, const QString &question); // With Yes and No
QString plainTip(const QString &text); // For a tooltip
QString buttonText(QString text); // For a button, a menu or a tab, where & would be a shortcut
bool isInvisible(uint character); // Or it changes how the text around it looks
// With the code of what can not be seen, so that a command or a path is what it looks like. New lines and tabs stay.
QString visibleText(const QString &text);
QString askForFolder(QWidget *parent, const QString &title); // Starts where the last one was. Empty when the user cancels.

#endif // DIALOGS_H
