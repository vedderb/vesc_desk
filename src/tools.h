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

#ifndef TOOLS_H
#define TOOLS_H

#include <QList>
#include <QString>

// The programs that this one uses and does not bring along: where they are, and the commands that install them and log in. All
// texts and buttons about one that is missing take them from here.
namespace tools {

enum Id { Git, Claude, ClaudeChat, Codex, CodexChat, Ssh, SshServer, Windows };

struct Tool
{
    QString name;
    QString use; // What it is needed for
    QString file; // Empty when it is not installed
    QString install; // A command for the shell. Empty when nothing is known for this system.
    QString page; // About how to install it
    QString note = {}; // About the command
};
Tool tool(Id id); // Can take a moment when it is not found at once
const QList<Id> &used(); // Those that this build can use

// What the user starts in a terminal. It has a name, which is all that is sent when the terminal is on another computer.
struct Task
{
    QString command; // Empty when there is no such task
    QString about; // Only for those that install something. They are written at the prompt, and the user decides whether they run.
    bool isStart = false; // Of an agent. The others are done when their program ends.
};
Task task(const QString &name);
QString loginTask(const QString &agent);
QString installTask(Id id);

// The agents that chats and terminals can be started with
struct Agent
{
    QString id; // claude or codex, which is also the task that starts it, and the program
    QString name;
    QString adapter; // The program that connects it with the chat
    QString variable; // For the adapter, with the file of the program
    Id tool, chatTool;
};
const QList<Agent> &agents();
Agent agent(const QString &id); // Empty when there is none
QString adapterFile(const Agent &agent); // Empty when it is not there
QString adapterFolder(); // Where it is, when it is not in the PATH
QString programFile(const Agent &agent);
bool isClaudeLoggedIn(Id id, const QString &file); // Asks Claude Code, or the one in the adapter, which only says yes or no. Takes a moment.

} // namespace tools

#endif // TOOLS_H
