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

#include "tools.h"
#include "agentclient.h"
#include "codingagents.h"
#include "xpra.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <optional>

using namespace Qt::StringLiterals;

namespace tools {

static QString tr(const char *text)
{
    return QCoreApplication::translate("Tools", text);
}

// The PATH of the desktop is not always the one of the shell
static QString find(const QString &program, const QStringList &others = {QDir::homePath() + u"/.local/bin"_s})
{
    const QString path = QStandardPaths::findExecutable(program);
    return path.isEmpty() ? QStandardPaths::findExecutable(program, others) : path;
}

// Its exit code, or nothing when it did not end by itself
static std::optional<int> run(const QString &program, const QStringList &arguments, int longestMs, QByteArray *output = nullptr)
{
    QProcess process;
#ifdef Q_OS_UNIX
    process.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession); // Or a shell would take the terminal that this was started from
#endif
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(program, arguments);
    if (!process.waitForFinished(longestMs)) {
        process.kill();
        process.waitForFinished(longestMs);
        return std::nullopt;
    } else if (output) {
        *output = process.readAllStandardOutput();
    }
    return process.exitStatus() == QProcess::NormalExit ? std::optional(process.exitCode()) : std::nullopt;
}

static QString shellFile()
{
    return qEnvironmentVariable("SHELL", u"/bin/sh"_s);
}

// Some only are in the PATH that the settings of the shell make, such as those from nvm. That takes a moment, so it is the last way.
// Only the name when it is an alias, empty when it is not there, and nothing when the shell did not say.
static std::optional<QString> findInShell(const QString &program)
{
#ifdef Q_OS_UNIX
    static const QStringList shells{u"sh"_s, u"bash"_s, u"zsh"_s, u"dash"_s, u"ksh"_s, u"fish"_s}; // Others do not know command -v
    constexpr int longestMs = 3000;
    QByteArray output;
    const std::optional<int> code = shells.contains(QFileInfo(shellFile()).fileName())
                                        ? run(shellFile(), {u"-ic"_s, u"command -v "_s + program}, longestMs, &output)
                                        : std::nullopt;
    if (!code) {
        return std::nullopt;
    } else if (*code != 0) {
        return QString();
    }
    const QString path = QString::fromUtf8(output).trimmed().section(u'\n', -1); // The settings can write something too
    return QFileInfo(path).isExecutable() ? path : program;
#else
    Q_UNUSED(program)
    return QString();
#endif
}

// With the names that the package has in the different distributions
static QString packageCommand(const QString &apt, const QString &dnf, const QString &pacman)
{
#ifdef Q_OS_LINUX
    if (!find(u"apt"_s).isEmpty()) {
        return u"sudo apt install "_s + apt;
    } else if (!find(u"dnf"_s).isEmpty()) {
        return u"sudo dnf install "_s + dnf;
    } else if (!find(u"pacman"_s).isEmpty()) {
        return u"sudo pacman -S "_s + pacman;
    }
#else
    Q_UNUSED(apt)
    Q_UNUSED(dnf)
    Q_UNUSED(pacman)
#endif
    return QString();
}

const QList<Agent> &agents()
{
    static const QList<Agent> list{
        {u"claude"_s, u"Claude"_s, u"claude-agent-acp"_s, u"CLAUDE_CODE_EXECUTABLE"_s, Claude, ClaudeChat},
        {u"codex"_s, u"Codex"_s, u"codex-acp"_s, u"CODEX_PATH"_s, Codex, CodexChat},
    };
    return list;
}

Agent agent(const QString &id)
{
    const auto one = std::find_if(agents().cbegin(), agents().cend(), [&](const Agent &agent) { return agent.id == id; });
    return one == agents().cend() ? Agent() : *one;
}

QString adapterFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/vesc_desk/agents"_s;
}

