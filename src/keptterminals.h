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

#ifndef KEPTTERMINALS_H
#define KEPTTERMINALS_H

#include <QByteArray>
#include <QString>

// Terminals that go on when this program is replaced by a newer one. It gets the same process number, so that the shells still
// belong to it, and it gets the open terminals. Nothing else has them: when the new one does not take them, or does not even start,
// they are closed by the system, and the shells end as with any other terminal.
struct KeptTerminal {
    QString tab; // The file with its state
    int index = 0; // In that tab
    int file = -1; // Our end of the pseudo terminal
    qint64 process = 0; // The shell
    QString folder;
    QByteArray toWrite; // That the program did not read yet
    QByteArray screen; // From Terminal::save()
};

void keepTerminal(const KeptTerminal &terminal);
void replaceProgram(const QString &path); // With all that were kept. Only returns when that fails.

void receiveKeptTerminals(); // At the start
KeptTerminal takeKeptTerminal(const QString &tab, int index); // Without a file when there is none
void endKeptTerminals(); // Those that nobody took

#endif // KEPTTERMINALS_H
