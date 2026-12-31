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

#ifndef CONFIG_H
#define CONFIG_H

#include <QSettings>
#include <QString>

// Where the program keeps what it remembers
QString configFolder();
QString dataFolder(); // For programs that were installed from here
QString settingsFile(); // Of the window: which tabs are open and how it looks
QSettings settings(); // What is in it

// The file with the state of the tab for a set of repositories or for a folder. A saved tab is its own.
QString stateFileFor(const QString &opened);
QString tabIdFor(const QString &stateFile); // For the commands of agents

#endif // CONFIG_H