// The archives can be unpacked there with a folder for each version
QString adapterFile(const Agent &agent)
{
    QStringList folders{adapterFolder()};
    const QFileInfoList inside = QDir(folders[0]).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    for (const QFileInfo &folder : inside) {
        folders.append(folder.filePath());
    }
    folders.append(QDir::homePath() + u"/.local/bin"_s);
    // npm can have a folder of its own for programs, which often is only in the PATH of the shell
    QFile settings(QDir::homePath() + u"/.npmrc"_s);
    if (settings.open(QIODevice::ReadOnly)) {
        static const QRegularExpression prefix(u"^\\s*prefix\\s*=\\s*\"?([^\"\\r\\n]+?)\"?\\s*$"_s, QRegularExpression::MultilineOption);
        QString folder = prefix.match(QString::fromUtf8(settings.readAll())).captured(1);
        folder.replace("${HOME}"_L1, QDir::homePath());
        if (folder.startsWith("~/"_L1)) {
            folder.replace(0, 1, QDir::homePath());
        }
        if (QDir::isAbsolutePath(folder)) {
            folders.append(folder + u"/bin"_s);
        }
    }
    return agent.adapter.isEmpty() ? QString() : find(agent.adapter, folders);
}

QString programFile(const Agent &agent)
{
    return agent.id.isEmpty() ? QString() : find(agent.id);
}

static std::optional<QString> programFileInShell(const Agent &agent)
{
    const QString file = programFile(agent);
    return file.isEmpty() ? findInShell(agent.id) : file;
}

bool isClaudeLoggedIn(Id id, const QString &file)
{
    constexpr int longestMs = 10000;
    const QStringList status{u"auth"_s, u"status"_s};
    std::optional<int> code;
    if (id == ClaudeChat) {
        code = run(file, QStringList{u"--cli"_s} + status, longestMs);
    } else if (programFile(agent(u"claude"_s)).isEmpty()) { // Then it can need the settings of the shell, such as for Node.js
        code = run(shellFile(), {u"-ic"_s, (file.contains(u'/') ? shellQuoted(file) : file) + u' ' + status.join(u' ')}, longestMs);
    } else {
        code = run(file, status, longestMs);
    }
    return code == 0;
}

// The archive has the adapter and Claude Code itself. It is only in its place when all of it came, as the half of it would look installed.
static QString claudeChatCommand()
{
    const bool isArm = QSysInfo::buildCpuArchitecture() == "arm64"_L1;
    static const QRegularExpression simple(u"^[\\w./-]+$"_s);
    const QString inHome = QDir::home().relativeFilePath(adapterFolder());
    const bool isShort = !inHome.startsWith(".."_L1) && !QDir::isAbsolutePath(inHome) && simple.match(inHome).hasMatch(); // Easier to read
    const QString top = isShort ? u"~/"_s + inHome : shellQuoted(adapterFolder());
    const QString folder = top + u"/.new"_s, last = top + u"/claude-agent-acp-$(date +%s)"_s; // Nothing is removed for it
    const QString address = u"https://github.com/agentclientprotocol/claude-agent-acp/releases/latest/download/claude-agent-acp-"_s;
#ifdef Q_OS_LINUX
    return u"mkdir -p %1 && curl -fL %2linux-%3.tar.gz | tar -xz -C %1 && mv %1 %4"_s
        .arg(folder, address, isArm ? u"arm64"_s : u"x64"_s, last);
#elif defined(Q_OS_MACOS)
    return u"mkdir -p %1 && curl -fL %2darwin-%3.zip -o %1/new.zip && unzip -o %1/new.zip -d %1 && rm %1/new.zip && mv %1 %4"_s
        .arg(folder, address, isArm ? u"arm64"_s : u"x64"_s, last);
#else
    return QString();
#endif
}

