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

#include "agentchat.h"
#include "askdialog.h"
#include "chatentries.h"
#include "chatpage.h"
#include "diffview.h"
#include "repo.h"
#include "repomodel.h"
#include "tabbar.h"
#include "temprepo.h"
#include "terminalpanel.h"
#include "theme.h"
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSignalSpy>
#include <QSplitter>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>
#include <csignal>

using namespace Qt::StringLiterals;

// With tests/fakeagent.cpp instead of a real agent
class TestChat : public QObject
{
    Q_OBJECT

    using Entry = AgentChat::Entry;
    QTemporaryDir mDir; // With the agent

    static QString lastText(const AgentChat &chat) { return chat.entries().isEmpty() ? QString() : chat.entries().last().text; }

    template <typename Widget> static Widget *findWith(const QWidget *parent, const QString &text)
    {
        for (Widget *widget : parent->findChildren<Widget *>()) {
            if (widget->text() == text && widget->isVisible()) {
                return widget;
            }
        }
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        applyTheme(false);
        qputenv("PATH", mDir.path().toUtf8() + ':' + qgetenv("PATH"));
        qputenv("XDG_DATA_HOME", mDir.path().toUtf8()); // Not the adapters of the user
    }

    void init()
    {
        QVERIFY(QFile::link(QStringLiteral(FAKE_AGENT), mDir.filePath(u"claude-agent-acp"_s)));
    }

    void cleanup()
    {
        QFile::remove(mDir.filePath(u"claude-agent-acp"_s));
        QFile::remove(mDir.filePath(u"loggedout"_s));
    }

