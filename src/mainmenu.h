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

#ifndef MAINMENU_H
#define MAINMENU_H

#include "commands.h"
#include <QAbstractButton>
#include <QFrame>

class QToolButton;

// The menu of the window: all commands in groups with their symbols and shortcuts, in two columns. It closes with a command, but
// stays open for settings, which have a switch or several buttons.
class MainMenu : public QFrame
{
    Q_OBJECT

public:
    MainMenu(const QList<Commands::Entry> &entries, const QString &note, QWidget *parent);

    void popup(const QPoint &corner); // The upper left one, on the screen

protected:
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
};

// A command in it
class MenuRow : public QAbstractButton
{
    Q_OBJECT

public:
    explicit MenuRow(const Commands::Entry &entry, QWidget *parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void updateSymbols();

    Commands::Entry mEntry;
    QList<std::pair<QToolButton *, QString>> mSymbols; // Of the buttons in the row
};

#endif // MAINMENU_H
