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

#include "shell.h"
#include "keptterminals.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSocketNotifier>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <pwd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

QString userShell()
{
    const QString shell = qEnvironmentVariable("SHELL");
    if (QFileInfo(shell).isExecutable()) {
        return shell;
    }
    const passwd *user = getpwuid(getuid());
    return user && user->pw_shell && *user->pw_shell ? QFile::decodeName(user->pw_shell) : u"/bin/sh"_s;
}

winsize toWinsize(QSize cells)
{
    winsize size = {};
    size.ws_col = ushort(cells.width());
    size.ws_row = ushort(cells.height());
    return size;
}

} // namespace

QProcessEnvironment shellEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"TERM"_s, u"xterm-256color"_s);
    env.insert(u"COLORTERM"_s, u"truecolor"_s);
    env.insert(u"TERM_PROGRAM"_s, QStringLiteral(PROGRAM_NAME));
    // From the terminal or the agent that this was started from, and from the AppImage that this can run in
    for (const char *name : {"TERM_PROGRAM_VERSION", "VTE_VERSION", "WINDOWID", "COLUMNS", "LINES", "CLAUDECODE", "CLAUDE_CODE_ENTRYPOINT",
                             "CLAUDE_CODE_SSE_PORT", "APPIMAGE", "APPDIR", "ARGV0", "OWD"}) {
        env.remove(QString::fromLatin1(name));
    }
    return env;
}

void endChild(qint64 process, int ms)
{
    QElapsedTimer timer;
    timer.start();
    while (waitpid(pid_t(process), nullptr, WNOHANG) == 0) {
        if (timer.elapsed() > ms) {
            kill(pid_t(process), SIGKILL);
            waitpid(pid_t(process), nullptr, 0);
            break;
        }
        usleep(2000);
    }
}

static QString programName(qint64 process)
{
    QFile file(u"/proc/%1/comm"_s.arg(process));
    const QString name = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
    return name.isEmpty() ? Shell::tr("a program") : name;
}

void Shell::close()
{
    if (mProcess) {
        mProcess->disconnect(); // What it still writes is for nobody
    }
    mEndTimer.stop();
    delete mReadable;
    mReadable = nullptr;
    delete mWritable;
    mWritable = nullptr;
    if (mTerminal >= 0) {
        ::close(mTerminal);
        mTerminal = -1;
    }
}

Shell::~Shell()
{
    constexpr int endMs = 500;
    close();
    if (mProcess) {
        mProcess->waitForFinished(endMs);
    }
    delete mProcess; // Also ends the shell when it did not do that
    if (!mProcess && mShell > 0) {
        endChild(mShell, endMs);
    }
}

KeptTerminal Shell::release()
{
    KeptTerminal kept;
    if (mTerminal < 0 || mShell <= 0) {
        return kept;
    }
    kept.folder = mFolder = folder();
    kept.file = mTerminal;
    kept.process = mShell;
    kept.toWrite = mToWrite;
    mTerminal = -1;
    mShell = 0;
    mToWrite.clear();
    mEndTimer.stop();
    delete mReadable;
    mReadable = nullptr;
    delete mWritable;
    mWritable = nullptr;
    if (mProcess) {
        mProcess->disconnect(this);
        mProcess = nullptr; // It is never deleted, as that would end the shell. This program is replaced now.
    }
    return kept;
}

void Shell::takeOver(const KeptTerminal &terminal)
{
    constexpr int checkMs = 300;
    mShell = terminal.process;
    mFolder = terminal.folder;
    useTerminal(terminal.file);
    connect(&mEndTimer, &QTimer::timeout, this, &Shell::checkEnd);
    mEndTimer.start(checkMs);
    write(terminal.toWrite);
}

void Shell::checkEnd()
{
    if (waitpid(pid_t(mShell), nullptr, WNOHANG) != 0) {
        mEndTimer.stop();
        mShell = 0;
        read(); // What it wrote last
        emit ended();
    }
}

void Shell::useTerminal(int file)
{
    mTerminal = file;
    mReadable = new QSocketNotifier(file, QSocketNotifier::Read, this);
    connect(mReadable, &QSocketNotifier::activated, this, &Shell::read);
    mWritable = new QSocketNotifier(file, QSocketNotifier::Write, this);
    mWritable->setEnabled(false);
    connect(mWritable, &QSocketNotifier::activated, this, &Shell::writeMore);
}

