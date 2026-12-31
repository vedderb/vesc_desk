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

#ifndef ACTIONLOG_H
#define ACTIONLOG_H

#include <QJsonObject>
#include <QString>

// What the user searches for, opens and uses, to find out what can be better, such as a search that has the wrong things
// first. It is only written to files on this computer, one for each time that the program runs, with one JSON object in
// each line. What the user writes to agents is not in it.
namespace ActionLog {

QString folder();
void start(); // A new file, when there is something to write
bool isEnabled();
void setEnabled(bool enabled);
void add(const QString &action, const QJsonObject &details = QJsonObject());

struct Size { int count = 0; qint64 bytes = 0; };
Size size(); // Of all files
void clear();

// The searches that did not find the right thing at once, for who works on the search
QString searchReport();

} // namespace ActionLog

#endif // ACTIONLOG_H
