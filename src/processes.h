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

#ifndef PROCESSES_H
#define PROCESSES_H

#include <QList>
#include <QStringList>

// What the programs in the terminals do. This is in files in /proc on Linux, and macOS has functions for it. All of it is empty when
// the process is gone or belongs to another user.
namespace processes {

QString name(qint64 process); // Of the script when it is one
QStringList arguments(qint64 process); // With the program as the first one
QString folder(qint64 process); // Where it is now
QList<qint64> children(qint64 process);
QString startTime(qint64 process); // As Claude Code writes it. Not known on macOS.
QStringList openFiles(qint64 process); // Not known on macOS

} // namespace processes

#endif // PROCESSES_H
