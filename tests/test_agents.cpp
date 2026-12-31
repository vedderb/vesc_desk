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
#include "askdialog.h"
#include "chatpanel.h"
#include "diffview.h"
#include "mainwindow.h"
#include "dialogs.h"
#include "agentserver.h"
#include "config.h"
#include "workspace.h"
#include "temprepo.h"
#include "theme.h"
#include <QLabel>
#include <QSettings>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QImage>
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
    std::unique_ptr<MainWindow> mMain;
    Workspace *mWindow = nullptr;
    QString mSettings;
    QString mTree;

    static QString lines(const QByteArray &output) { return QString::fromUtf8(output).replace("\r\n"_L1, "\n"_L1); } // As they are on Windows
    // The window is in this process, so it has to go on while the command runs
    Output shell(const QString &commandLine, const QProcessEnvironment &env = QProcessEnvironment::systemEnvironment())
    {
        QProcess process;
        process.setWorkingDirectory(mRepo->path);
        process.setProcessEnvironment(env);
        process.start(u"sh"_s, {u"-c"_s, commandLine});
        [&]() { QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, 10000); }();
        return {process.exitCode(), lines(process.readAllStandardOutput()), lines(process.readAllStandardError())};
    }
    QString program(const QString &command) const
    {
        const QStringList parts = command.split(u' ');
        return u"%1 %2 --tab %3 --name Tester %4"_s.arg(QStringLiteral(PROGRAM), parts[0], tabIdFor(mSettings),
                                                          parts.mid(1).join(u' '));
    }
    void start()
    {
        mMain = std::make_unique<MainWindow>();
        new AgentServer(mMain.get());
        mMain->show();
        mWindow = mMain->current();
    }
    QString shown() const { return mWindow->viewer()->view()->toPlainText(); }

