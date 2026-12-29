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

#include "agentclient.h"
#include "askdialog.h"
#include "diffview.h"
#include "mainwindow.h"
#include "reposet.h"
#include "temprepo.h"
#include <QSettings>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QListWidget>
#include <QLocalSocket>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextBlock>

using namespace Qt::StringLiterals;

// Uses the program itself from a shell, as an agent does
class TestAgents : public QObject
{
    Q_OBJECT

private:
    struct Output { int code = -1; QString out, err; };

    QTemporaryDir mDir;
    std::unique_ptr<TempRepo> mRepo;
    std::unique_ptr<MainWindow> mWindow;
    QString mSettings;
    QString mTree;

    // The window is in this process, so it has to go on while the command runs
    Output shell(const QString &commandLine, const QProcessEnvironment &env = QProcessEnvironment::systemEnvironment())
    {
        QProcess process;
        process.setWorkingDirectory(mRepo->path);
        process.setProcessEnvironment(env);
        process.start(u"sh"_s, {u"-c"_s, commandLine});
        [&]() { QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, 10000); }();
        return {process.exitCode(), QString::fromUtf8(process.readAllStandardOutput()),
                QString::fromUtf8(process.readAllStandardError())};
    }
    QString program(const QString &command) const
    {
        const QStringList parts = command.split(u' ');
        return u"%1 %2 --window %3 --name Tester %4"_s.arg(QStringLiteral(PROGRAM), parts[0], windowIdFor(mSettings),
                                                          parts.mid(1).join(u' '));
    }
    QString shown() const { return mWindow->viewer()->view()->toPlainText(); }

