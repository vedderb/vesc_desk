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

#include "agentclient.h"
#include "agentserver.h"
#include "computerload.h"
#include "computers.h"
#include "config.h"
#include "loadpanel.h"
#include "mainwindow.h"
#include "nearby.h"
#include "processes.h"
#include "remotehost.h"
#include "remotetab.h"
#include "tabbar.h"
#include "temprepo.h"
#include "terminal.h"
#include "terminalpanel.h"
#include "theme.h"
#include "workspace.h"
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QSplitter>
#include <QToolButton>
#include <QUdpSocket>

using namespace Qt::StringLiterals;

// Both windows are in this process, and instead of SSH a script starts the program that connects them
class TestRemote : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir mDir;
    std::unique_ptr<TempRepo> mRepo;
    std::unique_ptr<MainWindow> mMain;
    RemoteTab *mTab = nullptr;

    void setSsh(const QByteArray &before = {}) // That it does first
    {
        QFile file(mDir.path() + u"/bin/ssh"_s);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write("#!/bin/sh\necho \"$*\" >> " + mDir.path().toUtf8() + "/log\n" + before + "\necho $$ > " + mDir.path().toUtf8()
                   + "/pid\necho Welcome\nexec " PROGRAM " link\n");
        file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    }
    void cut() // As when the network is gone
    {
        QFile file(mDir.path() + u"/pid"_s);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QProcess::execute(u"kill"_s, {QString::fromUtf8(file.readAll()).trimmed()});
    }
    TerminalPanel *panel() const { return mMain->workspaces()[0]->terminals(); }
    Terminal *here(int index = 0) const { return panel()->shared()[index].terminal; }
    QString state() const
    {
        QStringList texts;
        for (const QLabel *label : mTab->findChildren<QLabel *>(u"hint"_s)) {
            texts.append(label->text());
        }
        return texts.join(u'\n');
    }
    static void type(Terminal *terminal, const QString &line)
    {
        QTest::keyClicks(terminal, line);
        QTest::keyClick(terminal, Qt::Key_Return);
    }
    static bool has(const Terminal *terminal, const QString &line) { return terminal && terminal->text().split(u'\n').contains(line); }
    static QString shown(const Terminal *terminal) { return terminal ? terminal->text().trimmed() : QString(); }

