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

#include "agentserver.h"
#include "mainwindow.h"
#include "remotehost.h"
#include "remotetab.h"
#include "repomodel.h"
#include "temprepo.h"
#include "terminal.h"
#include "terminalpanel.h"
#include "workspace.h"
#include "xpra.h"
#include <QAbstractButton>
#include <QClipboard>
#include <QMessageBox>
#include <QProcess>
#include <QSignalSpy>
#include <QToolButton>

using namespace Qt::StringLiterals;

// Windows of programs on the other computer. Both are in this process, and Xpra is a small program that only sends bytes.
class TestProgramWindows : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mDir;
    std::unique_ptr<TempRepo> mRepo;
    std::unique_ptr<MainWindow> mMain;
    RemoteTab *mTab = nullptr;

    TerminalPanel *panel() const { return mMain->workspaces()[0]->terminals(); }
    Terminal *here(int index) const { return panel()->shared().value(index).terminal; }
    QString xpra() const { return mDir.path() + u"/bin/xpra"_s; }
    void write(const QString &name, const QByteArray &bytes) const
    {
        QDir().mkpath(QFileInfo(mDir.path() + u'/' + name).path());
        QFile file(mDir.path() + u'/' + name);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
    }
    QStringList log(const QString &name = u"shown"_s) const
    {
        QFile file(mDir.path() + u'/' + name);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split(u'\n', Qt::SkipEmptyParts) : QStringList();
    }
    static void type(Terminal *terminal, const QString &line)
    {
        QTest::keyClicks(terminal, line);
        QTest::keyClick(terminal, Qt::Key_Return);
    }
    static bool has(const Terminal *terminal, const QString &line) { return terminal && terminal->text().split(u'\n').contains(line); }
    static qsizetype running(const QString &what) // Of this test, as others run at the same time
    {
        QProcess ps;
        ps.start(u"ps"_s, {u"-ww"_s, u"-o"_s, u"stat,args"_s, u"--ppid"_s, QString::number(QCoreApplication::applicationPid())});
        ps.waitForFinished();
        const QStringList lines = QString::fromUtf8(ps.readAllStandardOutput()).split(u'\n');
        return std::count_if(lines.cbegin(), lines.cend(), [&](const QString &line) {
            return !line.startsWith(u'Z') && line.contains("xpra "_L1 + what) && !line.contains("/bin/sh"_L1);
        });
    }
    static void stop(const QString &what)
    {
        QProcess::execute(u"pkill"_s, {u"-P"_s, QString::number(QCoreApplication::applicationPid()), u"-f"_s, u"xpra "_s + what});
    }
    bool install() const { return QFile::link(QStringLiteral(FAKE_XPRA), xpra()); }
    void connectThere() // To the first terminal, which was opened here
    {
        mMain->setCurrent(mMain->workspaces()[0]);
        panel()->setOpen(true);
        QTRY_VERIFY(here(0)->text().startsWith(u'$'));
        mMain->openComputer(u"ben@desk"_s);
        mTab = qobject_cast<RemoteTab *>(mMain->currentTab());
        mTab->connectNow(true);
        QTRY_VERIFY(mTab->isConnected() && mTab->workspace());
        mTab->showTerminals(true);
        QTRY_VERIFY(mTab->current());
    }
    void openTerminal() // Another one, with its windows there
    {
        const Terminal *before = mTab->current();
        const qsizetype shown = log().size();
        QTest::keyClick(mTab->current(), Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(mTab->current() != before);
        QTRY_COMPARE(log().size(), shown + 1);
        QCOMPARE(log().last(), u"shown @title@ on desk"_s); // All of the bytes went both ways
    }
    QToolButton *help() const
    {
        const QList<QToolButton *> buttons = mTab->findChildren<QToolButton *>();
        const auto found = std::find_if(buttons.cbegin(), buttons.cend(), [](const QToolButton *one) { return one->accessibleName() == "Windows of Programs"_L1; });
        return found == buttons.cend() ? nullptr : *found;
    }

private slots:
    void init()
    {
        for (const char *name : {"XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "HOME"}) {
            qputenv(name, mDir.path().toUtf8());
        }
        qputenv("SHELL", "/bin/sh");
        qputenv("PS1", "$ ");
        qputenv("DISPLAY", ":desk");
        qputenv("FAKE_XPRA_LOG", mDir.path().toUtf8() + "/shown");
        QDir(mDir.path()).mkpath(u"bin"_s);
        setPath(mDir.path());
        QFile file(mDir.path() + u"/bin/ssh"_s);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("#!/bin/sh\necho $$ > " + mDir.path().toUtf8() + "/pid\nexec " PROGRAM " link\n");
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        file.close();
        write(u"bin/xdg-open"_s, "#!/bin/sh\necho \"$DISPLAY $1\" >> " + mDir.path().toUtf8() + "/opened\n");
        QFile::setPermissions(mDir.path() + u"/bin/xdg-open"_s, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("XDG_DATA_HOME", mDir.path().toUtf8() + "/data");
        write(u"data/mime/packages/board.xml"_s, "<?xml version=\"1.0\"?><mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">"
              "<mime-type type=\"application/x-board\"><glob pattern=\"*.board\"/></mime-type></mime-info>");
        write(u"data/applications/board.desktop"_s, "[Desktop Entry]\nName=Board Maker\nIcon=" + mDir.path().toUtf8() + "/data/board.png\n");
        write(u"data/applications/mimeapps.list"_s, "[Default Applications]\napplication/x-board=board.desktop;\n");
        QImage image(64, 64, QImage::Format_RGB32);
        image.fill(Qt::magenta);
        QVERIFY(image.save(mDir.path() + u"/data/board.png"_s));
        mRepo = std::make_unique<TempRepo>(u"first"_s);
        mRepo->write(u"a.txt"_s, "a\n");
        mRepo->write(u"pump.board"_s, "a\n");
        mRepo->commit("Start");
        mRepo->write(u"pump.board"_s, "b\n");
        mMain = std::make_unique<MainWindow>();
        new AgentServer(mMain.get());
        mMain->show();
        mMain->open({mRepo->path});
        QTRY_COMPARE(panel()->shared().size(), 1);
        mMain->host()->comesFromSsh = [](qintptr) { return true; };
        mMain->host()->setAllowed(true);
    }
    void cleanup()
    {
        mMain.reset();
        mRepo.reset();
        QFile::remove(xpra());
        QFile::remove(mDir.path() + u"/shown"_s);
        QFile::remove(mDir.path() + u"/opened"_s);
        QTRY_COMPARE(running(u"seamless"_s), 0);
        QCOMPARE(running(u"attach"_s), 0);
        QVERIFY(QDir(mDir.path()).entryList({u"repowatch-windows-*"_s}).isEmpty());
    }

    void command()
    {
        auto commandFor = [this](const QByteArray &text) {
            QFile file(mDir.path() + u"/release"_s);
            return file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.flush() ? Xpra::installCommand(file.fileName()) : u"?"_s;
        };
        QVERIFY(commandFor("ID=ubuntu\nVERSION_CODENAME=jammy\n").contains("/repos/jammy/xpra-lts.sources "_L1));
        QVERIFY(commandFor("ID=linuxmint\nVERSION_CODENAME=wilma\nUBUNTU_CODENAME=noble\n").contains("/repos/noble/"_L1));
        QVERIFY(commandFor("ID=debian\nVERSION_CODENAME=\"trixie\"\n").startsWith("sudo systemctl mask xpra.socket "_L1));
        QCOMPARE(commandFor("ID=ubuntu\nVERSION_CODENAME=\"x; rm\"\n"), QString());
        QCOMPARE(commandFor("ID=fedora\nVERSION_ID=43\n"), QString());
    }

    // Everything works without it, and a button says what is missing
    void missing()
    {
        connectThere();
        type(mTab->current(), u"echo it is $DISPLAY"_s);
        QTRY_VERIFY(has(mTab->current(), u"it is :desk"_s));
        QTRY_VERIFY(help() && help()->isVisible());
        QString text;
        QTimer::singleShot(200, this, [&text]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            text = box->text();
            QList<QAbstractButton *> copies;
            for (QAbstractButton *button : box->buttons()) {
                if (button->text().startsWith("Copy"_L1)) {
                    copies.append(button);
                }
            }
            for (QAbstractButton *clicked : std::as_const(copies)) { // Only the last one is in the clipboard
                clicked->click();
                for (const QAbstractButton *button : std::as_const(copies)) {
                    text += u'\n' + button->text();
                }
            }
            box->close();
        });
        help()->click();
        mMain->activateWindow(); // Nothing does that here after a dialog
        QVERIFY(QTest::qWaitForWindowActive(mMain.get()));
        QVERIFY2(text.contains("not installed on this computer"_L1) && text.contains("not installed on ben@desk"_L1), qPrintable(text));
        QVERIFY(Xpra::installCommand().isEmpty() || (text.endsWith("\nCopied for this computer\nCopy the Command for ben@desk"
                                                                       "\nCopy the Command for this computer\nCopied for ben@desk"_L1) && QApplication::clipboard()->text() == Xpra::installCommand()));

        // It is seen when it is there, and one that is too old is not used
        QFile file(xpra());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("#!/bin/sh\necho xpra v3.1\n");
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        file.close();
        Xpra old;
        QTRY_COMPARE(old.problem(), u"Xpra 3.1 is too old"_s);
        QVERIFY(!old.isReady());
        QVERIFY(QFile::remove(xpra()) && install());
        QTRY_VERIFY_WITH_TIMEOUT(!help()->isVisible(), 12000);
        QCOMPARE(running(u"seamless"_s), 0); // Not before it is used
    }

    void shownThere()
    {
        QVERIFY(install());
        connectThere();
        const Terminal *before = mTab->current();
        QTest::keyClick(mTab->current(), Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(mTab->current() != before);
        type(mTab->current(), u"echo it is $DISPLAY $XDG_SESSION_TYPE; ls -l $XAUTHORITY | cut -c1-10"_s); // Also before the shell is there
        QTRY_VERIFY(mTab->current()->text().contains(u"it is :1"_s));
        QVERIFY(mTab->current()->text().contains(u" x11"_s));
        QTRY_VERIFY(has(mTab->current(), u"-rw-------"_s));
        QTRY_COMPARE(log(), QStringList{u"shown @title@ on desk"_s});
        QCOMPARE(running(u"seamless"_s), 1);
        QCOMPARE(running(u"attach"_s), 1);
    }

    // A click on its icon opens a file with the program of the work computer
    void file()
    {
        connectThere();
        auto *tree = mTab->workspace()->findChild<RepoTree *>();
        const auto find = [&]() { return tree->model()->index(0, 0, tree->model()->index(0, 0)); };
        QTRY_VERIFY(find().isValid() && !tree->iconRect(find()).isEmpty()); // It was asked for
        const QRect icon = tree->iconRect(find());
        QCOMPARE(tree->programOf(find()).name, u"Board Maker"_s);
        QCOMPARE(tree->viewport()->grab(icon).toImage().pixelColor(icon.width() / 2, icon.height() / 2), QColor(Qt::magenta));

        QTRY_VERIFY(help()->isVisible());
        QString text;
        QTimer::singleShot(200, this, [&text]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            text = box->text();
            box->close();
        });
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, icon.center());
        QVERIFY(text.contains("not installed"_L1)); // Nothing opens where the user is not
        QVERIFY(log(u"opened"_s).isEmpty());

        QVERIFY(install());
        QTRY_VERIFY_WITH_TIMEOUT(!help()->isVisible(), 12000);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->iconRect(find()).center());
        QTRY_COMPARE(log(u"opened"_s).size(), 1);
        QVERIFY(log(u"opened"_s)[0].startsWith(":1"_L1) && log(u"opened"_s)[0].endsWith(u' ' + mRepo->path + u"/pump.board"_s));
        QTRY_COMPARE(log(), QStringList{u"shown @title@ on desk"_s});

        // Nothing else is opened, whatever the other computer asks for
        for (const QString &name : {u"a.txt"_s, u"../first/pump.board"_s, u"gone.board"_s}) {
            emit mTab->workspace()->programWanted(mRepo->path + u'/' + name);
        }
        emit mTab->workspace()->programWanted(mDir.path() + u"/data/board.png"_s);
        QTest::qWait(300);
        QCOMPARE(log(u"opened"_s).size(), 1);
    }

    // They are where the user types
    void moves()
    {
        QVERIFY(install());
        connectThere();
        openTerminal();
        type(here(0), u"true"_s); // Its windows are always here
        QTest::qWait(500);
        QCOMPARE(log().size(), 1);
        type(here(1), u"true"_s);
        QTRY_COMPARE(log().value(1), u"shown @title@"_s);
        QTRY_COMPARE(running(u"attach"_s), 1);
        type(here(1), u"true"_s);
        QTest::qWait(300);
        QCOMPARE(log().size(), 2);
        type(mTab->current(), u"true"_s);
        QTRY_COMPARE(log().value(2), u"shown @title@ on desk"_s);
        QTRY_COMPARE(running(u"attach"_s), 1);
    }

    void lost()
    {
        QVERIFY(install());
        connectThere();
        openTerminal();
        QFile file(mDir.path() + u"/pid"_s);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QProcess::execute(u"kill"_s, {QString::fromUtf8(file.readAll()).trimmed()});
        QTRY_VERIFY(!mTab->isConnected());
        QTRY_COMPARE(running(u"attach"_s), 0);
        QCOMPARE(running(u"seamless"_s), 1); // The programs go on
        QTRY_VERIFY(mTab->isConnected());
        QTRY_COMPARE(log().value(1), u"shown @title@ on desk"_s);

        // Without the viewer it comes back when the user types
        stop(u"attach"_s);
        QTRY_COMPARE(running(u"attach"_s), 0);
        QTest::qWait(300);
        type(mTab->current(), u"true"_s);
        QTRY_COMPARE(log().value(2), u"shown @title@ on desk"_s);
    }

    // When the screen is gone, new terminals get another one
    void ends()
    {
        QVERIFY(install());
        connectThere();
        openTerminal();
        stop(u"seamless"_s);
        QTRY_COMPARE(running(u"attach"_s), 0);
        openTerminal();
        QCOMPARE(running(u"seamless"_s), 1);
    }

    // They would end with this program
    void close()
    {
        QVERIFY(install());
        connectThere();
        openTerminal();
        qputenv("FAKE_XPRA_INFO", "windows.7.title=pump \xE2\x80\x94 Board Maker\nwindows.12.title=3D Viewer\n");
        QString text;
        QTimer::singleShot(500, this, [&text]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            text = box->text();
            box->button(QMessageBox::No)->click();
        });
        QVERIFY(!mMain->close());
        QVERIFY2(text.contains(u"pump \u2014 Board Maker, 3D Viewer."_s), qPrintable(text));
        QCOMPARE(running(u"seamless"_s), 1);
        qunsetenv("FAKE_XPRA_INFO");
        QVERIFY(mMain->close());
    }

    void isUsed()
    {
        QVERIFY(install());
        XpraServer server;
        QSignalSpy spy(&server, &XpraServer::ready);
        QTRY_COMPARE(spy.size(), 1);
        QVERIFY(!server.isUsed() && !server.has(QCoreApplication::applicationPid()));
        QProcess program;
        program.setProcessEnvironment(server.environment());
        program.start(u"sleep"_s, {u"20"_s});
        QVERIFY(program.waitForStarted());
        QVERIFY(server.isUsed() && server.has(program.processId()));
        program.kill();
        program.waitForFinished();
        QVERIFY(!server.isUsed());
    }
};

QTEST_MAIN(TestProgramWindows)
#include "test_programwindows.moc"