private slots:
    void initTestCase()
    {
        qputenv("XDG_RUNTIME_DIR", mDir.path().toUtf8());
        mRepo = std::make_unique<TempRepo>(u"with space"_s);
        mRepo->write(u"src/net.cpp"_s, numbered(1, 300));
        mRepo->write(u"other.txt"_s, "other\n");
        mRepo->commit("Start");
        mRepo->git({"worktree", "add", "-q", "-b", "work", "../tree"});
        mTree = QDir::cleanPath(mRepo->path + u"/../tree"_s);
        mRepo->write(u"src/net.cpp"_s, numbered(1, 100) + "retry\n" + numbered(101, 300));
        mSettings = mDir.filePath(u"settings.ini"_s);
        mWindow = std::make_unique<MainWindow>(mSettings);
        mWindow->show();
        mWindow->addRepo(mRepo->path);
        QTRY_VERIFY(shown().contains(u"retry"_s));
    }
    void cleanupTestCase() { mWindow.reset(); }

    void needsTheUser()
    {
        QVERIFY(!mWindow->agents()->allowed());
        Output output = shell(program(u"status"_s));
        QCOMPARE(output.code, 1);
        QVERIFY(output.out.isEmpty() && output.err.contains(u"has not allowed"_s));
        for (QPushButton *button : mWindow->findChildren<QPushButton *>()) {
            if (button->text() == u"Allow"_s) {
                QVERIFY(button->isVisible());
                button->click();
                QVERIFY(!button->isVisible());
            }
        }
        QVERIFY(mWindow->agents()->allowed());
        output = shell(program(u"status"_s));
        QCOMPARE(output.code, 0);
        QVERIFY(output.out.contains(u"- %1/src/net.cpp\n  its changes since main"_s.arg(mRepo->path))
                || output.out.contains(u"- %1/src/net.cpp\n  its changes that are not committed"_s.arg(mRepo->path)));
    }

    void show()
    {
        mWindow->setFollow(true);
        const Location before = mWindow->viewer()->current();
        Output output = shell(program(u"show src/net.cpp:101-103 --note 'The <b>retry</b>' '%1/other.txt' src/net.cpp --changes"_s
                                      .arg(mTree)));
        QCOMPARE(output.err, QString());
        QCOMPARE(output.code, 0);
        QVERIFY(output.out.contains(u"1. %1/src/net.cpp lines 101-103: retry"_s.arg(mRepo->path)));
        QTRY_VERIFY(shown().contains(u"The <b>retry</b>\nretry\nline 101"_s));
        QCOMPARE(mWindow->model()->repos().size(), 2); // The worktree was added
        QVERIFY(!mWindow->follow());

        auto next = [&](int key) { QTest::keyClick(mWindow.get(), Qt::Key(key), Qt::AltModifier); };
        next(Qt::Key_Down);
        QTRY_COMPARE(shown(), u"other"_s);
        QCOMPARE(mWindow->viewer()->current().repo->path(), mTree);
        next(Qt::Key_Down);
        QTRY_VERIFY(shown().startsWith(u"@@"_s));
        next(Qt::Key_Home);
        QVERIFY(mWindow->viewer()->current().isSameFile(before));
        QVERIFY(mWindow->follow());

        output = shell(program(u"show src/net.cpp:5 --commit HEAD . --commit HEAD"_s));
        QCOMPARE(output.code, 0);
        QTRY_VERIFY(shown().startsWith(u"line 1\n"_s) && !shown().contains(u"retry"_s));
        next(Qt::Key_Down);
        QTRY_VERIFY(shown().contains(u"  Start\n"_s));
        QCOMPARE(shell(program(u"clear"_s)).code, 0);

        // What is wrong is said, and what is right is shown anyway
        output = shell(program(u"show nothing.txt src/net.cpp:9999 /dev/null other.txt --commit nope other.txt"_s));
        QCOMPARE(output.code, 1);
        QVERIFY(output.err.contains(u"nothing.txt does not exist"_s));
        QVERIFY(output.err.contains(u"net.cpp only has 301 lines"_s));
        QVERIFY(output.err.contains(u"/dev/null is not in a git repository"_s));
        QVERIFY(output.err.contains(u"nope is not a commit"_s));
        QTRY_COMPARE(shown(), u"other"_s);
        QCOMPARE(shell(program(u"show --note x"_s)).code, 1);
        QCOMPARE(shell(program(u"show other.txt --run x"_s)).code, 1);
        mWindow->clearPlaces();
    }

    void copyAttachAndWait()
    {
        Viewer *viewer = mWindow->viewer();
        viewer->open({mWindow->model()->repos()[0], u"src/net.cpp"_s, true});
        QTRY_VERIFY(shown().startsWith(u"line 1\n"_s));
        QTextCursor cursor(viewer->view()->document()->findBlockByNumber(9));
        cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, 3); // To the start of line 13
        viewer->view()->setTextCursor(cursor);

        mWindow->agents()->setAllowed(false);
        AskDialog copy(mWindow->agents(), viewer, {}, QString(), nullptr);
        copy.setAttribute(Qt::WA_DeleteOnClose, false);
        copy.findChild<QPlainTextEdit *>()->setPlainText(u"Make this faster"_s);
        copy.findChildren<QPushButton *>().last()->click();
        QVERIFY(mWindow->agents()->allowed()); // Copying it gives access
        QVERIFY(mWindow->findChildren<QCheckBox *>().size() > 0);
        const QString text = QGuiApplication::clipboard()->text();
        QVERIFY(text.startsWith(u"Make this faster\n\n"_s));
        QVERIFY(text.contains(u"- %1/src/net.cpp lines 10-12\n  the whole file; repository %1, branch main\n"_s.arg(mRepo->path)));

        // An agent that only has the text runs the line with attach
        QString line;
        const auto rows = text.split(u'\n');
        for (const QString &row : rows) {
            line = row.contains(u" attach "_s) ? row : line;
        }
        line.replace(shellQuoted(programPath()), QStringLiteral(PROGRAM)); // This test is not the program
        Output output = shell(line);
        QCOMPARE(output.err, QString());
        QVERIFY(output.out.contains(u"selected: lines 10-12"_s));
        QVERIFY(output.out.contains(u"repowatch wait"_s));

        // Then it waits and gets what is sent
        QProcess waiting;
        waiting.setWorkingDirectory(mTree);
        waiting.start(u"sh"_s, {u"-c"_s, program(u"wait"_s)});
        QTRY_COMPARE(mWindow->agents()->waiting().size(), 1);
        QCOMPARE(mWindow->agents()->waiting()[0].name, u"Tester in tree"_s);
        AskDialog ask(mWindow->agents(), viewer, {}, QString(), nullptr);
        ask.setAttribute(Qt::WA_DeleteOnClose, false);
        ask.findChild<QPlainTextEdit *>()->setPlainText(u"And å now?"_s);
        QCOMPARE(ask.findChild<QComboBox *>()->currentText(), u"Tester in tree"_s);
        ask.findChildren<QPushButton *>().first()->click();
        QTRY_COMPARE(waiting.state(), QProcess::NotRunning);
        QCOMPARE(waiting.exitCode(), 0);
        const QString got = QString::fromUtf8(waiting.readAllStandardOutput());
        QVERIFY(got.startsWith(u"And å now?\n\nThis is about"_s));
        QVERIFY(mWindow->agents()->waiting().isEmpty());

        // One that is stopped does not wait any more, and turning off the access ends it
        waiting.start(QStringLiteral(PROGRAM), {u"wait"_s, u"--window"_s, windowIdFor(mSettings)});
        QTRY_COMPARE(mWindow->agents()->waiting().size(), 1);
        waiting.kill();
        QTRY_VERIFY(mWindow->agents()->waiting().isEmpty());
        waiting.waitForFinished();
        waiting.start(QStringLiteral(PROGRAM), {u"wait"_s, u"--window"_s, windowIdFor(mSettings)});
        QTRY_COMPARE(mWindow->agents()->waiting().size(), 1);

        // It comes back when the window was started again
        mWindow->agents()->sayRestart();
        mWindow->close();
        mWindow.reset();
        QTest::qWait(300);
        mWindow = std::make_unique<MainWindow>(mSettings);
        mWindow->show();
        QTRY_COMPARE(mWindow->agents()->waiting().size(), 1);
        QCOMPARE(waiting.state(), QProcess::Running);

        mWindow->agents()->setAllowed(false);
        QTRY_COMPARE(waiting.state(), QProcess::NotRunning);
        QCOMPARE(waiting.exitCode(), 1);
        mWindow->agents()->setAllowed(true);
    }

    void comments()
    {
        Viewer *viewer = mWindow->viewer();
        mWindow->agents()->setAllowed(true);
        mWindow->setFollow(false);
        viewer->open({mWindow->model()->repos()[0], u"src/net.cpp"_s});
        QTRY_VERIFY(shown().contains(u"retry"_s) && !shown().contains(u"line 50\n"_s));

        // Select with the mouse on the line numbers
        DiffView *view = viewer->view();
        const int row = int(shown().left(shown().indexOf(u"retry"_s)).count(u'\n'));
        QTextCursor cursor(view->document()->findBlockByNumber(row));
        const int y = view->cursorRect(cursor).center().y();
        const int height = view->cursorRect(cursor).height();
        QWidget *gutter = view->findChild<QWidget *>(u"gutter"_s);
        QTest::mousePress(gutter, Qt::LeftButton, {}, QPoint(5, y));
        QTest::mouseMove(gutter, QPoint(5, y + height));
        QTest::mouseRelease(gutter, Qt::LeftButton, {}, QPoint(5, y + height));
        QCOMPARE(view->selection().firstLine, 101);
        QCOMPARE(view->selection().code.split(u'\n')[0], u"+ retry"_s);

        viewer->startComment();
        auto *box = viewer->findChild<QPlainTextEdit *>(u"wish"_s);
        QVERIFY(box->isVisible());
        box->setPlainText(u"Only three times"_s);
        QTest::keyClick(box, Qt::Key_Return);
        QVERIFY(!box->isVisible());
        QCOMPARE(viewer->comments().size(), 1);

        // It stays at its line when others come before it
        mRepo->write(u"src/net.cpp"_s, "new\nnew\n" + numbered(1, 100) + "retry\n" + numbered(101, 300));
        QTRY_COMPARE(viewer->comments()[0].location.firstLine, 103);

        AskDialog dialog(mWindow->agents(), viewer, {}, QString());
        QVERIFY(dialog.text().contains(u"net.cpp lines 103-104"_s));
        QVERIFY(dialog.text().contains(u"```\n+ retry\n  line 101\n```\nOnly three times"_s));
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.findChildren<QPushButton *>().last()->click(); // Copy
        QVERIFY(QGuiApplication::clipboard()->text().contains(u"Only three times"_s));
        QVERIFY(viewer->comments()[0].sent);
        QVERIFY(!AskDialog(mWindow->agents(), viewer, {}, QString()).text().contains(u"Only three times"_s));

        // Also after a restart
        mWindow->close();
        mWindow.reset();
        mWindow = std::make_unique<MainWindow>(mSettings);
        mWindow->show();
        QCOMPARE(mWindow->viewer()->comments().size(), 1);
        QCOMPARE(mWindow->viewer()->comments()[0].code, u"+ retry\n  line 101"_s);
        mWindow->viewer()->setComments({});
    }

    void check()
    {
        auto check = [&](const QByteArray &text) {
            mRepo->write(u"../set.md"_s, text);
            return shell(QStringLiteral(PROGRAM) + u" check ../set.md"_s);
        };
        Output output = check("# Two\n- [a](<with space>): The first\n- [b](tree)\n");
        QCOMPARE(output.code, 0);
        QVERIFY(output.out.startsWith(u"Two, 2 in the set:\n- %1: ok, The first\n"_s.arg(mRepo->path)));
        QVERIFY(output.out.contains(u"nothing says what it is"_s));
        output = check("- [a](nothere)\n- [c](.)\n");
        QCOMPARE(output.code, 1);
        QVERIFY(output.err.contains(u"does not exist"_s) && output.err.contains(u"not a git repository"_s));
        QVERIFY(check("Text\n").err.contains(u"- [firmware](../firmware)"_s));
    }

    // The program itself: a plain start goes on where it was, also when it was stopped the hard way
    void lastWindow()
    {
        QTemporaryDir home;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"XDG_CONFIG_HOME"_s, home.path());
        env.insert(u"XDG_RUNTIME_DIR"_s, home.path());
        mRepo->write(u"../two.md"_s, "# Two\n- [a](<with space>): The first\n- [b](tree)\n");
        const QString set = QFileInfo(mRepo->path + u"/../two.md"_s).canonicalFilePath();
        QString status;
        auto run = [&](const QStringList &arguments, const QString &command) {
            QProcess window;
            window.setProcessEnvironment(env);
            window.start(QStringLiteral(PROGRAM), arguments);
            auto ready = [&]() { return shell(QStringLiteral(PROGRAM) + u" status"_s, env).err.contains(u"has not allowed"_s)
                                        || shell(QStringLiteral(PROGRAM) + u" status"_s, env).code == 0; };
            QTRY_VERIFY_WITH_TIMEOUT(ready(), 10000);
            if (!command.isEmpty()) {
                QCOMPARE(shell(QStringLiteral(PROGRAM) + command, env).code, 0);
                QTest::qWait(1500); // Until it is saved
            }
            status = shell(QStringLiteral(PROGRAM) + u" status"_s, env).out;
            window.kill();
            window.waitForFinished();
        };
        QSettings(settingsForSet(set).replace(QFileInfo(settingsForSet(u"x"_s)).dir().path(), home.path() + u"/RepoWatch/sets"_s),
                  QSettings::IniFormat).setValue(u"agents"_s, true);
        run({set}, u" show src/net.cpp:20 --note Here"_s);
        QVERIFY(status.contains(u"net.cpp"_s));
        run({}, {});
        QVERIFY2(status.contains(u"net.cpp"_s) && status.contains(mTree), qPrintable(status));
        run({u"--main"_s}, {});
        QVERIFY(!status.contains(mTree));
        run({}, {});
        QVERIFY(!status.contains(mTree));
    }

    void failsClearly()
    {
        Output output = shell(QStringLiteral(PROGRAM) + u" attach nothere"_s);
        QCOMPARE(output.code, 1);
        QVERIFY(output.err.contains(u"No RepoWatch window with the ID nothere is open"_s));
        QCOMPARE(QFile::permissions(socketPath(windowIdFor(mSettings))) & 0x0077, QFile::Permissions());
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        if (!QFileInfo(u"/proc/1/fd"_s).isReadable()) { // Root can read everything
            env.insert(u"XDG_RUNTIME_DIR"_s, u"/proc/1/fd"_s);
            output = shell(program(u"status"_s), env);
            QCOMPARE(output.code, 1);
            QVERIFY2(output.err.contains(u"sandbox"_s), qPrintable(output.err));
        }

        // Without a display too
        env = QProcessEnvironment::systemEnvironment();
        env.remove(u"QT_QPA_PLATFORM"_s);
        env.remove(u"DISPLAY"_s);
        env.remove(u"WAYLAND_DISPLAY"_s);
        QCOMPARE(shell(program(u"status"_s), env).code, 0);
        QVERIFY(shell(QStringLiteral(PROGRAM) + u" --help"_s, env).out.contains(u"show <place>"_s));
    }

    void startedAgain()
    {
        mWindow->hide();
        Output output = shell(QStringLiteral(PROGRAM) + u" --settings "_s + mSettings);
        QCOMPARE(output.code, 0);
        QVERIFY(mWindow->isVisible());
    }

    void garbage()
    {
        QLocalSocket socket;
        socket.connectToServer(socketPath(windowIdFor(mSettings)));
        QVERIFY(socket.waitForConnected());
        socket.write("not json\n");
        QTRY_VERIFY(socket.canReadLine());
        QVERIFY(socket.readLine().contains("\"ok\":false"));
        QLocalSocket large;
        large.connectToServer(socketPath(windowIdFor(mSettings)));
        QVERIFY(large.waitForConnected());
        large.write(QByteArray(3 << 20, 'x'));
        QTRY_COMPARE(large.state(), QLocalSocket::UnconnectedState);
    }
};

QTEST_MAIN(TestAgents)
#include "test_agents.moc"
