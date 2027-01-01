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

#include "agentchat.h"
#include "askdialog.h"
#include "chatentries.h"
#include "chatpage.h"
#include "chatpanel.h"
#include "diffview.h"
#include "partsplitter.h"
#include "repo.h"
#include "repomodel.h"
#include "tabbar.h"
#include "temprepo.h"
#include "terminal.h"
#include "terminalpanel.h"
#include "theme.h"
#include "tools.h"
#include "workspace.h"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QCompleter>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSplitter>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <csignal>
#include <memory>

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
    static bool isAsked(const ChatPage &page) // The question is there a moment before it can be seen
    {
        const auto *question = page.findChild<ChatQuestion *>();
        return question && question->isVisible();
    }

    bool writeAnswers(const QString &name, const QByteArray &lines) // As Claude Code saves them
    {
        QFile file(mDir.filePath(u"projects/"_s + name));
        return QDir().mkpath(QFileInfo(file).path()) && file.open(QIODevice::WriteOnly) && file.write(lines) > 0;
    }
    static QByteArray answer(const QByteArray &id, const QByteArray &model, const QDateTime &time, int input, int output, int read, int write, int writeHour)
    {
        const auto number = [](int value) { return QByteArray::number(value); };
        return "{\"type\":\"assistant\",\"timestamp\":\"" + time.toString(Qt::ISODateWithMs).toUtf8() + "\",\"requestId\":\"r\",\"message\":{\"id\":\"" + id
            + "\",\"model\":\"" + model + "\",\"usage\":{\"input_tokens\":" + number(input) + ",\"output_tokens\":" + number(output) + ",\"cache_read_input_tokens\":"
            + number(read) + ",\"cache_creation_input_tokens\":" + number(write) + ",\"cache_creation\":{\"ephemeral_1h_input_tokens\":" + number(writeHour) + "}}}}\n";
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
        QFile::remove(mDir.filePath(u"other"_s));
        QFile::remove(mDir.filePath(u"many"_s));
        const QDir dir(mDir.path());
        for (const QString &name : dir.entryList({u"deleted-*"_s})) {
            QFile::remove(dir.filePath(name));
        }
    }

    void deleteEarlier()
    {
        QFile many(mDir.filePath(u"many"_s));
        QVERIFY(many.open(QIODevice::WriteOnly));
        // One is open in a terminal, and another one in a tab where it was not started again yet
        QVERIFY(QDir(mDir.path()).mkpath(u"claude/sessions"_s));
        QFile running(mDir.filePath(u"claude/sessions/%1.json"_s.arg(QCoreApplication::applicationPid())));
        QVERIFY(running.open(QIODevice::WriteOnly));
        running.write("{\"sessionId\":\"old3\",\"kind\":\"interactive\"}");
        running.close();
        // One is from the desktop app, one does not say it and one is from a terminal
        QVERIFY(QDir(mDir.path()).mkpath(u"claude/projects/here"_s));
        const auto write = [&](const QString &id, const QByteArray &line) {
            QFile file(mDir.filePath(u"claude/projects/here/%1.jsonl"_s.arg(id)));
            return file.open(QIODevice::WriteOnly) && file.write("{\"type\":\"summary\"}\n" + line) > 0;
        };
        QVERIFY(write(u"old6"_s, "{\"message\":\"" + QByteArray(300000, 'a') + "\",\"entrypoint\":\"claude-desktop\"}\n"));
        QVERIFY(write(u"old7"_s, "{}\n"));
        QVERIFY(write(u"old8"_s, "{\"message\":\"\\\"entrypoint\\\":\\\"claude-desktop\\\"\",\"entrypoint\":\"cli\"}\n"));
        const QByteArray configBefore = qgetenv("CLAUDE_CONFIG_DIR");
        qputenv("CLAUDE_CONFIG_DIR", mDir.filePath(u"claude"_s).toUtf8());
        const auto restore = qScopeGuard([&]() { configBefore.isNull() ? qunsetenv("CLAUDE_CONFIG_DIR") : qputenv("CLAUDE_CONFIG_DIR", configBefore); });
        AgentChat waits(u"claude"_s, mDir.path(), u"tab"_s);
        waits.setSession(u"old5"_s);

        ChatPage page(new AgentChat(u"claude"_s, mDir.path(), u"tab"_s));
        page.resize(500, 700);
        page.show();
        page.chat()->start();
        AgentChat second(u"claude"_s, mDir.path(), u"tab"_s);
        second.start();
        QTRY_COMPARE(page.chat()->earlier().size(), 11);
        QTRY_COMPARE(second.earlier().size(), 11);
        const auto crosses = [&]() {
            QList<QToolButton *> found;
            for (QToolButton *button : page.findChildren<QToolButton *>()) {
                if (button->toolTip() == "Delete this conversation"_L1 && button->isEnabled() && button->isVisible()) {
                    found.append(button);
                }
            }
            return found;
        };
        QString asked;
        const auto press = [&](QAbstractButton *button, QMessageBox::StandardButton answer) {
            QTimer::singleShot(0, &page, [&, answer]() {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                asked = box ? box->text() : QString();
                if (box) {
                    box->button(answer)->click();
                }
            });
            button->click();
        };
        QTRY_COMPARE(crosses().size(), 4); // Of 8 in the list
        press(crosses()[0], QMessageBox::No);
        QVERIFY(asked.contains(u"Why the whistle is late"_s));
        QTest::qWait(100);
        QCOMPARE(page.chat()->earlier().size(), 11);
        press(crosses()[0], QMessageBox::Yes);
        QTRY_COMPARE(page.chat()->earlier().size(), 10);
        QCOMPARE(page.chat()->earlier()[0].id, u"old9"_s);
        QTRY_COMPARE(second.earlier().size(), 10); // It is not offered there any more either
        QTRY_COMPARE(crosses().size(), 4);

        page.chat()->deleteEarlier({u"else"_s, u"old3"_s, u"old5"_s, u"old6"_s, u"old7"_s});
        auto *all = findWith<QPushButton>(&page, u"Delete All 6…"_s);
        QVERIFY(all);
        press(all, QMessageBox::Yes);
        QVERIFY(asked.contains(u"all 6"_s));
        QTRY_COMPARE(page.chat()->earlier().size(), 4);
        for (const AgentChat::Earlier &one : page.chat()->earlier()) {
            QVERIFY((QStringList{u"old3"_s, u"old5"_s, u"old6"_s, u"old7"_s}).contains(one.id));
        }
        QVERIFY(page.chat()->deletable().isEmpty());
        QVERIFY(!QFile::exists(mDir.filePath(u"deleted-else"_s)));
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

    // What is written while it works is read after the step or the text that it is at
    void writeWhileItWorks()
    {
        AgentChat chat(u"claude"_s, mDir.path(), u"tab"_s);
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        const auto texts = [&]() {
            QStringList all;
            for (const AgentChat::Entry &entry : chat.entries()) {
                all.append(entry.text);
            }
            return all;
        };
        QStringList expected;
        for (const auto &[start, first] : {std::pair(u"steps"_s, u"sleep 5"_s), std::pair(u"essay"_s, u"About kettles and tea"_s)}) {
            expected.append({start, first, u"one"_s, u"two"_s, u"Read: one + two"_s});
            chat.send({start});
            QTRY_VERIFY(first.startsWith(chat.entries().last().text) && chat.entries().last().text.size() > 5);
            chat.send({u"one"_s});
            QTest::qWait(50);
            QCOMPARE(chat.waiting().size(), 1);
            chat.send({u"two"_s});
            QTRY_COMPARE(chat.state(), AgentChat::Idle);
            QCOMPARE(texts(), expected);
            QVERIFY(chat.waiting().isEmpty());
        }

        // It forgets what it did not read when it is stopped, so that is sent again
        chat.send({u"steps"_s});
        QTRY_COMPARE(chat.entries().last().kind, AgentChat::Entry::Step);
        chat.send({u"one"_s});
        QTest::qWait(50);
        chat.stop();
        QTRY_COMPARE(lastText(chat), u"Got: one"_s);
        expected.append({u"steps"_s, u"sleep 5"_s, u"Stopped"_s, u"one"_s, u"Got: one"_s});
        QCOMPARE(texts(), expected);

        // It was done when this came
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        chat.send({u"first"_s});
        chat.send({u"second"_s});
        QTRY_COMPARE(lastText(chat), u"Got: second"_s);
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        expected.append({u"first"_s, u"Got: first"_s, u"second"_s, u"Got: second"_s});
        QCOMPARE(texts(), expected);

        // Commands are for when it is done
        chat.send({u"steps"_s});
        QTRY_COMPARE(chat.entries().last().kind, AgentChat::Entry::Step);
        chat.send({u"/compact"_s});
        chat.send({u"one"_s});
        chat.send({u"two"_s});
        QTRY_COMPARE(lastText(chat), u"Got: /compact"_s);
        expected.append({u"steps"_s, u"sleep 5"_s, u"one"_s, u"two"_s, u"Read: one + two"_s, u"/compact"_s, u"Got: /compact"_s});
        QCOMPARE(texts(), expected);
    }

    void usage()
    {
        QVERIFY(writeAnswers(u"a/one.jsonl"_s, answer("1", "claude-opus-5-6", QDateTime::currentDateTimeUtc(), 0, 1'000'000, 0, 0, 0)));
        const QByteArray configBefore = qgetenv("CLAUDE_CONFIG_DIR");
        qputenv("CLAUDE_CONFIG_DIR", mDir.path().toUtf8());
        const auto restore = qScopeGuard([&]() { configBefore.isNull() ? qunsetenv("CLAUDE_CONFIG_DIR") : qputenv("CLAUDE_CONFIG_DIR", configBefore); });
        ChatPage page(new AgentChat(u"claude"_s, mDir.path(), u"tab"_s));
        page.resize(500, 400);
        page.show();
        page.chat()->start();
        QTRY_VERIFY(findWith<QToolButton>(&page, u"Usage 42 %"_s)); // The one with 90 % started again
        findWith<QToolButton>(&page, u"Usage 42 %"_s)->click();
        QWidget *panel = QApplication::activePopupWidget();
        QVERIFY(panel && panel->objectName() == "usagePanel"_L1);
        const auto texts = [&]() {
            QStringList all;
            for (const QLabel *label : panel->findChildren<QLabel *>()) {
                all.append(label->text());
            }
            return all;
        };
        QCOMPARE(texts()[1], u"11 %"_s);
        QTRY_COMPARE(texts()[1], u"12 %"_s); // It asked again
        QCOMPARE(texts()[0], u"5-hour limit"_s);
        QVERIFY(texts()[2].startsWith("Starts again "_L1));
        QCOMPARE(texts()[3], u"2 h 0 min of 5 h"_s);
        QCOMPARE(texts()[7], u"Day 3 of 7"_s);
        QCOMPARE(texts().mid(8, 4), QStringList({u"Fable weekly"_s, u"0 %"_s, u"Not started"_s, QString()}));
        QTRY_COMPARE(texts().mid(12), QStringList({u"Extra usage"_s, u"Off"_s, u"Cost without a plan"_s, u"Prices of "_s + QLocale().toString(page.chat()->cost().checked, u"d MMM yyyy"_s),
                                                   u"Last 24 hours"_s, u"$20"_s, u"Last 30 days, saved since "_s + QLocale().toString(QDate::currentDate(), u"d MMM"_s), u"$20"_s}));
        panel->close();
    }

    void canCost()
    {
        const QDir folder(mDir.filePath(u"paying"_s));
        QVERIFY(QDir().mkpath(folder.path()));
        QVERIFY(QFile::link(QStringLiteral(FAKE_AGENT), folder.filePath(u"claude-agent-acp"_s)));
        const QByteArray pathBefore = qgetenv("PATH");
        qputenv("PATH", folder.path().toUtf8() + ':' + pathBefore);
        const auto restore = qScopeGuard([&]() { qputenv("PATH", pathBefore); });
        QFile extra(folder.filePath(u"extra"_s)), paid(folder.filePath(u"paid"_s));
        QVERIFY(extra.open(QIODevice::WriteOnly) && paid.open(QIODevice::WriteOnly));

        ChatPage page(new AgentChat(u"claude"_s, mDir.path(), u"tab"_s));
        page.show();
        AgentChat *chat = page.chat();
        chat->start();
        QTRY_COMPARE(chat->state(), AgentChat::CanCost);
        QCOMPARE(chat->billing().paidLogin, u"Anthropic API key (ANTHROPIC_API_KEY)"_s);
        chat->send({u"hello"_s});
        QVERIFY(chat->entries().isEmpty() && chat->waiting().isEmpty());
        chat->accept(QString()); // For extra usage and not for the key
        QCOMPARE(chat->state(), AgentChat::CanCost);
        AgentChat other(u"claude"_s, mDir.path(), u"tab"_s);
        other.start();
        QTRY_COMPARE(other.state(), AgentChat::CanCost);
        findWith<QPushButton>(&page, u"Use It Anyway"_s)->click();
        QCOMPARE(chat->state(), AgentChat::Idle);
        QCOMPARE(other.state(), AgentChat::Idle); // It is for all of them

        // With a plan, where extra usage is turned off and on again
        QVERIFY(paid.remove() && extra.remove());
        AgentChat plan(u"claude"_s, mDir.path(), u"tab"_s);
        plan.start();
        QTRY_COMPARE(plan.state(), AgentChat::Idle);
        QCOMPARE(plan.billing(), (AgentChat::Billing{{}, AgentChat::Billing::Off}));
        QVERIFY(extra.open(QIODevice::WriteOnly));
        plan.askLimits();
        QTRY_COMPARE(plan.state(), AgentChat::CanCost); // It was accepted before, but was off since then
        QVERIFY(plan.billing().paidLogin.isEmpty());
        QVERIFY(extra.remove());
        plan.askLimits();
        QTRY_COMPARE(plan.state(), AgentChat::Idle);

        // What was written while it worked waits too
        QVERIFY(extra.open(QIODevice::WriteOnly));
        plan.askLimits(); // The answer comes while it works
        plan.send({u"hello"_s});
        plan.send({u"and more"_s});
        QTRY_COMPARE(plan.state(), AgentChat::CanCost);
        QCOMPARE(plan.waiting().size(), 1);
        plan.accept(QString());
        QCOMPARE(plan.state(), AgentChat::Working);
        QVERIFY(plan.waiting().isEmpty());
        QTRY_COMPARE(plan.state(), AgentChat::Idle);
    }

    void tokenCost()
    {
        const QByteArray prices = "# A note of seven words is no model\nchecked 2026-12-30\n"
                                  "big 0 4 20 0.2 5 8\nsmall 0 1 2 3 4 5\nsmall 100000 10 20 30 40 50\n";
        const QDateTime now = QDateTime::currentDateTimeUtc();
        QDir(mDir.filePath(u"projects"_s)).removeRecursively();
        QCOMPARE(readTokenCost(mDir.path(), prices, now), (TokenCost{.isRead = true, .checked = QDate(2026, 12, 30)})); // Nothing is there
        const QDateTime before = now.addDays(-10);
        QVERIFY(writeAnswers(u"a/one.jsonl"_s, "{\"type\":\"user\",\"message\":\"the \\\"usage\\\" of it\"}\n"
                             + answer("1", "big", now, 1'000'000, 1, 0, 0, 0) // A part of it, then all
                             + answer("1", "big", now, 1'000'000, 1'000'000, 10'000'000, 3'000'000, 2'000'000)
                             + answer("2", "<synthetic>", now, 5, 5, 0, 0, 0)
                             + answer("3", "big-20261224", now.addDays(-40), 1'000'000, 0, 0, 0, 0)));
        QVERIFY(writeAnswers(u"a/one/subagents/two.jsonl"_s, answer("1", "big", now, 1'000'000, 1'000'000, 10'000'000, 3'000'000, 2'000'000) // A copy
                             + answer("4", "small-20261224", before, 99'999, 0, 0, 0, 0)
                             + answer("5", "small", before, 50'000, 0, 50'000, 0, 0)
                             + answer("6", "other", now, 50'000, 0, 50'000, 0, 0) + "{\"type\":\"assistant\",\"message\":{\"usage\""));
        TokenCost cost = readTokenCost(mDir.path(), prices, now);
        QCOMPARE(cost.day, 4 + 20 + 2 + 5 + 16.);
        QCOMPARE(cost.month, cost.day + 0.099999 + 0.5 + 1.5);
        QCOMPARE(cost.since.toSecsSinceEpoch(), before.toSecsSinceEpoch());
        QCOMPARE(cost.withoutPrice, QStringList(u"other"_s));
        // No number when Claude Code writes them in another way
        QVERIFY(writeAnswers(u"b/three.jsonl"_s, answer("7", "big", now, 1, 1, 1, 1, 1).replace("output_tokens", "tokens_out")));
        cost = readTokenCost(mDir.path(), prices, now);
        QVERIFY(cost.isRead && !cost.since.isValid());
        QCOMPARE(cost.month, 0.);

        QFile file(u":/prices.txt"_s); // The ones that are used
        QVERIFY(file.open(QIODevice::ReadOnly));
        int models = 0;
        for (const QByteArray &line : file.readAll().split('\n')) {
            if (line.startsWith("claude-")) {
                const QList<QByteArray> parts = line.simplified().split(' ');
                QCOMPARE(parts.size(), 7);
                for (int i = 2; i < 7; i++) {
                    QVERIFY(parts[i].toDouble() > 0);
                }
                models++;
            }
        }
        QVERIFY(models > 10);
    }

    // What an agent can also do at other times than one expects
    void strangeOrder()
    {
        AgentChat chat(u"claude"_s, mDir.path(), u"tab"_s);
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);

        // A question that it takes back is gone
        chat.send({u"back"_s});
        QTRY_COMPARE(chat.questions().size(), 1);
        chat.setOption(u"model"_s, u"haiku"_s); // It goes on with any message
        QTRY_VERIFY(chat.questions().isEmpty());
        QTRY_COMPARE(chat.state(), AgentChat::Idle);

        // One that comes after it was stopped is for the user, and not answered here
        chat.send({u"wait and ask"_s});
        QTRY_COMPARE(chat.entries().last().id, u"t4"_s);
        chat.stop();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QTRY_COMPARE(chat.questions().size(), 1);
        chat.answer(chat.questions()[0].id, u"yes"_s);
        QTRY_COMPARE(lastText(chat), u"Later: yes"_s);

        // It ends while something runs and a message waits. That one is sent when it goes on.
        chat.send({u"end"_s});
        chat.send({u"after"_s});
        QTRY_COMPARE(chat.state(), AgentChat::Failed);
        QCOMPARE(chat.waiting().size(), 1);
        chat.start();
        QTRY_COMPARE(lastText(chat), u"Got: after"_s);
        QVERIFY(chat.waiting().isEmpty());
        QTRY_COMPARE(chat.state(), AgentChat::Idle);

        // A conversation that is only read in part
        ChatPage page(new AgentChat(u"claude"_s, mDir.path(), u"tab"_s));
        page.show();
        page.start();
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        page.chat()->open(u"half"_s);
        QTRY_COMPARE(page.chat()->state(), AgentChat::Failed);
        QCOMPARE(page.chat()->entries().size(), 2);
        QCOMPARE(page.findChildren<ChatEntryView *>().size(), 2);
        QVERIFY(page.chat()->options().isEmpty());
        page.chat()->setOption(u"mode"_s, u"plan"_s); // Adds something, if only that it does not work
        page.chat()->open(QString());
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
    }

    void otherVersion()
    {
        QFile flag(mDir.filePath(u"other"_s));
        QVERIFY(flag.open(QIODevice::WriteOnly));
        AgentChat chat(u"claude"_s, mDir.path(), u"tab"_s);
        chat.setSession(u"11111111-2222-3333-4444-555555555555"_s);
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Failed);
        const QString problem = chat.problem();
        QVERIFY(problem.contains(u"version"_s));
        chat.start(); // At once, while it still ends
        QTRY_COMPARE(chat.state(), AgentChat::Failed);
        QTest::qWait(100);
        QCOMPARE(chat.problem(), problem); // And not that it ended
        QVERIFY(flag.remove()); // A new one was installed
        chat.start();
        QTRY_COMPARE(chat.state(), AgentChat::Idle);
        QCOMPARE(chat.entries().size(), 5); // The conversation is not lost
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
        QCOMPARE(chat.entries()[0].files, QStringList(u"/tmp/a b.txt"_s));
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
        const QString folder = tools::adapterFolder() + u"/claude-agent-acp-1.0"_s;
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

        // It can also say so when something is sent. That waits, and is there once after the login, no matter how often it was tried.
        QFile refuses(folder + u"/refuses"_s);
        QVERIFY(refuses.open(QIODevice::WriteOnly));
        AgentChat old(u"claude"_s, mDir.path(), u"tab"_s);
        old.open(u"11111111-2222-3333-4444-555555555555"_s);
        QTRY_COMPARE(old.state(), AgentChat::Idle);
        const qsizetype before = old.entries().size();
        QVERIFY(before > 0);
        old.send({u"hello again "_s});
        for (int i = 0; i < 3; i++) {
            QTRY_COMPARE(old.state(), AgentChat::LoggedOut);
            QCOMPARE(old.entries().size(), before);
            QCOMPARE(old.waiting().size(), 1);
            old.start();
            QCOMPARE(old.state(), AgentChat::Starting);
        }
        QTRY_COMPARE(old.state(), AgentChat::LoggedOut);
        QVERIFY(refuses.remove());
        old.start();
        QTRY_COMPARE(old.state(), AgentChat::Idle);
        QVERIFY(old.waiting().isEmpty());
        const auto times = [&old]() {
            return std::count_if(old.entries().cbegin(), old.entries().cend(), [](const AgentChat::Entry &one) { return one.kind == AgentChat::Entry::User && one.text == "hello again"_L1; });
        };
        QCOMPARE(times(), 1);
        QCOMPARE(old.entries().last().kind, AgentChat::Entry::Agent);
        AgentChat first(u"claude"_s, mDir.path(), u"tab"_s);
        first.start();
        QTRY_COMPARE(first.state(), AgentChat::Idle);
        QVERIFY(refuses.open(QIODevice::WriteOnly));
        first.send({u"the first one"_s});
        QTRY_COMPARE(first.state(), AgentChat::LoggedOut);
        QVERIFY(first.entries().isEmpty() && !first.session().isEmpty()); // It is not lost when VESC Desk is closed now
        QVERIFY(refuses.remove());
        old.open(old.session()); // Without anything that waits
        QTRY_COMPARE(old.state(), AgentChat::Idle);
        QCOMPARE(times(), 1);

        // What was done before the login ended stays, and is not done again
        old.send({u"logout"_s});
        QTRY_COMPARE(old.state(), AgentChat::LoggedOut);
        QVERIFY(old.waiting().isEmpty());
        QCOMPARE(old.entries().last().kind, AgentChat::Entry::Info);
        QCOMPARE(old.entries()[old.entries().size() - 2].text, u"I start"_s);
        QVERIFY(QDir(tools::adapterFolder()).removeRecursively());
    }

    void page()
    {
        ChatPage page(new AgentChat(u"claude"_s, mDir.path(), u"tab"_s));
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
        QTRY_VERIFY(isAsked(page));
        auto *question = page.findChild<ChatQuestion *>();
        QVERIFY(question->findChild<DiffView *>());
        QVERIFY(input->hasFocus());
        QTest::keyClick(input, Qt::Key_Return);
        QCOMPARE(page.chat()->questions().size(), 1);
        QTest::mouseClick(findWith<QPushButton>(question, u"Yes"_s), Qt::LeftButton);
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        QTRY_VERIFY(!page.findChild<ChatQuestion *>());
        QVERIFY(input->hasFocus()); // The user can go on writing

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
        QTRY_VERIFY(isAsked(page));
        question = page.findChild<ChatQuestion *>();
        findWith<QRadioButton>(question, u"Blue"_s)->click();
        question->findChild<QLineEdit *>()->setText(u" or not"_s);
        findWith<QPushButton>(question, u"Answer"_s)->click();
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        QCOMPARE(lastText(*page.chat()), u"accept blueor not"_s);

        // Without fields it is only yes or no
        QTRY_VERIFY(!page.findChild<ChatQuestion *>());
        QVERIFY(page.send(u"confirm"_s));
        QTRY_VERIFY(isAsked(page));
        findWith<QPushButton>(page.findChild<ChatQuestion *>(), u"Yes"_s)->click();
        QTRY_COMPARE(lastText(*page.chat()), u"accept"_s);

        // What is not a number is not sent as one
        QTRY_VERIFY(!page.findChild<ChatQuestion *>());
        QVERIFY(page.send(u"number"_s));
        QTRY_VERIFY(isAsked(page));
        question = page.findChild<ChatQuestion *>();
        question->findChild<QLineEdit *>()->setText(u"about 5"_s);
        findWith<QPushButton>(question, u"Answer"_s)->click();
        QCOMPARE(page.chat()->questions().size(), 1);
        QVERIFY(question->findChild<QLineEdit *>()->property("missing").toBool());
        question->findChild<QLineEdit *>()->setText(u"1.5"_s);
        findWith<QPushButton>(question, u"Answer"_s)->click();
        QTRY_COMPARE(lastText(*page.chat()), u"1.5"_s);

        // The question for a command has everything that is allowed with it
        QTRY_VERIFY(!page.findChild<ChatQuestion *>());
        QVERIFY(page.send(u"command"_s));
        QTRY_VERIFY(isAsked(page));
        question = page.findChild<ChatQuestion *>();
        QStringList shown;
        for (const ChatText *part : question->findChildren<ChatText *>()) {
            shown.append(part->toPlainText().trimmed());
        }
        QCOMPARE(shown, QStringList({u"make [U+202E]flash"_s, u"host: production\nsandbox: false"_s}));
        findWith<QPushButton>(question, u"No"_s)->click();
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);

        // What a command is for, and the command itself below when it is opened
        QVERIFY(page.send(u"tests"_s));
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        auto *head = page.findChildren<ChatEntryView *>().last()->findChild<QToolButton *>(u"chatStep"_s);
        QCOMPARE(head->text(), u"Run all tests"_s);
        QVERIFY(head->toolTip().contains("ctest -j4"_L1));
        head->click();
        QCOMPARE(page.findChildren<ChatEntryView *>().last()->findChild<ChatText *>()->toPlainText().trimmed(), u"cd build && ctest -j4 | tail -3"_s);
        head->click();

        // Pictures from the agent
        QVERIFY(page.send(u"picture"_s));
        QTRY_COMPARE(page.chat()->entries().last().pictures.size(), 1);
        QTRY_VERIFY(!page.findChildren<ChatEntryView *>().last()->findChildren<QLabel *>().isEmpty());
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);

        // The commands are there from the first slash on
        QCOMPARE(page.chat()->commands().size(), 1);
        input->setFocus();
        QTest::keyClicks(input, u"/"_s);
        QCOMPARE(input->toPlainText(), u"/"_s);
        auto *completer = input->findChild<QCompleter *>();
        QVERIFY(completer->popup()->isVisible());
        QCOMPARE(completer->completionCount(), 1);
        completer->popup()->hide();
        input->clear();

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

        // Dropped anywhere in the chat
        const auto drop = [&page](const QMimeData &what) {
#if QT_VERSION < QT_VERSION_CHECK(6, 12, 0)
            const QPoint pos(200, 50);
#else
            const QPointF pos(200, 50);
#endif
            QDragEnterEvent enter(pos, Qt::CopyAction | Qt::MoveAction, &what, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&page, &enter);
            QDropEvent dropped(QPointF(200, 50), Qt::CopyAction | Qt::MoveAction, &what, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&page, &dropped);
            return enter.isAccepted() && dropped.dropAction() == Qt::CopyAction;
        };
        QVERIFY(!input->acceptDrops());
        QVERIFY(drop(data) && drop(files));
        QMimeData words;
        words.setText(u"some words"_s);
        QVERIFY(drop(words));
        QCOMPARE(input->toPlainText(), u"some words"_s);
        QMimeData address;
        address.setUrls({QUrl(u"https://example.com/a"_s)});
        address.setText(u" https://example.com/a"_s);
        QVERIFY(drop(address));
        QCOMPARE(input->toPlainText(), u"some words https://example.com/a"_s);
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        QVERIFY(lastText(*page.chat()).contains(u"image/png"_s) && lastText(*page.chat()).contains(QFileInfo(QStringLiteral(FAKE_AGENT)).fileName()));
    }

    // The user decides from all of it, also what Markdown would not show
    void hiddenInQuestion()
    {
        ChatPage page(new AgentChat(u"claude"_s, mDir.path(), u"tab"_s));
        page.resize(700, 600);
        page.show();
        page.start();
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        QVERIFY(page.send(u"hidden"_s));
        QTRY_VERIFY(isAsked(page));
        const auto *text = page.findChild<ChatQuestion *>()->findChild<ChatText *>(u"output"_s);
        QVERIFY(text && text->toPlainText().contains("<!-- deletes all --> text [link](http://a.example \"title\")"_L1));
        QTRY_VERIFY(findWith<QLabel>(&page, u"asks you"_s));
        page.hide();
        page.showAgain(); // With another size of the text it is made again
        page.show();
        QTRY_VERIFY(findWith<QLabel>(&page, u"asks you"_s));
    }

    // The bars of the changes came and went for ever at some widths, and the window did not answer any more
    void changesAtEachWidth()
    {
        for (const int lines : {4, 200}) {
            QString before, now;
            for (int i = 0; i < lines; i++) {
                before += u"    setPower(%1); // A line that does not fit in a narrow window\n"_s.arg(i);
                now += u"    setPower(%1);\n"_s.arg(i + 1);
            }
            const AgentChat::Entry step{AgentChat::Entry::Step, u"1"_s, u"Edit"_s, {}, {}, u"edit"_s, u"pending"_s, {}, 0, false, {}, {}, {}, {{u"a.cpp"_s, before, now}}};
            QWidget window;
            auto *layout = new QVBoxLayout(&window);
            layout->addWidget(new ChatQuestion({QJsonValue(1), true, u"1"_s}, &step, u"Claude"_s));
            layout->addStretch();
            window.resize(300, 700);
            window.show();
            QScrollBar *bar = window.findChild<DiffView *>()->horizontalScrollBar();
            int changes = 0;
            connect(bar, &QScrollBar::rangeChanged, this, [&]() {
                if (++changes > 200) {
                    bar->blockSignals(true); // Or it would not end
                }
            });
            for (int width = 300; width < 900; width++) {
                changes = 0;
                window.resize(width, 700);
                QCoreApplication::processEvents();
                QVERIFY2(changes < 20, qPrintable(u"%1 lines, %2 wide"_s.arg(lines).arg(width)));
            }
        }
    }

    // Another text size does not lay out a long chat many times, and one that is hidden waits until it is shown
    void textSize()
    {
        class Counter : public QLabel
        {
        public:
            using QLabel::QLabel;
            mutable int count = 0;
            int heightForWidth(int width) const override
            {
                count++;
                return QLabel::heightForWidth(width);
            }
        };
        ChatPage page(new AgentChat(u"claude"_s, mDir.path(), u"tab"_s));
        page.resize(600, 500);
        page.show();
        page.chat()->start();
        for (int i = 0; i < 130; i++) {
            QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
            page.chat()->send({u"hello **%1**"_s.arg(i)});
        }
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        QTest::qWait(150); // The last answer is shown as it is now
        QVERIFY(findWith<QPushButton>(&page, u"Show Earlier"_s)); // There are not too many of them
        QVERIFY(page.findChildren<ChatEntryView *>().size() <= 250);

        auto *column = page.findChild<QWidget *>(u"chatColumn"_s);
        auto *counter = new Counter(u"Some words "_s.repeated(40));
        counter->setWordWrap(true);
        column->layout()->addWidget(counter);
        auto *bar = page.findChild<QScrollArea *>()->verticalScrollBar();
        QTRY_COMPARE(bar->value(), bar->maximum());
        const auto lastHeight = [&page]() { return page.findChildren<ChatText *>().last()->height(); };
        const int before = lastHeight();
        QTRY_VERIFY(counter->count > 0 && counter->isVisible());
        counter->count = 0;
        for (int i = 0; i < 10; i++) { // As in the window, where it is deep inside of others
            counter->updateGeometry();
            QEvent style(QEvent::StyleChange);
            QApplication::sendEvent(page.findChild<QScrollArea *>(), &style);
        }
        QCOMPARE(counter->count, 0);
        QTRY_VERIFY(counter->count > 0); // After them
        applyZoom(1.5);
        page.showAgain();
        QTRY_VERIFY(lastHeight() > before * 1.3);
        QTRY_COMPARE(bar->value(), bar->maximum());

        page.hide();
        applyZoom(1);
        page.showAgain();
        QTest::qWait(50);
        QVERIFY(page.findChildren<ChatEntryView *>().isEmpty()); // It has them when it is shown
        page.chat()->send({u"while hidden"_s});
        QTRY_COMPARE(page.chat()->state(), AgentChat::Idle);
        page.show();
        QVERIFY(page.findChildren<ChatEntryView *>().size() > 50);
        QTRY_VERIFY(lastHeight() < before * 1.2);
        QTRY_COMPARE(bar->value(), bar->maximum());
    }

    // Only the chat scrolls, and not each text in it
    void oneScrolls()
    {
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *page = new ChatPage(new AgentChat(u"claude"_s, mDir.path(), u"tab"_s));
        layout->addWidget(page);
        page->chat()->start();
        for (int i = 0; i < 6; i++) {
            QTRY_COMPARE(page->chat()->state(), AgentChat::Idle);
            page->chat()->send({u"Some words and **more** of them, "_s.repeated(12) + u"\n\n- One\n- Two\n\n| A | B |\n|---|---|\n| 1 | 2 |"_s});
        }
        QTRY_COMPARE(page->chat()->state(), AgentChat::Idle);
        QTest::qWait(150);
        const auto check = [page]() {
            const auto texts = page->findChildren<ChatText *>();
            return texts.size() == 6 && std::all_of(texts.cbegin(), texts.cend(), [](const ChatText *text) {
                return text->isVisible() && text->verticalScrollBar()->maximum() == 0 && text->viewport()->height() == text->contentsRect().height();
            });
        };
        window.resize(700, 600);
        window.show();
        QTRY_VERIFY(check());
        for (const int width : {500, 900}) {
            window.resize(width, 600);
            QTRY_VERIFY(check());
            emit page->chat()->replaced(); // All of it is made again while the page is shown, as when it comes from another computer
            QTRY_VERIFY(check());
            QTest::qWait(100);
            QVERIFY(check());
        }
    }

    // They were saved among the terminals before
    void fromTerminals()
    {
        TempRepo temp;
        TempHome home;
        QTemporaryDir dir;
        const QString file = dir.filePath(u"state.ini"_s);
        {
            QSettings settings(file, QSettings::IniFormat);
            settings.beginWriteArray("terminals"_L1, 3);
            for (int i = 0; i < 3; i++) {
                settings.setArrayIndex(i);
                settings.setValue("repository"_L1, temp.path);
                settings.setValue("folder"_L1, temp.path);
            }
            settings.setArrayIndex(1);
            settings.setValue("chat"_L1, u"claude"_s);
            settings.setValue("draft"_L1, u"half written"_s);
            settings.endArray();
        }
        for (int i = 0; i < 2; i++) { // Also when it was saved as it is now
            Workspace window(file);
            QCOMPARE(window.terminals()->findChildren<Terminal *>().size(), 2);
            QCOMPARE(window.chats()->chats().size(), 1);
            QVERIFY(window.chats()->isOpen());
            QCOMPARE(window.chats()->chats()[0].page->draft(), u"half written"_s);
        }
    }

    static QToolButton *sideButton(const QWidget *of)
    {
        for (QToolButton *button : of->findChildren<QToolButton *>()) {
            if (button->toolTip().startsWith("Put the chats"_L1)) {
                return button;
            }
        }
        return nullptr;
    }

    static bool atTheEnd(const QWidget &window, const QWidget *button)
    {
        return button->isVisible() && window.width() - button->mapTo(&window, QPoint(button->width(), 0)).x() < 10;
    }

    void place()
    {
        TempRepo repo;
        QTemporaryDir dir;
        Workspace window(dir.filePath(u"tab.vesc_desk"_s));
        window.resize(1200, 700);
        window.show();
        window.addFolders({repo.path});
        QTRY_COMPARE(window.model()->repos().size(), 1);
        ChatPanel *panel = window.chats();
        const auto choose = [&](const QString &name) { // Nothing when it is empty. Returns whether there was a menu.
            panel->button()->click();
            const auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            for (QAction *action : menu ? menu->actions() : QList<QAction *>()) {
                if (!name.isEmpty() && action->text() == name) {
                    action->trigger();
                }
            }
            if (QWidget *popup = QApplication::activePopupWidget()) {
                popup->close();
            }
            return menu != nullptr;
        };
        QTRY_VERIFY(atTheEnd(window, panel->button()));
        QVERIFY(choose({}));
        QVERIFY(panel->isEmpty() && !panel->isOpen() && !panel->button()->isChecked());
        QVERIFY(choose(u"Below"_s));
        QCOMPARE(panel->chats().size(), 1);
        QVERIFY(panel->isOpen() && panel->button()->isChecked() && window.terminals()->isAncestorOf(panel));
        QTRY_VERIFY(atTheEnd(window, panel->button()));
        QVERIFY(!choose({})); // It is only hidden
        QVERIFY(!panel->isOpen() && !panel->button()->isChecked());
        QVERIFY(choose(u"At the Right Side"_s));
        QCOMPARE(panel->chats().size(), 1);
        QVERIFY(panel->isOpen() && panel->isVisible() && !window.terminals()->isAncestorOf(panel));
        QTRY_VERIFY(atTheEnd(window, panel->button()));
    }

    // Beside the files, and it goes on after a restart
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
            auto *files = new PartSplitter(0.36);
            files->addWidget(new QWidget);
            auto *terminals = new TerminalPanel(&model);
            terminals->setSplitter(&splitter);
            splitter.setOrientation(Qt::Vertical);
            splitter.addWidget(files);
            splitter.addWidget(terminals);
            auto *panel = new ChatPanel(&model, u"tab"_s, files, false);
            panel->setLower(terminals);
            terminals->addButton(panel->button());
            terminals->load(settings);
            panel->load(settings);
            splitter.resize(900, 600);
            splitter.show();
            return panel;
        };
        {
            QSplitter splitter;
            ChatPanel *panel = make(splitter);
            const QToolButton *button = panel->button();
            auto *terminals = splitter.findChild<TerminalPanel *>();
            QTRY_VERIFY(atTheEnd(splitter, button));
            panel->toggle(); // Nothing to show yet
            QVERIFY(panel->isEmpty() && !panel->isVisible() && !button->isChecked());
            panel->start(u"claude"_s, one.path, one.path);
            QVERIFY(panel->isVisible() && button->isChecked());
            const auto *tabs = panel->findChild<TabBar *>();
            QCOMPARE(tabs->count(), 1);
            QCOMPARE(tabs->tabText(0), u"Claude · "_s + repo.name());
            ChatPage *page = panel->findChild<ChatPage *>();
            QTRY_COMPARE(page->chat()->state(), AgentChat::Idle);
            QCOMPARE(panel->chats().size(), 1);
            QVERIFY(panel->working().isEmpty() && panel->mayRestart()); // Nothing would be interrupted, so it does not ask

            // At the right with its part of the room
            const int width = panel->width();
            QVERIFY(width > 250 && width < 450 && !terminals->isAncestorOf(panel) && !terminals->isOpen());
            QToolButton *side = sideButton(&splitter);
            side->click();

            // Below it has all of the width when there is no terminal, and the buttons for both are in its bar
            const auto *files = splitter.findChild<PartSplitter *>();
            const auto isWithin = [](const QWidget *in, const QWidget *widget) { return in->isAncestorOf(widget); };
            QVERIFY(isWithin(terminals, panel) && panel->isOpen() && panel->isVisible() && !terminals->isOpen());
            QTRY_COMPARE(panel->width(), splitter.width());
            QTRY_VERIFY(panel->height() > 200 && files->height() > 200);
            QVERIFY(isWithin(panel, button));

            // Beside the terminals, where each one is shown and hidden by itself
            terminals->setOpen(true);
            const auto *terminal = terminals->findChild<Terminal *>();
            auto *parts = terminals->findChild<PartSplitter *>();
            QVERIFY(terminal && terminal->isVisible() && panel->isVisible() && isWithin(panel, button) && !isWithin(panel, terminals->button()));
            QTRY_VERIFY(atTheEnd(splitter, button));
            QTRY_VERIFY(qAbs(panel->width() - terminal->width()) < 5);
            terminals->reset(); // One for each repository, and not less chats
            QCOMPARE(terminals->findChildren<Terminal *>().size(), 1);
            QCOMPARE(panel->chats().size(), 1);
            panel->setOpen(false);
            QVERIFY(terminals->isOpen() && !panel->isVisible());
            QTRY_COMPARE(terminal->width(), splitter.width());
            panel->setOpen(true);
            QTRY_VERIFY(qAbs(panel->width() - terminal->width()) < 5);

            // One that is dragged to nothing is hidden, and has its part again when it is shown
            const auto drag = [](PartSplitter *in, int x) {
                QWidget *handle = in->handle(1);
                QTest::mousePress(handle, Qt::LeftButton, {}, handle->rect().center());
                QTest::mouseMove(handle, handle->mapFrom(in, QPoint(x, 50)));
                QTest::mouseRelease(handle, Qt::LeftButton, {}, handle->mapFrom(in, QPoint(x, 50)));
            };
            drag(parts, 540);
            QTRY_VERIFY(qAbs(parts->part() - 0.4) < 0.01);
            drag(parts, 0);
            QTRY_VERIFY(!terminals->isOpen());
            QVERIFY(panel->isOpen());
            QTRY_COMPARE(panel->width(), splitter.width());
            terminals->setOpen(true);
            QTRY_VERIFY(qAbs(panel->width() - 360) < 5);
            drag(parts, 899);
            QTRY_VERIFY(!panel->isOpen());
            QVERIFY(terminals->isOpen() && !button->isChecked());

            // The last one takes the panel down with it
            terminals->setOpen(false);
            QTRY_VERIFY(terminals->height() < 50);
            panel->setOpen(true);
            QTRY_VERIFY(terminals->height() > 200);
            panel->setOpen(false);
            QTRY_VERIFY(terminals->height() < 50);
            QTRY_VERIFY(button->isVisible() && !isWithin(panel, button));

            // Back at the right
            panel->setOpen(true);
            side->click();
            QVERIFY(!isWithin(terminals, panel) && !terminals->isOpen() && panel->isOpen() && !isWithin(panel, button));
            QTRY_COMPARE(panel->width(), width);
            QTRY_VERIFY(terminals->height() < 50);

            // Ask sends to it, also when it is hidden
            panel->setOpen(false);
            QVERIFY(!panel->isVisible() && !button->isChecked());
            auto *ask = new AskDialog(nullptr, nullptr, panel, nullptr, {}, u"hello"_s); // Deletes itself
            ask->show();
            auto *send = findWith<QPushButton>(ask, u"Send"_s);
            QVERIFY(send);
            send->click();
            QVERIFY(panel->isVisible());
            QTRY_COMPARE(page->chat()->entries().size(), 2);
            QVERIFY(lastText(*page->chat()).startsWith("Got: hello"_L1));

            // The button tells what goes on while it is hidden
            QTRY_VERIFY(!page->isBusy());
            QVERIFY(page->send(u"change"_s));
            panel->setOpen(false);
            QTRY_COMPARE(button->text(), u"Chat · asks you something"_s);
            QVERIFY(button->property("marked").toBool());
            QCOMPARE(panel->working(), QStringList(u"Claude in "_s + repo.name()));
            panel->setOpen(true);
            QCOMPARE(button->text(), u"Chat"_s);
            page->chat()->stop();
            QTRY_VERIFY(!page->isBusy());
            page->setDraft(u"half written"_s);
            side->click();
            terminals->save(settings);
            panel->save(settings);
        }
        {
            QSplitter splitter;
            ChatPanel *panel = make(splitter);
            auto *terminals = splitter.findChild<TerminalPanel *>();
            QVERIFY(panel->isOpen());
            QVERIFY(terminals->isAncestorOf(panel) && !terminals->isOpen());
            sideButton(&splitter)->click();
            // As much of the room as before, also in a window of another size
            QTRY_COMPARE(panel->width(), qRound((900 - splitter.handleWidth()) * 0.36));
            splitter.resize(1200, 800);
            QTRY_COMPARE(panel->width(), qRound((1200 - splitter.handleWidth()) * 0.36));
            sideButton(&splitter)->click();
            ChatPage *page = panel->findChild<ChatPage *>();
            QVERIFY(page);
            QCOMPARE(page->draft(), u"half written"_s);
            QTRY_COMPARE(page->chat()->entries().size(), 5); // As the agent has it
            const QSignalSpy wanted(panel, &ChatPanel::fileWanted);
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
            // Something from outside is not opened without a question, also for a step
            bool isAsked = false;
            QTimer::singleShot(100, [&isAsked]() {
                if (auto *box = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                    isAsked = true;
                    box->reject();
                }
            });
            emit page->fileWanted(one.path + u"/../outside.html"_s, 0);
            QVERIFY(isAsked);
            QCOMPARE(wanted.count(), 3);
            panel->removeRepo(&repo);
            QVERIFY(panel->isEmpty() && !panel->isOpen());
            QTRY_VERIFY(!panel->isVisible()); // It slides down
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
