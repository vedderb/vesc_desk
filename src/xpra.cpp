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

#include "xpra.h"
#include "shell.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif

using namespace Qt::StringLiterals;

namespace {

constexpr int lookMs = 5000; // The user can be installing it
constexpr int endMs = 1000;
constexpr char keptVariable[] = "VESC_DESK_XPRA";
constexpr char programVariable[] = "VESC_DESK_WINDOWS"; // The folder of the screen, for all programs that have their windows there

// Only the windows, the keyboard, the mouse and the clipboard. Nothing can start programs, open files or print.
const QStringList both{u"--audio=no"_s, u"--pulseaudio=no"_s, u"--mdns=no"_s, u"--printing=no"_s, u"--file-transfer=no"_s, u"--open-files=no"_s,
                       u"--open-url=no"_s, u"--webcam=no"_s, u"--notifications=no"_s, u"--splash=no"_s};

// Xpra writes the theme, the light or dark colors and the fonts of the desktop with the viewer in the settings of the one where the
// programs run, and does not put them back. With an empty list there is nothing that it may write. Version 6 has no option for it.
void keepLook(QProcessEnvironment &env)
{
    env.insert(u"XPRA_GSETTINGS_ALLOWLIST"_s, QString());
}

QStringList dpiOption(int dpi)
{
    return dpi > 0 ? QStringList{u"--dpi=%1"_s.arg(dpi)} : QStringList();
}

void endWithThis(QProcess *process) // Also when this program crashes
{
    process->setChildProcessModifier([]() {
#ifdef Q_OS_LINUX
        prctl(PR_SET_PDEATHSIG, SIGTERM);
#endif
        for (const int number : {SIGINT, SIGTERM, SIGPIPE, SIGCHLD, SIGHUP}) {
            signal(number, SIG_DFL);
        }
    });
}

void end(QProcess *process)
{
    process->disconnect();
    process->terminate();
    process->waitForFinished(endMs);
    delete process; // Kills it when it did not do that
}

// Xpra ends the screen that it started, but not when it was still starting itself or took too long
void endScreen(int display, const QString &folder)
{
    QFile lock(u"/tmp/.X%1-lock"_s.arg(display));
    const qint64 screen = lock.open(QIODevice::ReadOnly) ? lock.readAll().trimmed().toLongLong() : 0;
    QFile command(u"/proc/%1/cmdline"_s.arg(screen));
    if (screen > 0 && command.open(QIODevice::ReadOnly) && command.readAll().contains(QFile::encodeName(folder + u"/key"_s))) { // And of nobody else
        kill(pid_t(screen), SIGTERM);
    }
}

int freeDisplay() // The first ones are for the desktop, also of a user that logs in later
{
    constexpr int first = 100, last = 1000;
    for (int i = first; i < last; i++) {
        if (!QFileInfo::exists(u"/tmp/.X%1-lock"_s.arg(i)) && !QFileInfo::exists(u"/tmp/.X11-unix/X%1"_s.arg(i))) {
            return i;
        }
    }
    return last;
}

bool hasVariable(const QString &process, const QByteArray &variable)
{
    QFile file(u"/proc/%1/environ"_s.arg(process));
    return file.open(QIODevice::ReadOnly) && ('\0' + file.readAll()).contains('\0' + variable + '\0');
}

} // namespace

// ---- Whether it is there ----

Xpra::Xpra(QObject *parent) : QObject(parent)
{
    connect(&mTimer, &QTimer::timeout, this, &Xpra::look);
    mTimer.start(lookMs);
    look();
}