Tool tool(Id id)
{
    switch (id) {
    case Git: {
        QString command = packageCommand(u"git"_s, u"git"_s, u"git"_s);
#ifdef Q_OS_MACOS
        command = u"xcode-select --install"_s;
#endif
        return {u"git"_s, tr("Everything that is shown"), find(u"git"_s), command, u"https://git-scm.com/downloads"_s};
    }
    case Claude:
        return {u"Claude Code"_s, tr("Claude in a terminal"), programFileInShell(agent(u"claude"_s)).value_or(QString()),
#ifdef Q_OS_WIN
                QString(),
#else
                u"curl -fsSL https://claude.ai/install.sh | bash"_s,
#endif
                u"https://code.claude.com/docs/en/setup"_s};
    case ClaudeChat:
        return {u"claude-agent-acp"_s, tr("The chat with Claude"), adapterFile(agent(u"claude"_s)), claudeChatCommand(),
                u"https://github.com/agentclientprotocol/claude-agent-acp/releases"_s, tr("It downloads about 230 MB, as Claude Code is in it too.")};
    case Codex:
        return {u"Codex"_s, tr("Codex in a terminal"), programFileInShell(agent(u"codex"_s)).value_or(QString()),
#ifdef Q_OS_WIN
                QString(),
#else
                u"curl -fsSL https://chatgpt.com/codex/install.sh | sh"_s,
#endif
                u"https://github.com/openai/codex"_s};
    case CodexChat: // It is only a package of Node.js
        return {u"codex-acp"_s, tr("The chat with Codex, which nobody has tried yet"), adapterFile(agent(u"codex"_s)),
                find(u"npm"_s).isEmpty() ? QString() : u"npm install -g @agentclientprotocol/codex-acp"_s,
                u"https://github.com/agentclientprotocol/codex-acp"_s, tr("It needs Node.js, which has npm.")};
    case Ssh:
        return {u"SSH"_s, tr("To open VESC Desk on another computer"), find(u"ssh"_s), packageCommand(u"openssh-client"_s, u"openssh-clients"_s, u"openssh"_s),
                u"https://www.openssh.com/portable.html"_s};
    case SshServer: {
        QString command = packageCommand(u"openssh-server"_s, u"openssh-server"_s, u"openssh"_s);
        if (!command.isEmpty() && !command.startsWith("sudo apt"_L1)) { // The others do not start it by themselves
            command += u" && sudo systemctl enable --now sshd"_s;
        }
        return {tr("SSH server"), tr("To let another computer open this one"), find(u"sshd"_s, {u"/usr/sbin"_s, u"/usr/local/sbin"_s, u"/sbin"_s}), command,
                u"https://www.openssh.com/portable.html"_s};
    }
    case Windows:
#ifdef HAS_TERMINAL
        return {u"Xpra"_s, tr("Windows of programs that run on another computer. Both need it."), find(u"xpra"_s), Xpra::installCommand(), Xpra::installPage()};
#else
        break;
#endif
    }
    return {};
}

const QList<Id> &used()
{
#ifdef HAS_TERMINAL
    static const QList<Id> ids{Git, Claude, ClaudeChat, Codex, CodexChat, Ssh, SshServer, Windows};
#else
    static const QList<Id> ids{Git};
#endif
    return ids;
}

QString loginTask(const QString &agent)
{
    return agent + u"/login"_s;
}

QString installTask(Id id)
{
    return u"install/%1"_s.arg(int(id));
}

static Task install(Id id)
{
    const Tool one = tool(id);
    const QString what = one.install.isEmpty() ? tr("How to install %1 is at %2").arg(one.name, one.page)
                                               : tr("This command installs %1. Press Enter to run it.").arg(one.name);
    return {one.install, one.note.isEmpty() ? what : what + u' ' + one.note};
}

#ifdef HAS_TERMINAL
// The whole path when the shell would not find it either, such as right after it was installed
static QString command(const Agent &agent)
{
    const QString file = programFile(agent);
    return file.isEmpty() || !QStandardPaths::findExecutable(agent.id).isEmpty() ? agent.id : shellQuoted(file);
}
#endif

Task task(const QString &name)
{
#ifdef HAS_TERMINAL
    for (const Agent &one : agents()) {
        if (name != one.id && name != loginTask(one.id)) {
            continue;
        }
        const bool isClaude = one.id == "claude"_L1;
        if (programFileInShell(one) == QString()) { // When that is not known, the terminal says what is wrong
            const QString adapter = adapterFile(one);
            if (isClaude && name != one.id && !adapter.isEmpty()) { // It has one with it
                return {shellQuoted(adapter) + u" --cli auth login"_s, {}};
            }
            return install(one.tool);
        } else if (name == one.id) {
            return {command(one) + startCommand(one.id).sliced(one.id.size()), {}, true};
        }
        return {command(one) + (isClaude ? u" auth login"_s : u" login"_s), {}};
    }
#endif
    for (const Id id : used()) {
        if (name == installTask(id)) {
            return install(id);
        }
    }
    return {};
}

} // namespace tools
