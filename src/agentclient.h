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

#ifndef AGENTCLIENT_H
#define AGENTCLIENT_H

#include <QString>
#include <QStringList>

// The part that is started from a shell. It sends the command to the window that is open and prints the answer.

// What the commands are, see main.cpp for the ones that open a window
bool isAgentCommand(const QString &name);
int runAgentCommand(const QStringList &arguments);
QString helpText(const QString &program);

// Asks the window that is open already to come forward. Returns false when there is none.
// With all it also opens the whole set of repositories again that the window is for.
bool activateOther(const QString &window, const QStringList &folders, bool all = false);

// Shared with the window
QString windowIdFor(const QString &settingsFile); // Windows with other settings are other ones
QString socketPath(const QString &window);
QString programPath(); // For the commands that others are told to run
QString shellQuoted(const QString &text);

#endif // AGENTCLIENT_H
