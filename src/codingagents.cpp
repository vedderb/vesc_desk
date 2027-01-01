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

#include "codingagents.h"
#include "agentclient.h"
#include "processes.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

using namespace Qt::StringLiterals;

QString claudeFolder()
{
    return qEnvironmentVariable("CLAUDE_CONFIG_DIR", QDir::homePath() + u"/.claude"_s);
}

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

// ---- Claude Code ----
// It has a file for each process that runs a session, which is not documented. Without them the latest session of the folder is
// used. With /background, or the left arrow, the conversation goes on as a copy with another ID in a process that does not end
// with the terminal, and the one in the terminal only shows it.

// Empty when it does not run
QJsonObject claudeProcess(qint64 process)
{
    if (processes::name(process).isEmpty()) {
        return QJsonObject();
    }
    const QJsonObject file = QJsonDocument::fromJson(readFile(u"%1/sessions/%2.json"_s.arg(claudeFolder()).arg(process))).object();
    // The file can be from an earlier process with the same number
    const QString started = processes::startTime(process);
    const QString expected = file.value("procStart"_L1).toString();
    return started.isEmpty() || expected.isEmpty() || expected == started ? file : QJsonObject();
}

QList<QJsonObject> claudeProcesses()
{
    QList<QJsonObject> list;
    const QStringList files = QDir(claudeFolder() + u"/sessions"_s).entryList({u"*.json"_s}, QDir::Files);
    for (const QString &file : files) {
        const QJsonObject process = claudeProcess(file.chopped(5).toLongLong());
        if (!process.isEmpty()) {
            list.append(process);
        }
    }
    return list;
}

QList<QJsonObject> claudeInBackground()
{
    QList<QJsonObject> list = claudeProcesses();
    list.removeIf([](const QJsonObject &process) { return process.value("kind"_L1).toString() != "bg"_L1; });
    return list;
}

QString claudeConversation(const QString &id)
{
    const QDir projects(claudeFolder() + u"/projects"_s);
    const QStringList folders = projects.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &folder : folders) {
        const QString path = projects.filePath(folder + u'/' + id + u".jsonl"_s);
        if (QFileInfo::exists(path)) {
            return path;
        }
    }
    return QString();
}

// A conversation says at its start from which ones it was copied
bool isCopyOf(const QString &id, const QString &original)
{
    constexpr int most = 64 * 1024;
    QFile file(claudeConversation(id));
    if (id == original || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QList<QByteArray> lines = file.read(most).split('\n');
    for (const QByteArray &line : lines) {
        const QJsonObject object = line.contains("\"derived-from\"") ? QJsonDocument::fromJson(line).object() : QJsonObject();
        const QJsonArray sessions = object.value("sessions"_L1).toArray();
        if (std::any_of(sessions.cbegin(), sessions.cend(), [&](const QJsonValue &from) {
                return from["via"_L1].toString() == "fork"_L1 && from["id"_L1].toString() == original;
            })) {
            return true;
        }
    }
    return false;
}

QString claudeSession(qint64 process, const QString &before)
{
    const QList<QJsonObject> background = claudeInBackground();
    const QJsonObject own = claudeProcess(process);
    if (own.isEmpty()) {
        // It only shows a session in the background, and was started with the ID of it or the first part of that
        const QStringList arguments = processes::arguments(process);
        const QString wanted = arguments.value(arguments.indexOf(arguments.contains(u"attach"_s) ? u"attach"_s : u"--resume"_s) + 1);
        for (const QJsonObject &other : background) {
            const QString id = other.value("sessionId"_L1).toString();
            if (wanted.size() >= 8 && id.startsWith(wanted)) {
                return id;
            }
        }
        return wanted;
    }

    const QString id = own.value("sessionId"_L1).toString();
    double lastUsed = 0;
    for (const QJsonObject &other : background) {
        const QString copy = other.value("sessionId"_L1).toString();
        if (!other.value("unwatched"_L1).toBool() && isCopyOf(copy, id)) {
            return copy;
        } else if (copy == before) {
            lastUsed = qMax(other.value("promptedAt"_L1).toDouble(), other.value("startedAt"_L1).toDouble());
        }
    }
    // The list of sessions can be shown now. Then it is still the copy, when nothing was written in the first one since.
    if (!before.isEmpty() && isCopyOf(before, id)) {
        lastUsed = lastUsed > 0 ? lastUsed : double(QFileInfo(claudeConversation(before)).lastModified().toMSecsSinceEpoch());
        return own.value("promptedAt"_L1).toDouble() <= lastUsed ? before : id;
    }
    return id;
}

// ---- Codex ----

// Codex has the file with its session open, and the id is at the end of the name
QString codexSession(qint64 process)
{
    for (const QString &file : processes::openFiles(process)) {
        const QString name = QFileInfo(file).completeBaseName();
        if (name.startsWith("rollout-"_L1) && isId(name.right(36))) {
            return name.right(36);
        }
    }
    return QString();
}

} // namespace

bool isCodingAgent(const QString &program)
{
    static const QStringList agents{u"claude"_s, u"codex"_s, u"gemini"_s, u"agy"_s, u"aider"_s, u"opencode"_s, u"copilot"_s, u"goose"_s, u"amp"_s};
    return agents.contains(program);
}

AgentSession findAgent(qint64 process, const AgentSession &before)
{
    QList<qint64> all{process};
    constexpr int most = 20;
    for (int i = 0; i < all.size() && i < most; i++) {
        const QString name = processes::name(all[i]);
        if (isCodingAgent(name)) {
            const QString id = name == "claude"_L1 ? claudeSession(all[i], before.id) : name == "codex"_L1 ? codexSession(all[i]) : QString();
            return {name, isId(id) ? id : QString()};
        }
        all += processes::children(all[i]);
    }
    return AgentSession();
}

QSet<QString> openSessions()
{
    QSet<QString> sessions;
    for (const QJsonObject &process : claudeProcesses()) {
        sessions.insert(process.value("sessionId"_L1).toString());
    }
    return sessions;
}

bool canBeFromClaudeApp(const QString &id)
{
    constexpr qint64 most = 8 << 20; // It comes after the first message, which can have pictures in it
    const QString path = claudeConversation(id);
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return !path.isEmpty();
    }
    while (!file.atEnd() && file.pos() < most) {
        const QByteArray line = file.readLine();
        if (line.contains("\"entrypoint\":\"")) {
            return line.contains("\"entrypoint\":\"claude-desktop");
        }
    }
    return true;
}

bool runsInBackground(const QString &id)
{
    const QList<QJsonObject> background = claudeInBackground();
    return std::any_of(background.cbegin(), background.cend(), [&](const QJsonObject &one) { return one.value("sessionId"_L1).toString() == id; });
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