bool Shell::start(const QString &folder, QSize cells, const QStringList &command, bool withPipes)
{
    const int terminal = posix_openpt(O_RDWR | O_NOCTTY);
    const char *name = terminal >= 0 && grantpt(terminal) == 0 && unlockpt(terminal) == 0 ? ptsname(terminal) : nullptr;
    if (!name) {
        if (terminal >= 0) {
            ::close(terminal);
        }
        return false;
    }
    fcntl(terminal, F_SETFD, FD_CLOEXEC);
    fcntl(terminal, F_SETFL, O_NONBLOCK);
    const winsize size = toWinsize(cells);
    ioctl(terminal, TIOCSWINSZ, &size);

    mProcess = new QProcess;
    // Only what is allowed between fork and exec
    mProcess->setChildProcessModifier([other = QByteArray(name), withPipes]() {
        setsid();
        const int file = open(other.constData(), O_RDWR);
        if (file < 0) {
            _exit(127);
        }
        ioctl(file, TIOCSCTTY, 0);
        for (int i = withPipes ? 2 : 0; i < 3; i++) {
            dup2(file, i);
        }
        if (file > 2) {
            ::close(file);
        }
        for (const int number : {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU, SIGPIPE, SIGCHLD, SIGHUP}) {
            signal(number, SIG_DFL);
        }
    });
    if (!withPipes) {
        mProcess->setProcessChannelMode(QProcess::ForwardedChannels);
        mProcess->setInputChannelMode(QProcess::ForwardedInputChannel);
    }
    QProcessEnvironment env = mEnvironment.isEmpty() ? shellEnvironment() : mEnvironment;
    env.insert(u"VESC_DESK_TAB"_s, mTab); // See runAgentCommand()
    mProcess->setProcessEnvironment(env);
    mFolder = QFileInfo(folder).isDir() ? folder : QDir::homePath();
    mProcess->setWorkingDirectory(mFolder);
    connect(mProcess, &QProcess::finished, this, [this]() {
        mShell = 0;
        read(); // What it wrote last
        emit ended();
    });
    useTerminal(terminal);
    mProcess->start(command.isEmpty() ? userShell() : command[0], command.mid(1));
    const bool started = mProcess->waitForStarted();
    mShell = mProcess->processId();
    writeMore(); // What was typed before
    return started;
}

void Shell::read()
{
    constexpr qsizetype most = 256 * 1024; // Then the window gets its turn, also when a program writes all the time
    QByteArray bytes;
    char part[16384];
    ssize_t count = 0;
    while (bytes.size() < most && (count = ::read(mTerminal, part, sizeof(part))) > 0) {
        bytes.append(part, count);
    }
    if (count == 0 || (count < 0 && errno != EAGAIN && errno != EINTR)) {
        mReadable->setEnabled(false); // Nothing has it open any more
    }
    if (!bytes.isEmpty()) {
        emit received(bytes);
    }
}

void Shell::write(const QByteArray &bytes)
{
    static const QList<QByteArray> steps{"\x1b[A"_ba, "\x1b[B"_ba, "\x1bOA"_ba, "\x1bOB"_ba}; // Up and down, to an earlier command
    const bool isForProgram = !isInFront();
    if (isForProgram && !isInLineMode()) {
        // Only for the program, such as an editor. In line mode it can also be typed ahead for the shell.
    } else if (steps.contains(bytes)) {
        mIsLineEmpty = false;
    } else if (bytes.contains("\x1b[200~") || (!bytes.isEmpty() && !bytes.startsWith('\x1b'))) { // Text that is pasted, and no other keys or answers
        const QByteArray ends = isForProgram ? "\r\n\x03\x15\x04\x1a\x1c"_ba : "\r\n\x03\x15"_ba; // Enter, Ctrl+C, Ctrl+U, and Ctrl+D, Ctrl+Z, Ctrl+\ end programs
        mIsLineEmpty = ends.contains(bytes.back());
    }
    mToWrite.append(bytes);
    if (mTerminal >= 0) {
        writeMore();
    }
}

void Shell::writeMore()
{
    while (!mToWrite.isEmpty()) {
        const ssize_t count = ::write(mTerminal, mToWrite.constData(), size_t(mToWrite.size()));
        if (count < 0 && errno == EINTR) {
            continue;
        } else if (count < 0 && errno != EAGAIN) {
            mToWrite.clear();
        } else if (count <= 0) {
            break;
        } else {
            mToWrite.remove(0, count);
        }
    }
    mWritable->setEnabled(!mToWrite.isEmpty());
}

void Shell::setSize(QSize cells)
{
    if (mTerminal >= 0) {
        const winsize size = toWinsize(cells);
        ioctl(mTerminal, TIOCSWINSZ, &size);
    }
}

qint64 Shell::programInFront() const
{
    return mTerminal >= 0 && mShell > 0 ? tcgetpgrp(mTerminal) : -1;
}

bool Shell::isInLineMode() const
{
    termios mode{};
    return mTerminal >= 0 && tcgetattr(mTerminal, &mode) == 0 && (mode.c_lflag & ICANON) != 0;
}

bool Shell::isInFront() const
{
    const qint64 program = programInFront();
    return program <= 0 || program == mShell;
}

bool Shell::isIdle() const
{
    return isStarted() && mShell > 0 && isInFront() && mIsLineEmpty && inBackground().isEmpty();
}

QString Shell::inBackground() const
{
    QFile file(u"/proc/%1/task/%1/children"_s.arg(mShell));
    const QByteArray children = mShell > 0 && file.open(QIODevice::ReadOnly) ? file.readAll().trimmed() : QByteArray();
    return children.isEmpty() ? QString() : programName(children.split(' ').first().toLongLong());
}

QString Shell::running() const
{
    if (isInFront()) {
        return QString();
    }
    return programName(programInFront());
}

QString Shell::folder() const
{
    const QString now = mShell > 0 ? QFile::symLinkTarget(u"/proc/%1/cwd"_s.arg(mShell)) : QString();
    return QFileInfo(now).isDir() ? now : mFolder;
}