void Xpra::look()
{
    if (mAsking) {
        return;
    }
    const QFileInfo program(QStandardPaths::findExecutable(u"xpra"_s));
    if (!program.exists()) {
        set(false, tr("Xpra is not installed"));
        return;
    }
    const QString file = program.filePath() + program.lastModified().toString(Qt::ISODateWithMs);
    if (file == mTooOld) {
        return;
    }
    mAsking = new QProcess(this);
    mAsking->setProcessEnvironment(shellEnvironment());
    connect(mAsking, &QProcess::finished, this, [this, file]() {
        static const QRegularExpression number(u"\\bv?(\\d+)\\.[\\d.]+"_s);
        const QRegularExpressionMatch version = number.match(QString::fromUtf8(mAsking->readAllStandardOutput()));
        mAsking->deleteLater();
        mAsking = nullptr;
        if (!version.hasMatch()) {
            set(false, tr("Xpra does not start")); // It can be half installed
        } else if (version.captured(1).toInt() < oldestVersion) {
            mTooOld = file;
            set(false, tr("Xpra %1 is too old").arg(version.captured(0).remove(u'v')));
        } else {
            mTimer.stop();
            set(true, QString());
        }
    });
    connect(mAsking, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) { // Such as without the interpreter that it is for
            mAsking->deleteLater();
            mAsking = nullptr;
            set(false, tr("Xpra does not start"));
        }
    });
    mAsking->start(program.filePath(), {u"--version"_s});
}

void Xpra::set(bool isReady, const QString &problem)
{
    if (isReady != mIsReady || problem != mProblem) {
        mIsReady = isReady;
        mProblem = problem;
        emit changed();
    }
}

// As its page says, with one difference: its package turns on a service of the system that listens on a port for the whole
// network. That is not needed here, so it is turned off before it is there.
QString Xpra::installCommand(const QString &release)
{
    QFile file(release.isEmpty() ? u"/etc/os-release"_s : release);
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    static const QRegularExpression name(u"^(?:UBUNTU|VERSION)_CODENAME=\"?(\\w+)\"?$"_s, QRegularExpression::MultilineOption);
    static const QStringList known{u"jammy"_s, u"noble"_s, u"resolute"_s, u"bookworm"_s, u"trixie"_s, u"forky"_s};
    QString found; // Others that are made of Ubuntu have two names
    for (const QRegularExpressionMatch &match : name.globalMatch(QString::fromUtf8(file.readAll()))) {
        found = known.contains(match.captured(1)) ? match.captured(1) : found;
    }
    return found.isEmpty() ? QString() : u"sudo systemctl mask xpra.socket xpra.service && sudo apt install -y ca-certificates wget && "
           "sudo wget -O /usr/share/keyrings/xpra.asc https://xpra.org/xpra.asc && sudo wget -O /etc/apt/sources.list.d/xpra-lts.sources "
           "https://raw.githubusercontent.com/Xpra-org/xpra/master/packaging/repos/%1/xpra-lts.sources && sudo apt update && sudo apt install xpra"_s
        .arg(found);
}

// ---- The screen ----

