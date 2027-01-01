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

#ifndef CODINGAGENTS_H
#define CODINGAGENTS_H

#include <QSet>
#include <QString>

// The coding agents that run in terminals, and how their sessions go on after they were ended
struct AgentSession {
    QString agent; // The name of the program, such as "claude"
    QString id; // Empty when it is not known which one it was

    bool operator==(const AgentSession &) const = default;
};

bool isCodingAgent(const QString &program);
// To start claude or codex in a shell, with what it has to know about the window that it runs in. See guideText().
QString startCommand(const QString &agent);
// The agent that runs as this process or was started by it, such as by node. Empty when there is none. A conversation can go on
// in another session than the one that the agent was started with, for which it matters what this said before.
AgentSession findAgent(qint64 process, const AgentSession &before = {});
QString claudeFolder(); // Where Claude Code keeps its settings and conversations
QSet<QString> openSessions(); // Of Claude Code, in all programs that run it now
bool canBeFromClaudeApp(const QString &id); // The desktop app has its own list with these, but they are in the same folder
bool runsInBackground(const QString &id); // A session of Claude Code that goes on without a terminal
// To go on with it in a shell in the same folder. Empty when that is not possible. The session can be from a file that anybody
// made, so nothing of it is in the command that is not checked.
QString resumeCommand(const AgentSession &session);

#endif // CODINGAGENTS_H