private slots:
    void initTestCase()
    {
        for (const char *name : {"XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "HOME"}) {
            qputenv(name, mDir.path().toUtf8());
        }
        qputenv("SHELL", "/bin/sh");
        qputenv("PS1", "$ ");
        QDir(mDir.path()).mkpath(u"bin"_s);
        setPath(mDir.path());
        mRepo = std::make_unique<TempRepo>(u"first"_s);
        mRepo->write(u"a.txt"_s, "a\n");
        mRepo->commit("Start");
        mMain = std::make_unique<MainWindow>();
        new AgentServer(mMain.get());
        mMain->resize(1000, 700);
        mMain->show();
        mMain->open({mRepo->path});
        QTRY_COMPARE(panel()->shared().size(), 1);
    }
    void cleanupTestCase() { mMain.reset(); }

    void addresses()
    {
        for (const QString &good : {u"desk"_s, u"ben@192.168.1.20"_s, u"ben@desk.local:2222"_s, u"ben@[fe80::1%eth0]"_s}) {
            QVERIFY(RemoteTab::isAddress(good));
        }
        for (const QString &bad : {QString(), u"-oProxyCommand=x"_s, u"a b"_s, u"a;b"_s, u"desk\n"_s}) {
            QVERIFY(!RemoteTab::isAddress(bad));
        }
        // Without the brackets, with which SSH does not find it
        setSsh();
        RemoteTab tab(RemoteTab::newState(u"ben@[::1]:2222"_s));
        tab.connectNow(true);
        QFile log(mDir.path() + u"/log"_s);
        QTRY_VERIFY(log.exists() && log.size() > 0);
        QVERIFY(log.open(QIODevice::ReadOnly));
        QVERIFY(log.readAll().contains("-p 2222 -- ben@::1 exec"));

        // A file from somebody else does not connect to anything
        QSettings state(mDir.path() + u"/computer-x.vesc_desk"_s, QSettings::IniFormat);
        state.setValue("address"_L1, u"desk"_s);
        state.sync();
        QVERIFY(RemoteTab::addressIn(state.fileName()).isEmpty());
    }

    // Home lists the computers that want to be found, and only then
    void nearby()
    {
        constexpr quint16 port = 47654; // Not the one of the user
        const QHostAddress here(QHostAddress::LocalHost);
        Nearby work(nullptr, port), other(nullptr, port);
        work.targets = {here};
        other.setLooking(true);
        QTest::qWait(100);
        QVERIFY(!work.isAnnounced() && other.computers().isEmpty());
        work.setAnnounced(true);
        QTRY_COMPARE(other.computers().size(), 1);
        QCOMPARE(other.computers()[0].name, QSysInfo::machineHostName().left(40));
        QVERIFY(other.computers()[0].address.endsWith("@127.0.0.1"_L1));
        QVERIFY(!other.computers()[0].address.startsWith(u'@'));

        // What others can send
        QUdpSocket socket;
        for (const QByteArray &bytes : {"x"_ba, "{}"_ba, "{\"vesc_desk\":\"1\",\"name\":\"bad\",\"user\":\"-oProxyCommand=x\"}"_ba,
                                        "{\"vesc_desk\":\"2\",\"name\":\"bad\",\"user\":\"a@b\"}"_ba, "{\"vesc_desk\":\"3\",\"name\":\"\",\"user\":\"a\"}"_ba}) {
            socket.writeDatagram(bytes, here, port);
        }
        for (int i = 0; i < 20; i++) {
            socket.writeDatagram("{\"vesc_desk\":\"n" + QByteArray::number(i) + "\",\"name\":\"many\",\"user\":\"a\"}", here, port);
        }
        QTRY_COMPARE(other.computers().size(), 8);
        QVERIFY(std::none_of(other.computers().cbegin(), other.computers().cend(), [](const auto &one) { return one.name == "bad"_L1; }));

        work.setAnnounced(false);
        QTRY_VERIFY_WITH_TIMEOUT(other.computers().isEmpty(), 12000);
        other.setLooking(false);
        work.setAnnounced(true);
        QTest::qWait(200);
        QVERIFY(other.computers().isEmpty());
    }

    void nearbyOnlyLocal()
    {
        for (const QString &address : {u"127.0.0.1"_s, u"192.168.1.20"_s, u"10.1.2.3"_s, u"172.16.0.1"_s, u"172.31.255.1"_s, u"169.254.1.1"_s}) {
            QVERIFY2(Nearby::isLocal(QHostAddress(address)), qPrintable(address));
        }
        for (const QString &address : {u"8.8.8.8"_s, u"172.32.0.1"_s, u"192.169.1.1"_s, u"11.0.0.1"_s, u"0.0.0.0"_s, u""_s}) {
            QVERIFY2(!Nearby::isLocal(QHostAddress(address)), qPrintable(address));
        }
    }

    // It is off until the user turns it on, and goes off with the switch for other computers
    void nearbyAtHome()
    {
        if (!RemoteHost::isPossible()) {
            QSKIP("Other computers can not open this one on this system");
        }
        auto button = [this](const QString &text) {
            const QList<QPushButton *> all = mMain->findChildren<QPushButton *>();
            const auto found = std::find_if(all.cbegin(), all.cend(), [&](const QPushButton *one) { return one->text() == text; });
            return found == all.cend() ? nullptr : *found;
        };
        mMain->setCurrent(nullptr);
        mMain->nearby()->targets = {QHostAddress(u"127.0.0.1"_s)};
        QPushButton *show = button(u"Show in Network"_s);
        QVERIFY(show && show->isVisible() && !show->isEnabled() && !mMain->nearby()->isAnnounced());
        mMain->host()->setAllowed(true);
        QVERIFY(!mMain->nearby()->isAnnounced());
        QVERIFY(show->isEnabled());
        show->click();
        QVERIFY(mMain->nearby()->isAnnounced());
        mMain->host()->setAllowed(false);
        QVERIFY(!mMain->nearby()->isAnnounced() && !show->isEnabled() && !show->isChecked());
        mMain->setCurrent(mMain->workspaces()[0]);
    }

    // Home shows the computers from before, and which ones answer. It only logs in where SSH asked nothing before.
    void usedBefore()
    {
        settings().remove("computers"_L1);
        settings().remove("computersWithKey"_L1);
        auto log = [this]() {
            QFile file(mDir.path() + u"/log"_s);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        };
        auto ask = [](Computers *computers) {
            QSignalSpy spy(computers, &Computers::changed);
            computers->setLooking(true);
            spy.wait();
            return computers->state(u"ben@desk"_s);
        };
        QFile::remove(mDir.path() + u"/log"_s);
        {
            Computers computers;
            computers.setLooking(true); // There is none
            computers.add(u"ben@desk"_s);
            QCOMPARE(computers.state(u"ben@desk"_s), Computers::Unknown);
        }
        QVERIFY(log().isEmpty());
        setSsh("echo 'ben@desk: Permission denied (publickey,password).' >&2; exit 255");
        QCOMPARE(ask(std::make_unique<Computers>().get()), Computers::On);
        QVERIFY2(log().contains("PreferredAuthentications=none"_L1) && log().contains("BatchMode=yes"_L1), qPrintable(log()));
        setSsh("echo 'ssh: connect to host desk port 22: No route to host' >&2; exit 255");
        QCOMPARE(ask(std::make_unique<Computers>().get()), Computers::Silent);

        Computers::setHasKey(u"ben@desk"_s, true);
        QFile::remove(mDir.path() + u"/log"_s);
        setSsh("exit 127");
        QCOMPARE(ask(std::make_unique<Computers>().get()), Computers::On);
        QVERIFY(!log().contains("PreferredAuthentications"_L1));
        setSsh();
        mMain->host()->setAllowed(false);
        QCOMPARE(ask(std::make_unique<Computers>().get()), Computers::On);
        mMain->host()->setAllowed(true);
        QCOMPARE(ask(std::make_unique<Computers>().get()), Computers::On); // Not from an SSH server
        const auto before = std::exchange(mMain->host()->comesFromSsh, [](qintptr) { return true; });
        const QStringList names = mMain->host()->names();
        QSignalSpy connections(mMain->host(), &RemoteHost::changed);
        QCOMPARE(ask(std::make_unique<Computers>().get()), Computers::Open);
        QCOMPARE(mMain->host()->names(), names); // It is not a window that is connected
        QVERIFY(connections.isEmpty());

        // It does not wait for one that hangs, and leaves nothing behind
        {
            QFile::remove(mDir.path() + u"/pid"_s);
            setSsh("[ \"$SSH_ASKPASS_REQUIRE\" = never ] || exit 1; sleep 100 & echo $! > " + mDir.path().toUtf8() + "/pid; wait"); // As one for a computer in between
            Computers computers;
            computers.setLooking(true);
            QTRY_VERIFY(QFileInfo(mDir.path() + u"/pid"_s).size() > 0);
        }
        QFile pid(mDir.path() + u"/pid"_s);
        QVERIFY(pid.open(QIODevice::ReadOnly));
        const qint64 process = pid.readAll().trimmed().toLongLong();
        QTRY_VERIFY(processes::arguments(process).isEmpty()); // Gone, or nobody took its result yet

        // The buttons
        setSsh();
        mMain->computers()->add(u"ben@laptop"_s);
        mMain->setCurrent(nullptr);
        auto buttons = [this]() {
            QStringList texts;
            for (const QPushButton *one : mMain->findChildren<QPushButton *>()) {
                if (one->isVisible() && one->text().startsWith("ben@"_L1)) {
                    texts.append(one->text());
                }
            }
            return texts;
        };
        QCOMPARE(buttons(), QStringList({u"ben@laptop"_s, u"ben@desk"_s}));
        mMain->activateWindow();
        QTRY_COMPARE(mMain->computers()->state(u"ben@desk"_s), Computers::Open);
        mMain->computers()->remove(u"ben@laptop"_s);
        QTRY_COMPARE(buttons(), QStringList({u"ben@desk"_s}));
        QCOMPARE(Computers::addresses(), QStringList({u"ben@desk"_s}));
        mMain->computers()->remove(u"ben@desk"_s);
        QVERIFY(buttons().isEmpty());
        mMain->setCurrent(mMain->workspaces()[0]);
        mMain->host()->setAllowed(false);
        mMain->host()->comesFromSsh = before;
        QFile::remove(mDir.path() + u"/log"_s);
    }

    // Nothing reads from a connection that is being removed
    void closedWhileItWrites()
    {
        setSsh("while echo more; do :; done");
        auto logSize = [this]() { return QFileInfo(mDir.path() + u"/log"_s).size(); };
        RemoteTab tab(RemoteTab::newState(u"desk"_s));
        for (int i = 0; i < 3; i++) { // Each one ends the one before it
            const qint64 before = logSize();
            tab.connectNow(true);
            QTRY_VERIFY(logSize() > before);
            QTest::qWait(50);
        }
        QVERIFY(!tab.isConnected());
    }

    void needsTheUser()
    {
        QVERIFY(!mMain->host()->isAllowed() && !QFileInfo(linkProgram()).isSymLink());
        setSsh();
        mMain->openComputer(u"ben@desk:2222"_s);
        mTab = qobject_cast<RemoteTab *>(mMain->currentTab());
        QVERIFY(mTab);
        QTRY_VERIFY(state().contains(u"not let in"_s));
        QVERIFY(!mTab->isConnected());
        QFile log(mDir.path() + u"/log"_s);
        QVERIFY(log.open(QIODevice::ReadOnly));
        QVERIFY(log.readAll().contains("-p 2222 -- ben@desk exec ~/.local/share/vesc_desk/vesc_desk link\n"));

        if (!RemoteHost::isPossible()) { // There is no switch for it, but the rest works for the tests
            mMain->host()->setAllowed(true);
        }
        for (QCheckBox *box : mMain->findChildren<QCheckBox *>()) {
            if (box->text() == "Other computers"_L1) {
                box->click();
            }
        }
        QVERIFY(mMain->host()->isAllowed());
        QCOMPARE(QFileInfo(linkProgram()).symLinkTarget(), programPath());
        mTab->connectNow(true); // Not from an SSH server, as when an agent does it
        QTRY_VERIFY(state().contains(u"Only connections from the SSH server"_s));
        QVERIFY(!mTab->isConnected() && mMain->host()->names().isEmpty());
    }

    void sharesTerminals()
    {
        mMain->host()->comesFromSsh = [](qintptr) { return true; };
        mTab->connectNow(true);
        QTRY_VERIFY(mTab->isConnected() && mTab->workspace());
        QVERIFY(!mTab->current()); // They are hidden, as here
        mTab->showTerminals(true);
        QTest::qWait(300); // It slides up
        mTab->findChild<QSplitter *>()->setSizes({100, 900}); // Larger than here
        QTRY_VERIFY(mTab->current());
        QCOMPARE(mMain->host()->names().size(), 1);
        QTRY_VERIFY(shown(mTab->current()).startsWith(u'$')); // Nobody opened it before
        type(mTab->current(), u"echo o''ne"_s);
        QTRY_VERIFY(has(mTab->current(), u"one"_s) && has(here(), u"one"_s));
        QCOMPARE(mTab->current()->cells(), mTab->current()->fittingCells());
        QCOMPARE(here()->cells(), mTab->current()->cells());
    }

    // The one that the user typed in last decides it
    void size()
    {
        mMain->setCurrent(mMain->workspaces()[0]);
        panel()->setOpen(true);
        const QSize there = mTab->current()->cells();
        QTRY_VERIFY(here()->isVisible() && here()->fittingCells().height() < there.height());
        QSize before;
        while (std::exchange(before, here()->fittingCells()) != here()->fittingCells()) { // While it slides up
            QTest::qWait(300);
        }
        QCOMPARE(here()->cells(), there);
        type(here(), u"stty si''ze"_s);
        const QSize now = here()->fittingCells();
        QTRY_VERIFY(has(here(), u"%1 %2"_s.arg(now.height()).arg(now.width())));
        QCOMPARE(here()->cells(), now);
        QTRY_COMPARE(mTab->current()->cells(), now);
        QTRY_COMPARE(shown(mTab->current()), shown(here()));
        mMain->setCurrent(mTab);
        type(mTab->current(), u"stty si''ze"_s);
        QTRY_VERIFY(has(here(), u"%1 %2"_s.arg(there.height()).arg(there.width())));
        QTRY_COMPARE(shown(mTab->current()), shown(here()));
    }

    // A program that asks for the place of the cursor gets one answer and not two
    void answersOnce()
    {
        type(mTab->current(), u"stty raw -echo; printf '\\033[6n'; sleep 0.5; dd bs=100 count=1 2>/dev/null | wc -c | tr -d ' '; stty sane"_s);
        QTRY_VERIFY(has(here(), u"6"_s) || has(here(), u"7"_s)); // Such as ESC[12;1R
        QTRY_COMPARE(shown(mTab->current()), shown(here()));
    }

    // The other window skips what it can not follow, and gets how it looks in the end
    void flood()
    {
        type(mTab->current(), u"clear; yes 'much text' | head -c 5000000; echo d''one"_s);
        QTRY_VERIFY_WITH_TIMEOUT(has(here(), u"done"_s), 30000);
        QTRY_VERIFY(has(mTab->current(), u"done"_s));
        QTRY_COMPARE(shown(mTab->current()), shown(here()));
    }

    // The tab has how busy the other computer is, which comes with the messages that keep the connection
    void load()
    {
        LoadMeter meter;
        const QByteArray memory = "MemTotal:       16000000 kB\nMemFree:          100000 kB\nMemAvailable:    4000000 kB\n";
        QVERIFY(meter.take("cpu  100 0 100 700 100 0 0 0 0 0\ncpu0 1 1 1 1\n", memory).icon().actualSize({14, 14}).isValid());
        ComputerLoad load = meter.take("cpu  130 0 120 745 105 0 0 0 0 0\n", memory); // 50 of 100
        QCOMPARE(load.processor, 50);
        QCOMPARE(load.allMemory, 16'000'000 * qint64(1024));
        QCOMPARE(load.memory, 12'000'000 * qint64(1024));
        QCOMPARE(meter.take("cpu  130 0 120 745 100 0 0 0 0 0\n", memory).processor, 0); // It went back
        const auto pixel = [](const ComputerLoad &shown, int x, int y) { return shown.icon().pixmap(64, 64).toImage().pixelColor(x, y); };
        QCOMPARE(pixel(load, 16, 40), colors().title); // Half of it, and three quarters
        QVERIFY(pixel(load, 16, 25) != pixel(load, 16, 40));
        QCOMPARE(pixel(load, 48, 25), colors().title);
        QVERIFY(pixel(load, 48, 10) != pixel(load, 48, 25));
        load.processor = 95;
        QCOMPARE(pixel(load, 16, 40), colors().noteLine);
        load = meter.take("strange", "MemTotal:\n\n");
        QVERIFY(load.icon().isNull());

        // Each core, and the programs with their names together
        DetailsMeter more;
        const auto process = [](const char *name, int time, int pages) {
            return "7 (" + QByteArray(name) + ") S 1 1 1 0 -1 0 0 0 0 0 " + QByteArray::number(time) + " 10 0 0 20 0 1 0 100 5000 " + QByteArray::number(pages) + " 0";
        };
        more.take("cpu  0 0 0 0 0 0 0 0\ncpu0 0 0 0 0 0 0 0 0\ncpu1 0 0 0 0 0 0 0 0\nintr 5\n", memory, {{1, process("make (all) x", 100, 10)}, {2, process("cc1plus", 5, 100)}});
        const LoadDetails details = more.take("cpu  60 0 0 140 0 0 0 0\ncpu0 50 0 0 50 0 0 0 0\ncpu1 10 0 0 90 0 0 0 0\nintr 5\n", memory + "SwapTotal: 2000 kB\nSwapFree: 500 kB\n",
                                              {{1, process("make (all) x", 110, 10)}, {2, process("cc1plus", 25, 100)}, {3, process("cc1plus", 900, 100)}, {4, "gone"}});
        QCOMPARE(details.cores, QList<qint32>({50, 10}));
        QCOMPARE(details.allSwap, 2000 * 1024);
        QCOMPARE(details.swap, 1500 * 1024);
        QCOMPARE(details.programs.size(), 2);
        QCOMPARE(details.programs[0].name, u"cc1plus"_s);
        QCOMPARE(details.programs[0].count, 2);
        QCOMPARE(details.programs[0].processor, 10.0); // 20 of 200. What the new one took before is not known.
        QCOMPARE(details.programs[1].name, u"make (all) x"_s);
        QCOMPARE(details.programs[0].memory, 20 * details.programs[1].memory);

        // The disks, and what an older one sends, which ends before them
        QCOMPARE(diskPlaces("/dev/mapper/a / ext4 rw 0 0\n/dev/loop1 /snap/x squashfs ro 0 0\n/dev/mapper/a /var/b ext4 ro 0 0\n"
                            "tmpfs /tmp tmpfs rw 0 0\nhost:/x /net nfs rw 0 0\n/dev/sda1 /boot/efi vfat rw 0 0\n/dev/sdb1 /media/my\\040disk ext4 rw 0 0\n\n"),
                 QStringList({u"/"_s, u"/media/my disk"_s}));
        LoadDetails sent = details, got;
        sent.disks.append({u"/"_s, 2000, 500});
        const QByteArray bytes = packMessage(sent);
        QVERIFY(readMessage(bytes, got) && got.programs.size() == 2 && got.disks.size() == 1);
        QCOMPARE(got.disks[0].free, 500);
        LoadDetails old;
        QVERIFY(readMessage(packMessage(details).chopped(qsizetype(sizeof(qint32))), old) && old.programs.size() == 2 && old.disks.isEmpty());

#ifndef Q_OS_LINUX
        QSKIP("The load of the computer is only known on Linux");
#endif
        QTRY_VERIFY_WITH_TIMEOUT(!mTab->icon().isNull(), 8000);

        // The panel below the button, which changes while it is open
        QToolButton button;
        mTab->iconClicked(&button);
        auto *panel = mTab->window()->findChild<LoadPanel *>();
        QVERIFY(panel && panel->isVisible());
        const auto text = [panel]() {
            QStringList all;
            for (const QLabel *label : panel->findChildren<QLabel *>()) {
                all.append(label->isVisible() ? label->text() : QString());
            }
            return all.join(u'|');
        };
        QVERIFY2(text().contains("Processor: "_L1) && text().contains("iB of "_L1), qPrintable(text()));
        QTRY_VERIFY2(text().contains("Programs"_L1) && text().count("iB"_L1) > 6, qPrintable(text()));
        QVERIFY2(text().contains("Free on /: "_L1), qPrintable(text()));
        const QString before = text();
        QTRY_VERIFY(text() != before);
        delete panel;
    }

    void lost()
    {
        type(mTab->current(), u"(sleep 0.3; echo; echo mean''while) &"_s);
        QTest::qWait(100);
        Terminal *terminal = mTab->current();
        cut();
        QTRY_VERIFY(!mTab->isConnected());
        QVERIFY(mTab->icon().isNull());
        QVERIFY(!terminal->isEnabled());
        QVERIFY(state().contains(u"lost"_s));
        QTRY_VERIFY(has(here(), u"meanwhile"_s));
        QVERIFY(!has(terminal, u"meanwhile"_s));
        QTRY_VERIFY(mTab->isConnected());
        QCOMPARE(mTab->current(), terminal);
        QVERIFY(terminal->isEnabled());
        QTRY_VERIFY(has(terminal, u"meanwhile"_s));
        type(terminal, u"echo a''gain"_s);
        QTRY_VERIFY(has(here(), u"again"_s));
        QCOMPARE(mMain->host()->names().size(), 1);
    }

    void severalTerminals()
    {
        Terminal *first = mTab->current();
        QTest::keyClick(first, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(panel()->shared().size(), 2);
        QTRY_VERIFY(mTab->current() && mTab->current() != first);
        QTRY_VERIFY(shown(mTab->current()).startsWith(u'$'));
        type(mTab->current(), u"pwd"_s);
        QTRY_VERIFY(has(here(1), mRepo->path));

        // Their order is the same at both, whoever moves them
        Terminal *second = mTab->current();
        const Terminal *firstHere = here(0), *secondHere = here(1);
        TabBar *tabs = nullptr;
        for (TabBar *bar : mTab->findChildren<TabBar *>()) {
            tabs = bar->isVisible() && bar->count() == 2 && bar->objectName().isEmpty() ? bar : tabs;
        }
        QVERIFY(tabs);

        // Their names and colors follow the folder of the shell
        const QString name = tabs->tabText(0);
        const QImage color = tabs->tabIcon(1).pixmap(10).toImage();
        QVERIFY(!tabs->tabIcon(1).isNull());
        type(second, u"mkdir -p deep; cd deep"_s);
        QTRY_COMPARE(tabs->tabText(1), name + u"/deep"_s);
        QCOMPARE(tabs->tabText(0), name);
        type(second, u"cd /usr/share"_s);
        QTRY_COMPARE(tabs->tabText(1), u"share"_s);
        QVERIFY(tabs->tabIcon(1).pixmap(10).toImage() != color);
        type(second, u"cd "_s + mRepo->path);
        QTRY_COMPARE(tabs->tabText(1), name);
        QCOMPARE(tabs->tabIcon(1).pixmap(10).toImage(), color);

        const int id = tabs->tabData(1).toInt();
        const QPoint from = tabs->tabRect(1).center(), to = tabs->tabRect(0).center() - QPoint(20, 0);
        QTest::mousePress(tabs, Qt::LeftButton, {}, from);
        for (int x = from.x(); x >= to.x(); x -= 5) {
            QMouseEvent move(QEvent::MouseMove, QPointF(x, from.y()), tabs->mapToGlobal(QPointF(x, from.y())), Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(tabs, &move);
        }
        QCOMPARE(here(0), firstHere); // Until it is let go
        panel()->writeCommand(u"ls"_s, mRepo->path, u"Agent"_s, [](const QString &) {}); // The list comes again
        QTRY_COMPARE(panel()->shared().size(), 3);
        QTRY_VERIFY(!panel()->shared()[2].writtenBy.isEmpty());
        QTest::qWait(300);
        QCOMPARE(tabs->tabData(0).toInt(), id);
        QTest::mouseRelease(tabs, Qt::LeftButton, {}, to);
        QTRY_COMPARE(here(0), secondHere);
        QCOMPARE(here(1), firstHere);
        QCOMPARE(mTab->current(), second);
        QTest::qWait(300);
        QCOMPARE(tabs->tabData(0).toInt(), id);
        panel()->findChild<TabBar *>()->moveTab(0, 1);
        QTRY_COMPARE(tabs->tabData(1).toInt(), id);
        QCOMPARE(mTab->current(), second);
        while (panel()->shared().size() > 2) { // That of the agent
            panel()->closeShared(here(2), QString());
        }

        type(second, u"exit"_s);
        QTRY_COMPARE(panel()->shared().size(), 1);
        QTRY_COMPARE(mTab->current(), first);
    }

    // The keyboard stays where the user is, and the next Enter never runs what an agent wrote
    void keyboard()
    {
        type(mTab->current(), u"echo si''ze"_s); // This window decides it
        QTRY_VERIFY(has(here(), u"size"_s));
        const QSize cells = mTab->current()->cells();
        mMain->setCurrent(mMain->workspaces()[0]);
        here()->setFocus();
        QCOMPARE(QApplication::focusWidget(), here());
        cut();
        QTRY_VERIFY(!mTab->isConnected());
        QTRY_VERIFY(mTab->isConnected());
        QTest::qWait(500);
        QCOMPARE(QApplication::focusWidget(), here());
        QCOMPARE(here()->cells(), cells); // Also after the connection was lost
        QCOMPARE(mMain->host()->names().size(), 1);

        // Not in the terminal that is shown there. It gets one of its own.
        mMain->workspaces()[0]->writeCommand(u"touch wrong"_s, mRepo->path, u"Agent"_s, [](const QString &) {});
        QTRY_COMPARE(panel()->shared().size(), 2);
        QTRY_VERIFY(!panel()->shared()[1].writtenBy.isEmpty());
        mMain->setCurrent(mTab);
        QTRY_COMPARE(QApplication::focusWidget(), mTab->current());
        Terminal *first = mTab->current();
        type(first, u"exit"_s);
        QTRY_VERIFY(mTab->current() && mTab->current() != first && has(mTab->current(), u"$ touch wrong"_s));
        QVERIFY(state().contains(u"Agent wrote this command"_s));
        QVERIFY(QApplication::focusWidget() && !qobject_cast<Terminal *>(QApplication::focusWidget()));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        QTest::qWait(300);
        QVERIFY(!QFileInfo::exists(mRepo->path + u"/wrong"_s));
        mTab->current()->setFocus(); // The user clicks in it
        QTest::keyClick(mTab->current(), Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY(panel()->shared()[0].writtenBy.isEmpty());
        type(mTab->current(), u"echo a''gain"_s);
        QTRY_VERIFY(has(here(), u"again"_s));
    }

    // Only SSH gets the password, and it is only asked for when the user connects
    void password()
    {
        setSsh("case \"$*\" in *BatchMode=yes*) echo 'Permission denied (publickey,password).' >&2; exit 255;; esac\n"
               "stty -echo < /dev/tty; printf 'Password: ' > /dev/tty; read answer < /dev/tty\n"
               "[ \"$answer\" = secret ] || { echo 'Permission denied' >&2; exit 255; }");
        cut();
        QTRY_VERIFY(state().contains(u"needs you to log in"_s));
        QTest::qWait(1500);
        QVERIFY(!mTab->isConnected());
        QPushButton *button = nullptr;
        for (QPushButton *one : mTab->findChildren<QPushButton *>()) {
            button = one->text() == "Connect"_L1 ? one : button;
        }
        QVERIFY(button && button->isVisible());
        for (const QString &answer : {u"wrong"_s, u"secret"_s}) {
            button->click();
            Terminal *questions = nullptr;
            auto asked = [&]() {
                for (Terminal *terminal : mTab->findChildren<Terminal *>()) {
                    questions = terminal->isVisible() && terminal->text().contains(u"Password:"_s) ? terminal : questions;
                }
                return questions && !button->isVisible();
            };
            QTRY_VERIFY(asked());
            type(questions, answer);
            QVERIFY(!questions->text().contains(answer));
            QTRY_VERIFY(answer == "wrong"_L1 ? button->isVisible() : mTab->isConnected());
        }
        QTRY_VERIFY(has(mTab->current(), u"again"_s));
        QVERIFY(mTab->current()->isVisible());
    }

    // What an agent could send
    void garbage()
    {
        QLocalSocket socket;
        socket.connectToServer(socketPath());
        socket.write("{\"command\":\"link\",\"version\":1,\"name\":\"other\"}\n\xff\xff\xff\xff\x05zzzz");
        QTRY_VERIFY(socket.canReadLine());
        QTRY_COMPARE(socket.state(), QLocalSocket::UnconnectedState);
        QTRY_COMPARE(mMain->host()->names().size(), 1);
        QVERIFY(mTab->isConnected());
    }

    void turnedOff()
    {
        setSsh();
        mMain->host()->setAllowed(false);
        QTRY_VERIFY(!mTab->isConnected());
        QVERIFY(mMain->host()->names().isEmpty() && !QFileInfo(linkProgram()).isSymLink());
        QTRY_VERIFY(state().contains(u"not let in"_s));
        type(here(), u"echo s''till"_s);
        QTRY_VERIFY(has(here(), u"still"_s));
        QCOMPARE(here()->cells(), here()->isVisible() ? here()->fittingCells() : here()->cells());
        mMain->host()->setAllowed(true);
        QTRY_VERIFY_WITH_TIMEOUT(mTab->isConnected(), 20000);
    }

    // The tab is there again after a restart, and connects by itself
    void openedAgain()
    {
        const QString file = mTab->file();
        QCOMPARE(RemoteTab::addressIn(file), u"ben@desk:2222"_s);
        mTab->saveAll();
        RemoteTab again(file);
        again.show();
        QTRY_VERIFY(again.isConnected() && again.current());
        QTRY_COMPARE(shown(again.current()), shown(here()));
        QCOMPARE(mMain->host()->names().size(), 2);
    }
};

QTEST_MAIN(TestRemote)
#include "test_remote.moc"