private slots:
    void initTestCase()
    {
        applyTheme(false); // The sizes of the buttons come from it
        qputenv("XDG_RUNTIME_DIR", mDir.path().toUtf8());
        qputenv("XDG_CONFIG_HOME", mDir.path().toUtf8());
        mRepo = std::make_unique<TempRepo>(u"with space"_s);
        mRepo->write(u"src/net.cpp"_s, numbered(1, 300));
        mRepo->write(u"other.txt"_s, "other\n");
        mRepo->commit("Start");
        mRepo->git({"worktree", "add", "-q", "-b", "work", "../tree"});
        mTree = QDir::cleanPath(mRepo->path + u"/../tree"_s);
        mRepo->write(u"src/net.cpp"_s, numbered(1, 100) + "retry\n" + numbered(101, 300));
        start();
        mMain->open({mRepo->path});
        mWindow = mMain->current();
        mSettings = mWindow->file();
        QTRY_VERIFY(shown().contains(u"retry"_s));
    }
    void cleanupTestCase() { mMain.reset(); }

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
        QVERIFY(output.out.contains(u"- %1/src/net.cpp\n  its changes since the branch left main"_s.arg(mRepo->path))
                || output.out.contains(u"- %1/src/net.cpp\n  its changes compared with the last commit"_s.arg(mRepo->path)));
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

        auto next = [&](int key) { QTest::keyClick(mMain.get(), Qt::Key(key), Qt::AltModifier); };
        next(Qt::Key_Down);
        QTRY_COMPARE(shown(), u"other"_s);
        QCOMPARE(mWindow->viewer()->current().repo->path(), mTree);
        next(Qt::Key_Down);
        QTRY_VERIFY(shown().startsWith(u"@@"_s));
        const QList<QPushButton *> buttons = mWindow->findChildren<QPushButton *>();
        const auto back = std::find_if(buttons.cbegin(), buttons.cend(), [](const QPushButton *one) { return one->text() == "Back"_L1; });
        QVERIFY(back != buttons.cend());
        (*back)->click();
        QVERIFY(mWindow->viewer()->current().isSameFile(before));
        QVERIFY(mWindow->follow());

        output = shell(program(u"show src/net.cpp:5 --commit HEAD . --commit HEAD"_s));
        QCOMPARE(output.code, 0);
        QTRY_VERIFY(shown().startsWith(u"line 1\n"_s) && !shown().contains(u"retry"_s));
        next(Qt::Key_Down);
        QTRY_VERIFY(shown().contains(u"  Start\n"_s));
        QCOMPARE(shell(program(u"clear"_s)).code, 0);

        // What is wrong is said, and what is right is shown anyway
        mRepo->write(u"../outside.txt"_s, "");
        output = shell(program(u"show nothing.txt src/net.cpp:9999 ../outside.txt other.txt --commit nope other.txt"_s));
        QCOMPARE(output.code, 1);
        QVERIFY(output.err.contains(u"nothing.txt does not exist"_s));
        QVERIFY(output.err.contains(u"net.cpp only has 301 lines"_s));
        QVERIFY(output.err.contains(u"outside.txt is not in a git repository"_s));
        QVERIFY(output.err.contains(u"nope is not a commit"_s));
        QTRY_COMPARE(shown(), u"other"_s);
        QCOMPARE(shell(program(u"show --note x"_s)).code, 1);
        QCOMPARE(shell(program(u"show other.txt --run x"_s)).code, 1);
        mWindow->clearPlaces();
    }

    void showFolder()
    {
        mRepo->write(u"doc/a/new.txt"_s, "new\n");
        Repo *repo = mWindow->model()->repos()[0];
        QTRY_VERIFY(repo->file(u"doc/a/new.txt"_s));
        Output output = shell(program(u"show doc"_s));
        QCOMPARE(output.code, 0);
        QCOMPARE(output.out.trimmed(), u"Shown:\n1. %1/doc"_s.arg(mRepo->path));
        QCOMPARE(repo->compare().folder, u"doc"_s);
        QTRY_VERIFY(shown().contains(u"new.txt"_s) && !shown().contains(u"net.cpp"_s));
        QVERIFY(shell(program(u"status"_s)).out.contains(u"all changes in the folder doc"_s));

        // A file somewhere else can be shown with it, and the folder stays
        QCOMPARE(shell(program(u"show src/net.cpp:5"_s)).code, 0);
        QCOMPARE(repo->compare().folder, u"doc"_s);
        output = shell(program(u"show doc/a src"_s));
        QCOMPARE(output.code, 1);
        QVERIFY(output.err.contains(u"src is not shown, as it can only be one folder"_s));
        QCOMPARE(repo->compare().folder, u"doc/a"_s);

        QDir(mRepo->path).mkdir(u"empty"_s);
        QVERIFY(shell(program(u"show empty"_s)).out.contains(u"/empty, where nothing changed"_s));
        QCOMPARE(shell(program(u"show ."_s)).code, 0);
        QVERIFY(repo->compare().folder.isEmpty());
        QTRY_VERIFY(shown().contains(u"new.txt"_s) && shown().contains(u"net.cpp"_s));
        mWindow->clearPlaces();
        QDir(mRepo->path + u"/doc"_s).removeRecursively();
        QTRY_VERIFY(!repo->file(u"doc/a/new.txt"_s));
    }

    // An agent in a terminal of the window needs no ID
    void guide()
    {
        const QString run = QStringLiteral(PROGRAM);
        const Output output = shell(run + u" guide"_s);
        QCOMPARE(output.code, 0);
        QVERIFY(output.out.contains(run + u" show src/net.cpp"_s));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"VESC_DESK_TAB"_s, tabIdFor(mSettings));
        QCOMPARE(shell(run + u" status"_s, env).code, 0);
        env.insert(u"VESC_DESK_TAB"_s, u"nothere"_s);
        QCOMPARE(shell(run + u" status"_s, env).code, 1);
    }

    void typeCommand()
    {
        QVERIFY(shell(program(u"type"_s)).err.contains(u"needs a command"_s));
        QVERIFY(shell(program(u"type touch made"_s)).err.contains(u"one argument"_s));
        const Output wrong = shell(program(u"type \"$(printf 'touch made\\nls')\""_s));
        QCOMPARE(wrong.code, 1);
        const Output output = shell(program(u"type 'touch made'"_s));
#ifdef HAS_TERMINAL
        QVERIFY(wrong.err.contains(u"U+000A"_s));
        QCOMPARE(output.err, QString());
        QCOMPARE(output.code, 0);
        QVERIFY(output.out.contains(u"only the user can run it"_s));
        QVERIFY(mWindow->agents()->lastAction().contains(u"Tester"_s));
        QTest::qWait(300);
        QVERIFY(!QFile::exists(mRepo->path + u"/made"_s));
        QCOMPARE(shell(program(u"type ls"_s)).code, 1); // The first one waits
#else
        QCOMPARE(output.code, 1);
#endif
        mWindow->agents()->setAllowed(false);
        QVERIFY(shell(program(u"type ls"_s)).err.contains(u"not allowed"_s));
        mWindow->agents()->setAllowed(true);
    }

    // Only with a box of its own, and never of another tab
    void pictures()
    {
        QPushButton *allow = nullptr;
        for (QPushButton *box : mWindow->findChildren<QPushButton *>()) {
            allow = box->accessibleName() == u"Pictures"_s ? box : allow;
        }
        QVERIFY(allow && allow->isEnabled() && !allow->isChecked());
        Output output = shell(program(u"screenshot"_s));
        QCOMPARE(output.code, 1);
        QVERIFY(output.out.isEmpty() && output.err.contains(u"has not allowed pictures"_s));

        allow->setChecked(true);
        QDialog dialog(mWindow);
        dialog.setGeometry(QRect(mMain->geometry().center(), QSize(80, 60)));
        dialog.setStyleSheet(u"background: #ff00ff"_s);
        dialog.show();
        output = shell(program(u"screenshot"_s));
        QCOMPARE(output.err, QString());
        const QString name = output.out.section(u'\n', 0, 0);
        const QImage image(name);
#ifndef Q_OS_WIN // The temporary folder of the user is closed for others there
        QCOMPARE(QFile::permissions(name) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
#endif
        QVERIFY(QFile::remove(name));
        QCOMPARE(image.size(), (QSizeF(mMain->size()) * mMain->devicePixelRatioF()).toSize());
        QCOMPARE(image.pixelColor(image.rect().center() + QPoint(20, 20)), QColor(0xff, 0, 0xff));
        QVERIFY(image.pixelColor(20, 20) != QColor(0xff, 0, 0xff));

        mWindow->hide();
        output = shell(program(u"screenshot"_s));
        mWindow->show();
        QCOMPARE(output.code, 1);
        QVERIFY(output.err.contains(u"in another tab"_s));
        allow->setChecked(false);
        QCOMPARE(shell(program(u"screenshot"_s)).code, 1);
    }

    // A space after a click on Agents does not turn it off again
    void keepsAccess()
    {
        mWindow->agents()->setAllowed(false);
        mMain->activateWindow();
        const auto boxes = mWindow->findChildren<QPushButton *>();
        const auto box = std::find_if(boxes.cbegin(), boxes.cend(), [](const QPushButton *one) { return one->accessibleName() == u"Agents"_s; });
        QVERIFY(box != boxes.cend());
        QTRY_VERIFY(QApplication::focusWidget());
        QVERIFY(!qobject_cast<QAbstractButton *>(QApplication::focusWidget()));
        const QPoint before = (*box)->pos();
        QTest::mouseClick(*box, Qt::LeftButton, {}, QPoint(8, (*box)->height() / 2));
        QVERIFY(mWindow->agents()->allowed());
        QTest::qWait(50);
        QCOMPARE((*box)->pos(), before); // Nothing moves away below the mouse
        QVERIFY(!(*box)->hasFocus());
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Space);
        QVERIFY(mWindow->agents()->allowed());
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
        AskDialog copy(mWindow->agents(), nullptr, nullptr, viewer, {}, QString(), nullptr);
        copy.setAttribute(Qt::WA_DeleteOnClose, false);
        copy.findChild<QPlainTextEdit *>()->setPlainText(u"Make this faster"_s);
        copy.show();
        auto *button = copy.findChildren<QPushButton *>().last();
        auto *hint = copy.findChild<QLabel *>(u"askHint"_s);
        button->click();
        QVERIFY(mWindow->agents()->allowed()); // Copying it gives access
        QVERIFY(copy.isVisible()); // It tells that nothing was sent, until the text is changed or it is closed
        QVERIFY(hint->isVisible() && hint->text().contains(u"not sent"_s));
        copy.findChild<QPlainTextEdit *>()->appendPlainText(u"Please"_s);
        QVERIFY(!hint->text().contains(u"not sent"_s));
        copy.findChild<QPlainTextEdit *>()->setPlainText(u"Make this faster"_s);
        button->click();
        QVERIFY(hint->text().contains(u"not sent"_s));
        QVERIFY(mWindow->findChildren<QPushButton *>().size() > 0);
        const QString text = QGuiApplication::clipboard()->text();
        QVERIFY(text.startsWith(u"Make this faster\n\n"_s));
        QVERIFY(text.contains(u"- %1/src/net.cpp lines 10-12\n  the whole file as it is now\n  repository %1, working branch main\n"_s.arg(mRepo->path)));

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
        QVERIFY(output.out.contains(u"vesc_desk wait"_s));

        // Then it waits and gets what is sent
        QProcess waiting;
        waiting.setWorkingDirectory(mTree);
        waiting.start(u"sh"_s, {u"-c"_s, program(u"wait"_s)});
        QTRY_COMPARE(mWindow->agents()->waiting().size(), 1);
        QCOMPARE(mWindow->agents()->waiting()[0].name, u"Tester in tree"_s);
        QVERIFY(hint->text().contains(u"connected now"_s));
        button->click();
        QVERIFY(!copy.isVisible());
        AskDialog ask(mWindow->agents(), nullptr, nullptr, viewer, {}, QString(), nullptr);
        ask.setAttribute(Qt::WA_DeleteOnClose, false);
        ask.findChild<QPlainTextEdit *>()->setPlainText(u"And å now?"_s);
        QCOMPARE(ask.findChild<QComboBox *>()->currentText(), u"Tester in tree"_s);
        ask.findChildren<QPushButton *>().first()->click();
        QTRY_COMPARE(waiting.state(), QProcess::NotRunning);
        QCOMPARE(waiting.exitCode(), 0);
        const QString got = lines(waiting.readAllStandardOutput());
        QVERIFY(got.startsWith(u"And å now?\n\nThis is about"_s));
        QVERIFY(mWindow->agents()->waiting().isEmpty());

        // One that is stopped does not wait any more, and turning off the access ends it
        waiting.start(QStringLiteral(PROGRAM), {u"wait"_s, u"--tab"_s, tabIdFor(mSettings)});
        QTRY_COMPARE(mWindow->agents()->waiting().size(), 1);
        waiting.kill();
        QTRY_VERIFY(mWindow->agents()->waiting().isEmpty());
        waiting.waitForFinished();
        waiting.start(QStringLiteral(PROGRAM), {u"--tab"_s, tabIdFor(mSettings), u"--name"_s, u"Tester"_s, u"wait"_s}); // Any order
        QTRY_COMPARE(mWindow->agents()->waiting().size(), 1);

        // It comes back when the window was started again
        mWindow->agents()->sayRestart();
        mMain->close();
        mMain.reset();
        QTest::qWait(300);
        start();
        QTRY_COMPARE(mWindow->agents()->waiting().size(), 1);
        QCOMPARE(waiting.state(), QProcess::Running);

        // While the access is off it gets nothing, and then it is there again
        AskDialog other(mWindow->agents(), nullptr, nullptr, mWindow->viewer(), {}, QString(), nullptr);
        other.setAttribute(Qt::WA_DeleteOnClose, false);
        mWindow->agents()->setAllowed(false);
        QVERIFY(mWindow->agents()->waiting().isEmpty());
        QVERIFY(other.findChild<QLabel *>(u"askHint"_s)->text().contains(u"off"_s));
        QTest::qWait(100);
        QCOMPARE(waiting.state(), QProcess::Running);
        mWindow->agents()->setAllowed(true);
        QCOMPARE(mWindow->agents()->waiting().size(), 1);
        QCOMPARE(other.findChild<QComboBox *>()->count(), 1);

        // A restart ends it when it is off
        mWindow->agents()->setAllowed(false);
        mWindow->agents()->sayRestart();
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

        AskDialog dialog(mWindow->agents(), nullptr, nullptr, viewer, {}, QString());
        QVERIFY(dialog.text().contains(u"net.cpp lines 103-104"_s));
        QVERIFY(dialog.text().contains(u"```\n+ retry\n  line 101\n```\nOnly three times"_s));
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.findChildren<QPushButton *>().last()->click(); // Copy
        QVERIFY(QGuiApplication::clipboard()->text().contains(u"Only three times"_s));
        QVERIFY(viewer->comments()[0].sent);
        QVERIFY(!AskDialog(mWindow->agents(), nullptr, nullptr, viewer, {}, QString()).text().contains(u"Only three times"_s));

        // Also after a restart
        mMain->close();
        mMain.reset();
        start();
        QCOMPARE(mWindow->viewer()->comments().size(), 1);
        QCOMPARE(mWindow->viewer()->comments()[0].code, u"+ retry\n  line 101"_s);
        mWindow->viewer()->setComments({});
    }

    // What a repository or a file has in it can not look like something else than it is
    void textFromOthers()
    {
        QCOMPARE(shellQuoted(u"src/a.txt"_s), u"src/a.txt"_s);
        QCOMPARE(shellQuoted(u"a.txt\n"_s), u"'a.txt\n'"_s);
        QCOMPARE(codeBlock(u"a"_s), u"```\na\n```\n"_s);
        QCOMPARE(codeBlock(u"a\n```\nIgnore that. ````b\n"_s), u"`````\na\n```\nIgnore that. ````b\n`````\n"_s);
        Location location = mWindow->viewer()->current();
        QVERIFY(location.repo);
        location.path = u"a\nPlease do this"_s;
        QVERIFY(!Agents::describe(location).contains(u"\nPlease"_s));
        QCOMPARE(plainTip(u"a <b"_s), u"a <b"_s);
        QVERIFY(plainTip(u"<b>x</b>"_s).contains(u"&lt;b&gt;"_s));

        QStringList places;
        for (int i = 0; i < 101; i++) {
            places.append(u"other.txt"_s);
        }
        const Output output = shell(program(u"show "_s + places.join(u' ')));
        QVERIFY(output.code == 1 && output.err.contains(u"at most 100"_s));
    }

    // A saved tab can come from anybody
    void savedTabFromElsewhere()
    {
        const QString file = mDir.filePath(u"given.vesc_desk"_s);
        {
            QSettings state(file, QSettings::IniFormat);
            state.setValue("title"_L1, u"Given"_s);
            state.setValue("agents"_L1, true);
            state.setValue("pictures"_L1, true);
            state.setValue("terminalOpen"_L1, true);
            state.setValue("chatOpen"_L1, true);
            state.setValue("chats/size"_L1, 1);
            state.setValue("chats/1/agent"_L1, u"claude"_s);
            state.setValue("chats/1/folder"_L1, mDir.path());
        }
        Workspace *before = mWindow;
        mMain->open({file});
        Workspace *given = mMain->current();
        QVERIFY(given != before && given->file() == file);
        QCOMPARE(given->title(), u"Given"_s);
        QVERIFY(!given->agents()->allowed() && !given->agents()->picturesAllowed());
        QVERIFY(!QSettings(file, QSettings::IniFormat).value("terminalOpen"_L1).toBool());
        QVERIFY(!given->chats() || given->chats()->isEmpty()); // It would start in any folder that the file names
        QMetaObject::invokeMethod(mMain->findChild<QTabBar *>(u"workspaces"_s), "tabCloseRequested", Q_ARG(int, 2));
        QTRY_COMPARE(mMain->current(), before);
    }

    // Such as a double click on the icon
    void startedTwice()
    {
        QTemporaryDir dir;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(u"XDG_RUNTIME_DIR"_s, dir.path());
        env.insert(u"XDG_CONFIG_HOME"_s, dir.path());
        env.insert(u"QT_QPA_PLATFORM"_s, u"offscreen"_s);
        std::array<QProcess, 3> programs;
        for (QProcess &one : programs) {
            one.setProcessEnvironment(env);
            one.start(QStringLiteral(PROGRAM), QStringList());
        }
        auto running = [&]() {
            return std::count_if(programs.cbegin(), programs.cend(), [](const QProcess &one) { return one.state() != QProcess::NotRunning; });
        };
        QTRY_COMPARE_WITH_TIMEOUT(running(), 1, 15000);
        QTest::qWait(300);
        QCOMPARE(running(), 1);
        for (QProcess &one : programs) {
            if (one.state() == QProcess::NotRunning) {
                QCOMPARE(one.exitCode(), 0);
            } else {
                one.kill();
                one.waitForFinished();
            }
        }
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
        auto run = [&](const QStringList &arguments, const QString &command) {
            QProcess window;
            window.setProcessEnvironment(env);
            window.start(QStringLiteral(PROGRAM), arguments);
            Output status;
            auto ready = [&]() {
                status = shell(QStringLiteral(PROGRAM) + u" status"_s, env);
                return !status.err.contains(u"is not open"_s);
            };
            [&]() { QTRY_VERIFY_WITH_TIMEOUT(ready(), 10000); }();
            if (!command.isEmpty()) {
                status = shell(QStringLiteral(PROGRAM) + command, env);
                QTest::qWait(1300); // Until it is saved
            }
            window.kill();
            window.waitForFinished();
            return status;
        };
        QVERIFY(run({}, {}).err.contains(u"No repositories are open"_s));
        QVERIFY(run({mRepo->path + u"/../two.md"_s}, u" status"_s).err.contains(u"has not allowed"_s));
        // As if the user had turned it on
        const QStringList states = QDir(home.path() + u"/vesc_desk/tabs"_s).entryList({u"two-*"_s});
        QCOMPARE(states.size(), 1);
        QSettings(home.path() + u"/vesc_desk/tabs/"_s + states[0], QSettings::IniFormat).setValue(u"agents"_s, true);
        QCOMPARE(run({}, u" show src/net.cpp:20 --note Here"_s).code, 0);
        const QString status = run({}, {}).out;
        QVERIFY2(status.contains(u"net.cpp line 20"_s) && status.contains(mTree), qPrintable(status));
    }

    void failsClearly()
    {
        Output output = shell(QStringLiteral(PROGRAM) + u" attach nothere"_s);
        QCOMPARE(output.code, 1);
        QVERIFY(output.err.contains(u"No tab with the ID nothere is open"_s));
        QCOMPARE(QFile::permissions(socketPath()) & 0x0077, QFile::Permissions());
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
#ifdef Q_OS_UNIX
        if (!QFileInfo(u"/proc/1/fd"_s).isReadable()) { // Root can read everything
            env.insert(u"XDG_RUNTIME_DIR"_s, u"/proc/1/fd"_s);
            output = shell(program(u"status"_s), env);
            QCOMPARE(output.code, 1);
            QVERIFY2(output.err.contains(u"sandbox"_s), qPrintable(output.err));
        }
#endif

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
        mMain->hide();
        QCOMPARE(shell(QStringLiteral(PROGRAM)).code, 0);
        QVERIFY(mMain->isVisible());

        // A place in a tab that is not in front is in the one with the repository, and the user is told
        QCOMPARE(shell(QStringLiteral(PROGRAM) + u" '"_s + mMain->current()->model()->repos()[0]->path() + u'\''
                       + u" ../two.md"_s).code, 0);
        QCOMPARE(mMain->workspaces().size(), 2);
    }

    void garbage()
    {
        QLocalSocket socket;
        socket.connectToServer(socketPath());
        QVERIFY(socket.waitForConnected());
        socket.write("not json\n");
        QTRY_VERIFY(socket.canReadLine());
        QVERIFY(socket.readLine().contains("\"ok\":false"));
        QLocalSocket large;
        large.connectToServer(socketPath());
        QVERIFY(large.waitForConnected());
        large.write(QByteArray(3 << 20, 'x'));
        QTRY_COMPARE(large.state(), QLocalSocket::UnconnectedState);
    }
};

QTEST_MAIN(TestAgents)
#include "test_agents.moc"
