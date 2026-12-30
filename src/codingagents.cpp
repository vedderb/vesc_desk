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

#include "codingagents.h"
#include "agentclient.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

using namespace Qt::StringLiterals;

namespace {

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool isId(const QString &text)
{
    static const QRegularExpression id(u"\\A[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}\\z"_s);
    return id.match(text).hasMatch();
}

// Claude Code has a file for each process that runs. It is not documented, so without it the latest session of the folder is used.
QString claudeSession(qint64 process)
{
    const QString folder = qEnvironmentVariable("CLAUDE_CONFIG_DIR", QDir::homePath() + u"/.claude"_s);
    const QJsonObject file = QJsonDocument::fromJson(readFile(u"%1/sessions/%2.json"_s.arg(folder).arg(process))).object();
    // The file can be from an earlier process with the same number. When it was started is the 20th field after the name.
    const QByteArray stat = readFile(u"/proc/%1/stat"_s.arg(process));
    const QByteArray started = stat.mid(stat.lastIndexOf(')') + 2).split(' ').value(19);
    const QString expected = file.value("procStart"_L1).toString();
    return expected.isEmpty() || started.isEmpty() || expected == QString::fromLatin1(started) ? file.value("sessionId"_L1).toString() : QString();
}

// Codex has the file with its session open, and the id is at the end of the name
QString codexSession(qint64 process)
{
    const QDir folder(u"/proc/%1/fd"_s.arg(process));
    const auto files = folder.entryInfoList(QDir::Files | QDir::System);
    for (const QFileInfo &file : files) {
        const QString name = QFileInfo(file.symLinkTarget()).completeBaseName();
        if (name.startsWith("rollout-"_L1) && isId(name.right(36))) {
            return name.right(36);
        }
    }
    return QString();
}

} // namespace

bool isCodingAgent(const QString &program)
{
    static const QStringList agents{u"claude"_s, u"codex"_s, u"gemini"_s, u"aider"_s, u"opencode"_s, u"copilot"_s, u"goose"_s, u"amp"_s};
    return agents.contains(program);
}

AgentSession findAgent(qint64 process)
{
    QStringList processes{QString::number(process)};
    constexpr int most = 20;
    for (int i = 0; i < processes.size() && i < most; i++) {
        const QString folder = u"/proc/"_s + processes[i];
        const QString name = QString::fromUtf8(readFile(folder + u"/comm"_s)).trimmed();
        if (isCodingAgent(name)) {
            const qint64 number = processes[i].toLongLong();
            const QString id = name == "claude"_L1 ? claudeSession(number) : name == "codex"_L1 ? codexSession(number) : QString();
            return {name, isId(id) ? id : QString()};
        }
        processes += QString::fromLatin1(readFile(folder + u"/task/"_s + processes[i] + u"/children"_s)).split(u' ', Qt::SkipEmptyParts);
    }
    return AgentSession();
}

QString startCommand(const QString &agent)
{
    const QString guide = u"$(%1 guide)"_s.arg(shellQuoted(programPath()));
    // Codex has nothing documented that only adds to its instructions, so it is the first message
    return agent == "claude"_L1 ? u"claude --append-system-prompt \"%1\""_s.arg(guide)
                                : u"codex \"%1 Only say that you are ready.\""_s.arg(guide);
}

QString resumeCommand(const AgentSession &session)
{
    const bool known = isId(session.id);
    if (session.agent == "claude"_L1) {
        return known ? u"claude --resume "_s + session.id : u"claude --continue"_s;
    } else if (session.agent == "codex"_L1) {
        return known ? u"codex resume "_s + session.id : u"codex resume --last"_s;
    }
    return QString();
}