XpraServer::XpraServer(int dpi, QObject *parent) : QObject(parent), mDisplay(freeDisplay())
{
    const QString place = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    QTemporaryDir folder((place.isEmpty() ? QDir::tempPath() : place) + u"/vesc_desk-windows-XXXXXX"_s); // Only for this user
    folder.setAutoRemove(false);
    mFolder = folder.path();
    // Those that may show something on it, and not the file of the desktop. Xpra only takes one that is there.
    QFile key(mFolder + u"/key"_s);
    (void)key.open(QIODevice::WriteOnly);
    key.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    key.close();

    mProcess = new QProcess;
    QProcessEnvironment env = shellEnvironment();
    env.remove(u"DISPLAY"_s);
    env.remove(u"WAYLAND_DISPLAY"_s);
    env.insert(u"XAUTHORITY"_s, key.fileName());
    // Xpra does not answer a program that asks more often than this in a second what is on
    // the clipboard, and it then stands still for 2.5 s each time. Every text field of a Qt
    // program asks, and with the usual 30 the windows of larger programs stayed black.
    env.insert(u"XPRA_CLIPBOARD_LIMIT"_s, u"1000"_s);
    // Settings that are not taken from the viewer: the three that Xpra leaves out as well, and the size of text in the desktop there.
    // GTK takes that before the dpi that the viewer was started with.
    env.insert(u"XPRA_BLOCKLISTED_XSETTINGS"_s, u"Gdk/WindowScalingFactor,Gtk/SessionBusId,Gtk/IMModule,Gdk/UnscaledDPI,Xft/DPI"_s);
    keepLook(env);
    mProcess->setProcessEnvironment(env);
    mProcess->setProcessChannelMode(QProcess::MergedChannels);
    mProcess->setStandardOutputFile(mFolder + u"/log"_s); // To look at when it does not work
    endWithThis(mProcess);
    connect(mProcess, &QProcess::finished, this, &XpraServer::ended);
    connect(mProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit ended();
        }
    }, Qt::QueuedConnection);
    // It writes its number there when it is ready
    const QString number = mFolder + u"/display"_s;
    connect(&mTimer, &QTimer::timeout, this, [this, number]() {
        QFile file(number);
        if (file.open(QIODevice::ReadOnly) && file.readAll().endsWith('\n') && QFileInfo::exists(socket())) {
            mTimer.stop();
            mIsReady = true;
            emit ready();
        }
    });
    mTimer.start(20);
    // With xsettings the programs get the dpi, and what comes from the viewer later. That is only for this screen, and off in version 7.
    mProcess->start(u"/bin/sh"_s, QStringList{u"-c"_s, u"file=$1; shift; exec \"$@\" 3> \"$file\""_s, u"sh"_s, number, u"xpra"_s, u"seamless"_s,
                                              u":%1"_s.arg(mDisplay), u"--daemon=no"_s, u"--displayfd=3"_s, u"--bind="_s + socket(),
                                              u"--socket-dirs="_s + mFolder, u"--input-method=none"_s, u"--dbus=no"_s, u"--dbus-launch="_s,
                                              u"--html=no"_s, u"--start-new-commands=no"_s, u"--systemd-run=no"_s, u"--xsettings=yes"_s} + dpiOption(dpi) + both);
}

XpraServer::XpraServer(qint64 process, int display, const QString &folder, QObject *parent)
    : QObject(parent), mKept(process), mDisplay(display), mFolder(folder), mIsReady(true)
{
    connect(&mTimer, &QTimer::timeout, this, &XpraServer::checkEnd);
    mTimer.start(endMs);
}

XpraServer::~XpraServer()
{
    mTimer.stop();
    if (mProcess) {
        end(mProcess);
    } else if (mKept > 0) {
        kill(pid_t(mKept), SIGTERM);
        endChild(mKept, endMs);
    }
    if (!mFolder.isEmpty()) {
        endScreen(mDisplay, mFolder);
        QDir(mFolder).removeRecursively();
    }
}

void XpraServer::checkEnd()
{
    if (waitpid(pid_t(mKept), nullptr, WNOHANG) != 0) {
        mTimer.stop();
        mKept = 0;
        emit ended();
    }
}

QProcessEnvironment XpraServer::environment() const
{
    QProcessEnvironment env = shellEnvironment();
    // Those of the desktop are for its screen, and its input method is there and not here
    for (const char *name : {"WAYLAND_DISPLAY", "GDK_BACKEND", "QT_QPA_PLATFORM", "GTK_IM_MODULE", "QT_IM_MODULE", "QT_IM_MODULES", "XMODIFIERS"}) {
        env.remove(QString::fromLatin1(name));
    }
    env.insert(u"DISPLAY"_s, u":%1"_s.arg(mDisplay));
    env.insert(u"XAUTHORITY"_s, mFolder + u"/key"_s);
    env.insert(u"XDG_SESSION_TYPE"_s, u"x11"_s);
    env.insert(QString::fromLatin1(programVariable), mFolder);
    return env;
}

