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

#ifndef TWOWINDOWS_H
#define TWOWINDOWS_H

#include "agentserver.h"
#include "mainwindow.h"
#include "remotehost.h"
#include "remotetab.h"
#include "temprepo.h"
#include "viewer.h"
#include "diffview.h"
#include "workspace.h"
#include <QDir>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <memory>

// A window and the one on another computer that shows the same. Both are in this process, and a script connects them instead of SSH.
class TwoWindows
{
protected:
    QTemporaryDir mDir;
    std::unique_ptr<MainWindow> mMain;
    std::unique_ptr<RemoteTab> mTab;

    Workspace *here() const { return mMain->workspaces()[0]; }
    Workspace *there() const { return mTab->workspace(); }

    bool prepare()
    {
        using namespace Qt::StringLiterals;
        for (const char *name : {"XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "HOME"}) {
            qputenv(name, mDir.path().toUtf8());
        }
        qputenv("SHELL", "/bin/sh");
        qputenv("PS1", "$ ");
        QDir(mDir.path()).mkpath(u"bin"_s);
        setPath(mDir.path());
        // The link is not started directly, as Qt is not told on macOS that a program ended which was frozen before
        QFile ssh(mDir.path() + u"/bin/ssh"_s);
        return ssh.open(QIODevice::WriteOnly)
               && ssh.write("#!/bin/sh\nsh -c 'echo $$ > " + mDir.path().toUtf8() + "/pid; exec " PROGRAM " link'\nexit $?\n") > 0
               && ssh.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    void openHere(const QStringList &folders)
    {
        mMain = std::make_unique<MainWindow>();
        new AgentServer(mMain.get());
        mMain->host()->comesFromSsh = [](qintptr) { return true; };
        mMain->host()->setAllowed(true);
        mMain->resize(1200, 800);
        mMain->show();
        mMain->open(folders);
    }
    void openThere()
    {
        using namespace Qt::StringLiterals;
        mTab = std::make_unique<RemoteTab>(RemoteTab::newState(u"ben@desk"_s));
        mTab->resize(1000, 600);
        mTab->show();
    }
    void closeBoth()
    {
        mTab.reset();
        mMain.reset();
    }
    static void act(Workspace *tab) // As the user, who does not work in both at the same time
    {
        QTest::qWait(300);
        QTest::mouseClick(tab->viewer()->view()->viewport(), Qt::LeftButton);
    }
    QString link() const // Its process
    {
        QFile file(mDir.path() + QStringLiteral("/pid"));
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
    }
    void cut() const { QProcess::execute(QStringLiteral("kill"), {link()}); }
    void freeze() const { QProcess::execute(QStringLiteral("kill"), {QStringLiteral("-STOP"), link()}); } // Nobody knows yet that it is lost
    void cutFrozen() const { QProcess::execute(QStringLiteral("kill"), {QStringLiteral("-KILL"), link()}); }
};

#endif // TWOWINDOWS_H