    void conversation()
    {
        AgentChat chat(u"claude"_s, mDir.path(), u"tab"_s);
        QCOMPARE(chat.name(), u"Claude"_s);
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QCOMPARE(chat.session(), QString()); // There is nothing to go on with yet
        QTRY_COMPARE(chat.earlier().size(), 1); // Not itself and not those in other folders
        QCOMPARE(chat.earlier()[0].title, u"Why the whistle is late"_s);
        QCOMPARE(chat.options().size(), 2);

        QFile file(mDir.filePath(u"with space.txt"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        chat.send({u"hello"_s, {{QImage(10, 10, QImage::Format_RGB32)}}, {file.fileName()}});
        QCOMPARE(chat.state(), AgentChat::Working);
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QCOMPARE(chat.entries().size(), 2); // The parts of the answer are one
        QCOMPARE(chat.entries()[0].kind, Entry::User);
        QCOMPARE(chat.entries()[0].pictures.size(), 1);
        QCOMPARE(lastText(chat), u"Got: hello + image/png + with space.txt"_s);
        QCOMPARE(chat.contextUsed(), 0.125);
        QVERIFY(!chat.session().isEmpty());

        chat.setOption(u"mode"_s, u"plan"_s);
        QTRY_COMPARE(chat.options()[1].value, u"plan"_s);
        chat.send({u"plan"_s});
        QTRY_COMPARE(chat.plan().size(), 3);
    }

    void permission()
    {
        AgentChat chat(u"claude"_s, mDir.path(), u"tab"_s);
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        for (const QString &choice : {u"no"_s, u"yes"_s}) {
            chat.send({u"change"_s});
            QTRY_COMPARE(chat.questions().size(), 1);
            const AgentChat::Question question = chat.questions()[0];
            QCOMPARE(question.choices.size(), 3);
            QCOMPARE(question.step, u"t2"_s);
            chat.answer(question.id, choice);
            QVERIFY(chat.questions().isEmpty());
            QTRY_COMPARE(chat.state(), AgentChat::Idle);
            const auto step = std::find_if(chat.entries().crbegin(), chat.entries().crend(), [](const Entry &entry) { return entry.id == "t2"_L1; });
            QCOMPARE(step->status, choice == "yes"_L1 ? u"completed"_s : u"failed"_s);
            QCOMPARE(step->changes.size(), 1); // From before the last update, which only had the status
            QCOMPARE(step->line, 12);
        }

        // What can not be seen is shown
        chat.send({u"command"_s});
        QTRY_COMPARE(chat.questions().size(), 1);
        QCOMPARE(lastText(chat), u"make"_s);
        QCOMPARE(chat.entries().last().command, u"make [U+202E]flash"_s);

        // Stopping answers it too
        chat.stop();
        QVERIFY(chat.questions().isEmpty());
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QCOMPARE(chat.entries().last().kind, Entry::Info);
    }

    void stopAndWait()
    {
        AgentChat chat(u"claude"_s, mDir.path(), u"tab"_s);
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        chat.send({u"wait"_s});
        chat.send({u"after"_s});
        QCOMPARE(chat.waiting().size(), 1);
        QTRY_COMPARE(chat.entries().size(), 2);
        chat.stop();
        QTRY_COMPARE(lastText(chat), u"Got: after"_s);
        QVERIFY(chat.waiting().isEmpty());
        QCOMPARE(chat.entries()[1].status, u"cancelled"_s);
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
    }

    void goOn()
    {
        const QString id = u"11111111-2222-3333-4444-555555555555"_s;
        AgentChat chat(u"claude"_s, mDir.path(), u"tab"_s);
        chat.setSession(id);
        QCOMPARE(chat.session(), id); // Also when it is never started
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QCOMPARE(chat.entries().size(), 5);
        QCOMPARE(chat.entries()[0].text, u"What is 1 + 1?"_s);
        QCOMPARE(chat.entries()[1].text, u"It is **2**."_s);
        QCOMPARE(chat.entries()[3].kind, Entry::Info); // It was stopped
        QCOMPARE(chat.entries()[4].status, u"cancelled"_s);
        QCOMPARE(chat.session(), id);

        // It ends by itself, and goes on
        chat.send({u"end"_s});
        QTRY_COMPARE(chat.state(), AgentChat::Failed);
        QVERIFY2(chat.problem().contains("Something went wrong"_L1), qPrintable(chat.problem()));
        QCOMPARE(chat.session(), id);
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QCOMPARE(chat.entries().size(), 5);

        chat.open(QString());
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QVERIFY(chat.entries().isEmpty());
        chat.open(u"gone"_s);
        QTRY_COMPARE(chat.state(), AgentChat::Failed);
        chat.open(QString());
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
    }

    void notReady()
    {
        QFile::remove(mDir.filePath(u"claude-agent-acp"_s));
        AgentChat chat(u"claude"_s, mDir.path(), u"tab"_s);
        chat.start();
        QCOMPARE(chat.state(), AgentChat::Missing);
        // In the folder for them, as the archive has it
        const QString folder = AgentChat::adapterFolder() + u"/claude-agent-acp-1.0"_s;
        QVERIFY(folder.startsWith(mDir.path()));
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(QFile::link(QStringLiteral(FAKE_AGENT), folder + u"/claude-agent-acp"_s));
        QFile flag(folder + u"/loggedout"_s);
        QVERIFY(flag.open(QIODevice::WriteOnly));
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::LoggedOut);
        QVERIFY(flag.remove()); // The user logged in
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QVERIFY(QDir(AgentChat::adapterFolder()).removeRecursively());
    }

    void page()
    {
        ChatPage page(u"claude"_s, mDir.path(), u"tab"_s);
        page.resize(700, 600);
        page.show();
        QVERIFY(QTest::qWaitForWindowActive(&page));
        page.start();
        QTRY_VERIFY(findWith<QLabel>(&page, u"Claude in "_s + QFileInfo(mDir.path()).fileName()));
        auto *input = page.findChild<ChatInput *>();
        input->setFocus();
        const int low = input->height();
        QTest::keyClicks(input, u"change"_s);
        QTest::keyClick(input, Qt::Key_Return, Qt::ShiftModifier);
        QVERIFY(input->height() > low);
        QTest::keyClick(input, Qt::Key_Backspace);
        QTest::keyClick(input, Qt::Key_Return);
        QVERIFY(input->toPlainText().isEmpty());

        // The question has the change, and typing does not answer it
        QTRY_VERIFY(page.findChild<ChatQuestion *>());
        auto *question = page.findChild<ChatQuestion *>();
        QVERIFY(question->findChild<DiffView *>());
        QVERIFY(input->hasFocus());
        QTest::keyClick(input, Qt::Key_Return);
        QCOMPARE(page.chat()->questions().size(), 1);
        QTest::mouseClick(findWith<QPushButton>(question, u"Yes"_s), Qt::LeftButton);
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        QTRY_VERIFY(!page.findChild<ChatQuestion *>());

        // Links are only told to the window
        QSignalSpy links(&page, &ChatPage::linkClicked);
        QTRY_VERIFY(page.findChildren<ChatText *>().last()->toPlainText().contains("the change"_L1));
        const ChatText *text = page.findChildren<ChatText *>().last();
        QTextCursor cursor = text->document()->find(u"change"_s);
        cursor.setPosition(cursor.selectionStart() + 1);
        QTest::mouseClick(text->viewport(), Qt::LeftButton, Qt::NoModifier, text->cursorRect(cursor).center());
        QCOMPARE(links.count(), 1);
        QCOMPARE(links[0][0].toString(), u"src/kettle.cpp:12"_s);
        QVERIFY(text->height() >= text->cursorRect(cursor).bottom()); // All of it can be seen

        // A form
        QVERIFY(page.send(u"ask"_s));
        QTRY_VERIFY(page.findChild<ChatQuestion *>());
        question = page.findChild<ChatQuestion *>();
        findWith<QRadioButton>(question, u"Blue"_s)->click();
        question->findChild<QLineEdit *>()->setText(u" or not"_s);
        findWith<QPushButton>(question, u"Answer"_s)->click();
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        QCOMPARE(lastText(*page.chat()), u"accept blueor not"_s);

        // Pictures and files
        QMimeData data;
        data.setImageData(QImage(300, 200, QImage::Format_RGB32));
        emit input->pasted(&data);
        QMimeData files;
        files.setUrls({QUrl::fromLocalFile(QStringLiteral(FAKE_AGENT))});
        emit input->pasted(&files);
        auto *send = findWith<QPushButton>(&page, u"Send"_s);
        QVERIFY(send && send->isEnabled());
        send->click();
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        QCOMPARE(lastText(*page.chat()), u"Got: image/png + "_s + QFileInfo(QStringLiteral(FAKE_AGENT)).fileName());
        QVERIFY(!send->isEnabled());
        QTest::keyClicks(input, u"wait"_s);
        QTest::keyClick(input, Qt::Key_Return);
        QVERIFY(page.isBusy());
        QTest::keyClick(input, Qt::Key_Escape);
        QTRY_VERIFY(!page.isBusy());
        page.showAgain();
    }

    // Beside the terminals, and it goes on after a restart
    void inPanel()
    {
        TempRepo one;
        QThreadPool pool;
        Repo repo(one.path, {}, &pool);
        RepoModel model;
        model.addRepo(&repo);
        QTemporaryDir dir;
        QSettings settings(dir.filePath(u"state"_s), QSettings::IniFormat);
        const auto make = [&](QSplitter &splitter) {
            splitter.setOrientation(Qt::Vertical);
            splitter.addWidget(new QWidget);
            auto *panel = new TerminalPanel(&model);
            panel->setSplitter(&splitter);
            splitter.addWidget(panel);
            splitter.resize(800, 600);
            splitter.show();
            panel->load(settings);
            return panel;
        };
        {
            QSplitter splitter;
            TerminalPanel *panel = make(splitter);
            panel->startChat(u"claude"_s, one.path, one.path);
            const auto *tabs = panel->findChild<TabBar *>();
            QCOMPARE(tabs->count(), 2);
            QTRY_VERIFY(tabs->tabText(1).endsWith(u" · Claude chat"_s));
            ChatPage *page = panel->findChild<ChatPage *>();
            QTRY_COMPARE(page->chat()->state(), AgentChat::Idle);
            QCOMPARE(panel->programs().size(), 1);
            QVERIFY(panel->programs()[0].isAgent && !panel->programs()[0].isBusy);
            QVERIFY(panel->mayEnd(QString())); // Nothing would be interrupted, so it does not ask
            QVERIFY(panel->mayRestart());

            // Ask sends to it
            auto *ask = new AskDialog(nullptr, panel, nullptr, {}, u"hello"_s); // Deletes itself
            ask->show();
            auto *send = findWith<QPushButton>(ask, u"Send"_s);
            QVERIFY(send);
            send->click();
            QTRY_COMPARE(page->chat()->entries().size(), 2);
            QVERIFY(lastText(*page->chat()).startsWith("Got: hello"_L1));
            page->setDraft(u"half written"_s);
            panel->reset(); // Only about terminals
            QCOMPARE(tabs->count(), 2);
            panel->save(settings);
        }
        {
            QSplitter splitter;
            TerminalPanel *panel = make(splitter);
            ChatPage *page = panel->findChild<ChatPage *>();
            QVERIFY(page);
            QCOMPARE(page->draft(), u"half written"_s);
            QTRY_COMPARE(page->chat()->entries().size(), 5); // As the agent has it
            const QSignalSpy wanted(panel, &TerminalPanel::fileWanted);
            one.write(u"src/a b.cpp"_s, "x\n");
            for (const QString &link : {u"src/a%20b.cpp:3"_s, u"src/a b.cpp#L3"_s, QUrl::fromLocalFile(one.path + u"/src/a b.cpp"_s).toString(QUrl::FullyEncoded) + u":3"_s,
                                        u"src/none.cpp"_s, u"javascript:alert(1)"_s}) {
                emit page->linkClicked(link);
            }
            QCOMPARE(wanted.count(), 3);
            for (const QList<QVariant> &arguments : wanted) {
                QCOMPARE(arguments[0].toString(), one.path + u"/src/a b.cpp"_s);
                QCOMPARE(arguments[1].toInt(), 3);
            }
        }
        model.removeRepo(&repo);
    }

    void differences()
    {
        const auto text = [](const Diff &diff) {
            QStringList lines;
            for (const DiffLine &line : diff.lines) {
                lines.append((line.kind == DiffLine::Added ? u"+"_s : line.kind == DiffLine::Removed ? u"-"_s : line.kind == DiffLine::Hunk ? u"@"_s : u" "_s)
                             + line.text + u':' + QString::number(line.oldNumber) + u':' + QString::number(line.newNumber));
            }
            return lines.join(u' ');
        };
        QCOMPARE(text(diffOf(u"a\nb\nc"_s, u"a\nB\nx\nc\n"_s, u"f"_s, 10)), u" a:10:10 -b:11:0 +B:0:11 +x:0:12  c:12:13"_s);
        QCOMPARE(text(diffOf(QString(), u"a\n"_s, u"f"_s, 1)), u"+a:0:1"_s);
        QCOMPARE(text(diffOf(u"a\n"_s, QString(), u"f"_s, 1)), u"-a:1:0"_s);
        QCOMPARE(text(diffOf(u"a\nb"_s, u"a"_s, u"f"_s, 0)), u" a:0:0 -b:0:0"_s);
        QCOMPARE(text(diffOf(u"1\n2\n3\n4\n5\n6\n7\n8\n9\n10"_s, u"x\n2\n3\n4\n5\n6\n7\n8\n9\ny"_s, u"f"_s, 1)),
                 u"-1:1:0 +x:0:1  2:2:2  3:3:3  4:4:4 @…:0:0  7:7:7  8:8:8  9:9:9 -10:10:0 +y:0:10"_s);
    }
};

QTEST_MAIN(TestChat)
#include "test_chat.moc"