bool XpraServer::has(qint64 process) const
{
    return process > 0 && hasVariable(QString::number(process), QByteArray(programVariable) + '=' + QFile::encodeName(mFolder));
}

QStringList XpraServer::titles() const
{
    constexpr int longestMs = 2000;
    static const QRegularExpression title(u"^windows\\.\\d+\\.title=(.+)$"_s, QRegularExpression::MultilineOption);
    QStringList titles;
    if (!mIsReady) {
        return titles;
    }
    QProcess xpra;
    xpra.setProcessEnvironment(shellEnvironment());
    xpra.start(u"xpra"_s, {u"info"_s, u"socket://"_s + socket()});
    if (xpra.waitForFinished(longestMs)) {
        for (const QRegularExpressionMatch &match : title.globalMatch(QString::fromUtf8(xpra.readAllStandardOutput()))) {
            titles.append(match.captured(1));
        }
    }
    return titles;
}

bool XpraServer::isUsed() const
{
    const QByteArray variable = QByteArray(programVariable) + '=' + QFile::encodeName(mFolder);
    const QStringList all = QDir(u"/proc"_s).entryList({u"[1-9]*"_s}, QDir::Dirs);
    return std::any_of(all.cbegin(), all.cend(), [&](const QString &process) { return hasVariable(process, variable); });
}

void XpraServer::keep(bool isShownHere)
{
    const qint64 process = mProcess ? mProcess->processId() : mKept;
    if (!mIsReady || process <= 0) {
        return;
    }
    qputenv(keptVariable, u"%1 %2 %3 %4 %5"_s.arg(getpid()).arg(process).arg(mDisplay).arg(int(isShownHere)).arg(mFolder).toUtf8());
    if (mProcess) {
        mProcess->disconnect(this);
        mProcess = nullptr; // It is never deleted, as that would end it. This program is replaced now.
    }
    mKept = 0;
    mFolder.clear();
    mIsReady = false;
}

XpraServer *XpraServer::takeKept(bool *isShownHere, QObject *parent)
{
    const QString kept = qEnvironmentVariable(keptVariable);
    qunsetenv(keptVariable);
    const pid_t process = pid_t(kept.section(u' ', 1, 1).toInt());
    // When it is not the same process, that one is still there and ends it
    if (kept.section(u' ', 0, 0).toLongLong() != getpid() || process <= 0 || waitpid(process, nullptr, WNOHANG) != 0) {
        return nullptr;
    }
    *isShownHere = kept.section(u' ', 3, 3) == u'1';
    return new XpraServer(process, kept.section(u' ', 2, 2).toInt(), kept.section(u' ', 4), parent);
}

// ---- The windows ----

XpraViewer::XpraViewer(const QString &socket, const QString &computer, int dpi, QObject *parent) : QObject(parent), mProcess(new QProcess)
{
    QProcessEnvironment env = shellEnvironment();
    keepLook(env); // Also here, for one that was started by an older VESC Desk
    mProcess->setProcessEnvironment(env);
    mProcess->setProcessChannelMode(QProcess::MergedChannels);
    mProcess->setStandardOutputFile(QProcess::nullDevice());
    endWithThis(mProcess);
    connect(mProcess, &QProcess::finished, this, &XpraViewer::ended);
    connect(mProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit ended();
        }
    }, Qt::QueuedConnection);
    const QString place = QString(computer).remove(u'@'); // Which has a meaning there
    mProcess->start(u"xpra"_s, QStringList{u"attach"_s, u"socket://"_s + socket, u"--title=@title@"_s + (place.isEmpty() ? QString() : tr(" on %1").arg(place)),
                                           u"--opengl=no"_s, u"--tray=no"_s, u"--bind=none"_s, u"--mmap=no"_s, u"--refresh-rate=60"_s, u"--reconnect=no"_s} + dpiOption(dpi) + both);
}

XpraViewer::~XpraViewer()
{
    end(mProcess);
}
