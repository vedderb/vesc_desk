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
#include "agentclient.h"
#include "askdialog.h"
#include "chatentries.h"
#include "chatpage.h"
#include "chatpanel.h"
#include "lowerpanel.h"
#include "remotechat.h"
#include "remotelink.h"
#include "sharedtab.h"
#include "tabbar.h"
#include "temprepo.h"
#include "terminal.h"
#include "terminalpanel.h"
#include "twowindows.h"
#include <QComboBox>
#include <QLocalSocket>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QSignalSpy>
#include <QTimer>
#include <QToolButton>

using namespace Qt::StringLiterals;

// The chats and agents in the window on another computer, with tests/fakeagent.cpp instead of a real one
class TestRemoteChat : public QObject, private TwoWindows
{
    Q_OBJECT

    using Entry = AgentChat::Entry;
    std::unique_ptr<TempRepo> mRepo;

    static AgentChat *chat(const Workspace *tab, int index = 0)
    {
        const auto &chats = tab->chats()->chats();
        return index < chats.size() ? chats[index].page->chat() : nullptr;
    }
    static ChatPage *page(const Workspace *tab, int index = 0) { return tab->chats()->chats()[index].page; }
    static QString lastText(const AgentChat *chat) { return chat->entries().isEmpty() ? QString() : chat->entries().last().text; }
    static QStringList names(const Workspace *tab)
    {
        QStringList list;
        for (const ChatPanel::Chat &chat : tab->chats()->chats()) {
            list.append(chat.id);
        }
        return list;
    }
    static ChatInput *input(const Workspace *tab, int index = 0) { return page(tab, index)->findChild<ChatInput *>(); }
    static QPushButton *button(const QWidget *parent, const QString &text)
    {
        for (auto *button : parent->findChildren<QPushButton *>()) {
            if (button->text() == text && button->isVisibleTo(parent)) {
                return button;
            }
        }
        return nullptr;
    }
    bool isSame() const // What is said
    {
        const QList<Entry> &a = chat(here())->entries(), &b = chat(there())->entries();
        return a.size() == b.size() && std::equal(a.cbegin(), a.cend(), b.cbegin(), [](Entry one, Entry other) {
            const bool hasPictures = one.pictures.size() == other.pictures.size();
            one.pictures = other.pictures = {}; // They are packed on the way
            one.isThere = other.isThere;
            return hasPictures && one == other;
        });
    }

    static QToolButton *side(const ChatPanel *panel) // The button that puts them somewhere else
    {
        for (auto *button : panel->findChildren<QToolButton *>()) {
            if (button->toolTip().startsWith("Put the chats"_L1)) {
                return button;
            }
        }
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(prepare());
        qputenv("CLAUDE_CONFIG_DIR", mDir.filePath(u"claude"_s).toUtf8()); // Not the conversations of the user
        QVERIFY(QFile::link(QStringLiteral(FAKE_AGENT), mDir.filePath(u"bin/claude-agent-acp"_s)));
        QVERIFY(QFile::copy(u"/bin/sleep"_s, mDir.filePath(u"bin/claude"_s))); // Something that has the name
        mRepo = std::make_unique<TempRepo>(u"kettle"_s);
        mRepo->write(u"src/kettle.cpp"_s, numbered(1, 50));
        mRepo->commit("Start");
        openHere({mRepo->path});
        QTRY_COMPARE(here()->model()->repos().size(), 1);
        here()->chats()->start(u"claude"_s, mRepo->path, mRepo->path);
        QTRY_COMPARE(chat(here())->state(), AgentChat::Idle);
        chat(here())->send({u"hello"_s});
        QTRY_COMPARE(lastText(chat(here())), u"Got: hello"_s);
        QTRY_COMPARE(chat(here())->state(), AgentChat::Idle);
        openThere();
    }
    void cleanupTestCase() { closeBoth(); }

    void sameAsThere()
    {
        QTRY_VERIFY(there());
        QTRY_VERIFY(chat(there()));
        QVERIFY(chat(there())->isCopy());
        QVERIFY(there()->chats()->isOpen()); // The first time
        QTRY_COMPARE(chat(there())->state(), AgentChat::Idle);
        QTRY_VERIFY(isSame());
        QCOMPARE(chat(there())->entries().size(), 2);
        QCOMPARE(chat(there())->options(), chat(here())->options());
        QCOMPARE(chat(there())->commands(), chat(here())->commands());
        QCOMPARE(chat(there())->contextUsed(), chat(here())->contextUsed());
        QTRY_COMPARE(chat(there())->limits().size(), 3);
        const double used = chat(here())->limits()[0].percent;
        chat(there())->askLimits();
        QTRY_COMPARE(chat(there())->limits()[0].percent, used + 1);
        QTRY_VERIFY(chat(there())->cost().isRead);
        QCOMPARE(chat(there())->cost(), chat(here())->cost());
        QVERIFY(chat(there())->cost().checked.isValid());
        QCOMPARE(names(there()), names(here()));
        const QToolButton *button = there()->chats()->button();
        QVERIFY(button->isVisible() && mTab->isAncestorOf(button));
        QCOMPARE(there()->chats()->nameOf(there()->chats()->chats()[0]), u"kettle"_s);
    }

    void write()
    {
        act(there());
        QTest::keyClicks(input(there()), u"from there"_s);
        QTRY_COMPARE(page(here())->draft(), u"from there"_s); // Can also be sent there
        QTest::keyClick(input(there()), Qt::Key_Return);
        QTRY_COMPARE(lastText(chat(here())), u"Got: from there"_s);
        QTRY_VERIFY(isSame());
        QTRY_VERIFY(page(here())->draft().isEmpty() && page(there())->draft().isEmpty());
        QTRY_COMPARE(chat(there())->state(), AgentChat::Idle);

        // The other way
        act(here());
        QTest::keyClicks(input(here()), u"half"_s);
        QTRY_COMPARE(page(there())->draft(), u"half"_s);
        act(there());
        QTest::keyClicks(input(there()), u" done"_s);
        QTRY_COMPARE(page(here())->draft(), u"half done"_s);
        page(there())->setDraft(QString());
        QTRY_VERIFY(page(here())->draft().isEmpty());
        chat(there())->setOption(u"mode"_s, u"plan"_s);
        QTRY_COMPARE(chat(here())->options()[1].value, u"plan"_s);
        QTRY_COMPARE(chat(there())->options(), chat(here())->options());
    }

    void canCost()
    {
        QCOMPARE(chat(there())->billing(), chat(here())->billing());
        QCOMPARE(chat(there())->billing().extra, AgentChat::Billing::Off);
        QFile extra(mDir.filePath(u"bin/extra"_s));
        QVERIFY(extra.open(QIODevice::WriteOnly));
        const auto remove = qScopeGuard([&]() { extra.remove(); });
        chat(there())->askLimits();
        QTRY_COMPARE(chat(there())->state(), AgentChat::CanCost);
        QCOMPARE(chat(there())->billing().extra, AgentChat::Billing::On);
        chat(there())->accept(QString());
        QTRY_COMPARE(chat(there())->state(), AgentChat::Idle);
        QCOMPARE(chat(here())->state(), AgentChat::Idle);
        QVERIFY(extra.remove());
        chat(there())->askLimits();
        QTRY_COMPARE(chat(there())->billing().extra, AgentChat::Billing::Off);
    }

    void questions()
    {
        chat(there())->send({u"change"_s});
        QTRY_COMPARE(chat(there())->questions().size(), 1);
        QVERIFY(there()->chats()->button()->text().startsWith(u"Chat"_s));
        const auto *question = page(there())->findChild<ChatQuestion *>();
        QVERIFY(question);
        QVERIFY(!question->findChildren<DiffView *>().isEmpty()); // The user sees what is allowed
        const auto steps = chat(there())->entries();
        QVERIFY(std::any_of(steps.cbegin(), steps.cend(), [](const Entry &entry) { return entry.isThere; }));
        QSignalSpy attention(chat(there()), &AgentChat::attention);
        QTest::mouseClick(button(question, u"Yes"_s), Qt::LeftButton);
        QVERIFY(chat(there())->questions().isEmpty());
        QTRY_VERIFY(lastText(chat(here())).startsWith(u"You chose `yes`"_s));
        QTRY_COMPARE(chat(there())->state(), AgentChat::Idle);
        QTRY_VERIFY(isSame());
        QCOMPARE(attention.count(), 1); // It is done
        QVERIFY(chat(there())->questions().isEmpty());

        // One that is answered here goes away there
        chat(there())->send({u"ask"_s});
        QTRY_COMPARE(chat(there())->questions().size(), 1);
        const QJsonValue id = chat(there())->questions()[0].id;
        chat(here())->answer(chat(here())->questions()[0].id, QJsonObject{{u"color"_s, u"red"_s}});
        QTRY_VERIFY(chat(there())->questions().isEmpty());
        QTRY_COMPARE(lastText(chat(there())), u"accept red"_s);
        chat(there())->answer(id, QJsonObject{{u"color"_s, u"blue"_s}}); // Too late
        QTRY_COMPARE(chat(here())->state(), AgentChat::Idle);
        QTest::qWait(200);
        QCOMPARE(lastText(chat(here())), u"accept red"_s);

        chat(there())->send({u"wait"_s});
        QTRY_COMPARE(chat(there())->state(), AgentChat::Working);
        chat(there())->send({u"after"_s});
        QTRY_COMPARE(chat(there())->waiting().size(), 1);
        chat(there())->stop();
        QTRY_COMPARE(lastText(chat(there())), u"Got: after"_s);
        QTRY_COMPARE(chat(there())->state(), AgentChat::Idle);
        QTRY_VERIFY(isSame());
    }

    // They are on the computer where the user is
    void files()
    {
        QTemporaryDir other;
        QFile file(other.filePath(u"log file.txt"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("Something went wrong");
        file.close();
        QImage picture(900, 600, QImage::Format_RGB32);
        picture.fill(Qt::red);
        chat(there())->send({u"look"_s, {{picture}}, {file.fileName()}});
        QTRY_COMPARE(lastText(chat(here())), u"Got: look + image/png + log file.txt"_s);
        const Entry &sent = chat(here())->entries()[chat(here())->entries().size() - 2];
        QFile copy(sent.files.value(0));
        QVERIFY(copy.fileName() != file.fileName() && copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), "Something went wrong"_ba);
        QTRY_VERIFY(isSame());
        const QString kept = sent.files[0];
        const Entry &shown = chat(there())->entries()[chat(there())->entries().size() - 2];
        QCOMPARE(shown.pictures.value(0).size, picture.size());
        QCOMPARE(shown.pictures.value(0).image.size(), QSize(480, 320));

        // Gone before it is sent
        QSignalSpy refused(chat(there()), &AgentChat::refused);
        bool isTold = false;
        QTimer::singleShot(200, this, [&]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            isTold = box && box->text().contains("at.all"_L1);
            box ? box->close() : false;
        });
        chat(there())->send({u"look again"_s, {}, {u"/nowhere/at.all"_s}});
        QTRY_VERIFY(isTold);
        QCOMPARE(refused.count(), 1);
        QCOMPARE(page(there())->draft(), u"look again"_s);
        act(there());
        page(there())->setDraft(QString());
        page(there())->findChild<QFrame *>(u"chatChip"_s)->findChild<QToolButton *>()->click();
        QTRY_VERIFY(page(here())->draft().isEmpty());

        // A restart replaces the program, so nothing that is static is removed after this
        QVERIFY(QFileInfo::exists(kept));
        QMetaObject::invokeMethod(qApp, "aboutToQuit");
        QVERIFY(!QFileInfo::exists(kept));
    }

    // More than the connection takes, such as a log that has grown since it was added
    void tooLarge()
    {
        QFile large(mDir.filePath(u"grown.log"_s));
        QVERIFY(large.open(QIODevice::WriteOnly) && large.resize(RemoteChat::mostInMessage + 1));
        large.close();
        QSignalSpy refused(chat(there()), &AgentChat::refused);
        bool isTold = false;
        QTimer::singleShot(500, this, [&]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            isTold = box && box->text().contains("too large"_L1);
            box ? box->close() : false;
        });
        chat(there())->send({u"look at all of it"_s, {}, {large.fileName()}});
        QCOMPARE(refused.count(), 1);
        QTRY_VERIFY(isTold);
        QVERIFY(mTab->isConnected());
        act(there());
        page(there())->setDraft(QString());
        page(there())->findChild<QFrame *>(u"chatChip"_s)->findChild<QToolButton *>()->click();
        QTRY_VERIFY(page(here())->draft().isEmpty());
        QVERIFY(large.remove());
    }

    void link()
    {
        const auto view = page(there())->findChildren<ChatEntryView *>();
        emit view.last()->linkClicked(u"src/kettle.cpp:12"_s);
        QTRY_COMPARE(there()->viewer()->current().path, u"src/kettle.cpp"_s);
    }

    // What was sent while nobody knew that the connection is lost comes there, and only once
    void lost()
    {
        QTest::qWait(300);
        freeze();
        const qsizetype before = chat(here())->entries().size();
        act(there());
        QTest::keyClicks(input(there()), u"not lost"_s);
        QTest::keyClick(input(there()), Qt::Key_Return);
        QTest::keyClicks(input(there()), u"and this"_s);
        QTest::qWait(300);
        QCOMPARE(chat(here())->entries().size(), before);
        QSignalSpy replaced(chat(there()), &AgentChat::replaced);
        cutFrozen();
        QTRY_VERIFY(!mTab->isConnected());
        chat(here())->send({u"meanwhile"_s});
        QTRY_VERIFY(there()->isEnabled());
        QTRY_COMPARE(lastText(chat(here())), u"Got: not lost"_s);
        QTRY_VERIFY(isSame());
        QTRY_COMPARE(page(here())->draft(), u"and this"_s);
        QCOMPARE(page(there())->draft(), u"and this"_s);
        QCOMPARE(replaced.count(), 0); // The user stays where they are in it
        cut();
        QTRY_VERIFY(!mTab->isConnected());
        QTRY_VERIFY(there()->isEnabled());
        QTest::qWait(500);
        int count = 0;
        for (const Entry &entry : chat(here())->entries()) {
            count += entry.kind == Entry::User && entry.text == "not lost"_L1;
        }
        QCOMPARE(count, 1);
        act(there());
        page(there())->setDraft(QString());
        QTRY_VERIFY(page(here())->draft().isEmpty());
    }

    // The agent uses the same ID again when it is started again. The user must not allow something else than what is shown.
    void questionsAfterRestart()
    {
        const auto restart = [this]() {
            chat(here())->send({u"end"_s});
            QTRY_COMPARE(chat(here())->state(), AgentChat::Failed);
            chat(here())->start();
            QTRY_COMPARE(chat(here())->state(), AgentChat::Idle);
        };
        QTRY_COMPARE(chat(here())->state(), AgentChat::Idle);
        restart();
        chat(here())->send({u"change"_s});
        QTRY_COMPARE(chat(there())->questions().size(), 1);
        const QJsonValue id = chat(here())->questions()[0].id;
        const QPointer<ChatQuestion> before = page(there())->findChild<ChatQuestion *>();
        QVERIFY(before && button(before, u"Yes"_s));
        QTest::qWait(300);
        freeze();
        chat(here())->stop();
        QTRY_COMPARE(chat(here())->state(), AgentChat::Idle);
        restart();
        chat(here())->send({u"command"_s});
        QTRY_COMPARE(chat(here())->questions().size(), 1);
        QCOMPARE(chat(here())->questions()[0].id, id);
        QTest::mouseClick(button(before, u"Yes"_s), Qt::LeftButton);
        cutFrozen();
        QTRY_VERIFY(!mTab->isConnected());
        QTRY_VERIFY(there()->isEnabled());
        QTRY_COMPARE(chat(there())->questions().size(), 1);
        QTRY_VERIFY(!before);
        QCOMPARE(chat(here())->questions().size(), 1); // Nobody allowed it
        QTRY_VERIFY(page(there())->findChild<ChatQuestion *>());
        chat(there())->answer(chat(there())->questions()[0].id, u"no"_s);
        QTRY_VERIFY(chat(here())->questions().isEmpty());
        QTRY_COMPARE(chat(there())->state(), AgentChat::Idle);
    }

    void questionsInOrder()
    {
        struct Fake : AgentChat {
            using AgentChat::AgentChat;
            void show(const QStringList &ids)
            {
                mQuestions.clear();
                for (const QString &id : ids) {
                    mQuestions.append({QJsonValue(id), false, {}, id});
                }
                emit questionsChanged();
            }
        };
        auto *fake = new Fake(u"claude"_s, mDir.path(), u"tab"_s);
        ChatPage page(fake);
        const auto shown = [&]() {
            QStringList ids;
            for (const auto *question : page.findChildren<ChatQuestion *>()) {
                ids.append(question->isHidden() ? QString() : question->id().toString());
            }
            ids.removeAll(QString());
            ids.sort();
            return ids;
        };
        fake->show({u"1"_s, u"2"_s});
        QCOMPARE(shown(), (QStringList{u"1"_s, u"2"_s}));
        fake->show({u"2"_s});
        QTRY_COMPARE(shown(), QStringList{u"2"_s});
        fake->show({u"1"_s, u"2"_s}); // The answer did not arrive
        QTRY_COMPARE(shown(), (QStringList{u"1"_s, u"2"_s}));
    }

    // One chat is closed in the other window while something is open that belongs to it
    void closedMeanwhile()
    {
        for (const bool isDialog : {false, true}) {
            act(there());
            there()->chats()->start(u"claude"_s, mRepo->path, mRepo->path);
            QTRY_COMPARE(names(here()).size(), 2);
            const QPointer<ChatPage> last = page(there(), 1);
            bool wasOpen = false;
            QTimer::singleShot(500, this, [&]() {
                wasOpen = QApplication::activeModalWidget();
                act(here());
                emit here()->chats()->findChild<TabBar *>()->tabCloseRequested(1);
            });
            if (isDialog) {
                for (auto *button : last->findChildren<QToolButton *>()) {
                    if (button->toolTip().startsWith("Add files"_L1)) {
                        button->click();
                        break;
                    }
                }
            } else {
                QMimeData folder;
                folder.setUrls({QUrl::fromLocalFile(mDir.path())});
                emit last->findChild<ChatInput *>()->pasted(&folder);
            }
            QTRY_VERIFY(!last);
            QVERIFY(wasOpen);
            QCOMPARE(names(there()).size(), 1);
        }
    }

    // A tab that is closed and opened again there, in the same connection
    void openedAgain()
    {
        const auto find = [this](const QString &file) {
            const auto tabs = mMain->workspaces();
            const auto one = std::find_if(tabs.cbegin(), tabs.cend(), [&](const Workspace *tab) { return tab->file() == file; });
            return one == tabs.cend() ? nullptr : *one;
        };
        TempRepo other(u"other"_s);
        other.write(u"a.txt"_s, "a\n");
        other.commit("Start");
        mMain->openFolders({other.path});
        mMain->open({other.path});
        if (mMain->workspaces().size() == 1) {
            QSKIP("It was added to the open tab");
        }
        const QString file = mMain->workspaces().last()->file();
        Workspace *tab = find(file);
        tab->chats()->start(u"claude"_s, other.path, other.path);
        QTRY_COMPARE(chat(tab)->state(), AgentChat::Idle);
        chat(tab)->send({u"hello"_s});
        QTRY_COMPARE(lastText(chat(tab)), u"Got: hello"_s);
        auto *places = mTab->findChild<TabBar *>();
        QTRY_COMPARE(places->count(), 2);
        places->setCurrentIndex(1);
        QTRY_VERIFY(there() && chat(there()) && lastText(chat(there())) == u"Got: hello"_s);
        places->setCurrentIndex(0);
        QTRY_COMPARE(chat(tab)->state(), AgentChat::Idle);
        tab->saveAll();
        mMain->closeTab(int(mMain->workspaces().indexOf(tab)) + 1);
        QVERIFY(!find(file));
        mMain->openFile(file);
        QTRY_VERIFY(find(file) && chat(find(file)));
        QTRY_COMPARE(places->count(), 2);
        find(file)->chats()->setOpen(true);
        QTRY_COMPARE(chat(find(file))->state(), AgentChat::Idle);
        QTest::qWait(700);
        places->setCurrentIndex(1);
        QTRY_VERIFY(there() && chat(there()) && chat(there())->state() == AgentChat::Idle);
        QTRY_COMPARE(chat(there())->entries().size(), chat(find(file))->entries().size());
        QVERIFY(!chat(there())->entries().isEmpty());
        // Only the chats of the tab in front are beside the terminals
        auto *bottom = mTab->findChild<LowerPanel *>();
        ChatPanel *second = there()->chats();
        second->setOpen(true);
        side(second)->click();
        QTRY_VERIFY(bottom->isAncestorOf(second) && second->isVisible());
        QTest::qWait(200);
        const int up = bottom->height();
        places->setCurrentIndex(0);
        QVERIFY(!bottom->isAncestorOf(second) && !second->isVisible());
        QTRY_VERIFY(bottom->height() < 50);
        side(there()->chats())->click();
        there()->chats()->setOpen(true);
        QTRY_COMPARE(bottom->height(), up);
        places->setCurrentIndex(1);
        QVERIFY(bottom->isAncestorOf(second));
        QTest::qWait(200);
        QVERIFY(second->isVisible());
        QCOMPARE(bottom->height(), up);
        mMain->closeTab(int(mMain->workspaces().indexOf(find(file))) + 1);
        QTRY_COMPARE(places->count(), 1);
        QTRY_VERIFY(there() && bottom->isAncestorOf(there()->chats()));
        side(there()->chats())->click();
    }

    void drafts()
    {
        const auto state = [](const QString &a, const QString &b) { return QVariantMap{{u"drafts/a"_s, a}, {u"drafts/b"_s, b}}; };
        SharedPeer peer;
        peer.pack(u"tab"_s, state(u"old"_s, u"old"_s));
        peer.wasTaken(1);
        QCOMPARE(peer.merge(1, state(u"old"_s, u"theirs"_s), state(u"mine"_s, u"old"_s)), state(u"mine"_s, u"theirs"_s));
        QCOMPARE(peer.merge(2, state(u"mine"_s, u"theirs"_s), {{u"drafts/a"_s, u"mine"_s}}).contains(u"drafts/b"_s), false); // Sent
    }

    void severalChats()
    {
        act(there());
        there()->chats()->start(u"claude"_s, mRepo->path, mRepo->path);
        QTRY_COMPARE(names(here()).size(), 2);
        QCOMPARE(names(here()), names(there()));
        QTRY_COMPARE(chat(there(), 1)->state(), AgentChat::Idle);
        QTRY_COMPARE(chat(there(), 1)->earlier().size(), 1);
        QCOMPARE(chat(there(), 1)->deletable().size(), 1);
        chat(there(), 1)->deleteEarlier({chat(there(), 1)->earlier()[0].id});
        QTRY_VERIFY(chat(there(), 1)->earlier().isEmpty());
        chat(there(), 1)->send({u"second"_s});
        QTRY_COMPARE(lastText(chat(there(), 1)), u"Got: second"_s);
        QCOMPARE(lastText(chat(here(), 1)), u"Got: second"_s);
        QVERIFY(!here()->shared().contains(u"chats/1/session"_s)); // Only for where it runs
        QVERIFY(!chat(here())->session().isEmpty());
        const QStringList before = names(here());
        const QString session = chat(here())->session();

        // Moved and closed
        QTRY_COMPARE(chat(here(), 1)->state(), AgentChat::Idle);
        act(there());
        there()->chats()->findChild<TabBar *>()->moveTab(0, 1);
        QTRY_COMPARE(names(here()), (QStringList{before[1], before[0]}));
        QCOMPARE(chat(here(), 1)->session(), session);
        act(there());
        emit there()->chats()->findChild<TabBar *>()->tabCloseRequested(0);
        QTRY_COMPARE(names(here()), QStringList{before[0]});
        act(here());
        here()->chats()->start(u"claude"_s, mRepo->path, mRepo->path);
        QTRY_COMPARE(names(there()).size(), 2);
        act(here());
        emit here()->chats()->findChild<TabBar *>()->tabCloseRequested(1);
        QTRY_COMPARE(names(there()), QStringList{before[0]});
        QCOMPARE(lastText(chat(there())), lastText(chat(here())));
    }

    void switches()
    {
        auto toggle = [](Workspace *tab, bool on) {
            for (auto *button : tab->findChildren<QPushButton *>()) {
                if (button->accessibleName() == "Agents"_L1) {
                    button->setChecked(on);
                }
            }
        };
        act(there());
        toggle(there(), false);
        QTRY_VERIFY(!here()->agents()->allowed());
        // One that is not allowed yet can be let in from there
        QLocalSocket socket;
        socket.connectToServer(socketPath());
        QVERIFY(socket.waitForConnected());
        socket.write("{\"command\":\"status\",\"name\":\"Claude\",\"folder\":\"" + mRepo->path.toUtf8() + "\"}\n");
        QTRY_VERIFY(button(there(), u"Allow"_s));
        act(there());
        QTest::mouseClick(button(there(), u"Allow"_s), Qt::LeftButton);
        QTRY_VERIFY(here()->agents()->allowed());
        QTRY_VERIFY(!button(here(), u"Allow"_s) && !button(there(), u"Allow"_s));
        act(here());
        toggle(here(), false);
        QTRY_VERIFY(!there()->agents()->allowed());
        act(here());
        toggle(here(), true);
        QTRY_VERIFY(there()->agents()->allowed());
    }

    void ask()
    {
        QLocalSocket socket;
        socket.connectToServer(socketPath());
        QVERIFY(socket.waitForConnected());
        socket.write("{\"command\":\"wait\",\"name\":\"Claude\",\"folder\":\"" + mRepo->path.toUtf8() + "\"}\n");
        QTRY_COMPARE(there()->agents()->waiting().size(), 1);
        QCOMPARE(there()->agents()->connectText(), here()->agents()->connectText());
        there()->ask();
        QPointer<AskDialog> dialog = there()->findChild<AskDialog *>();
        QVERIFY(dialog);
        auto *to = dialog->findChild<QComboBox *>();
        QCOMPARE(to->count(), 2); // And the chat
        dialog->findChild<QPlainTextEdit *>()->setPlainText(u"Fix the kettle"_s);
        QTest::mouseClick(button(dialog, u"Send"_s), Qt::LeftButton);
        QTRY_VERIFY(!dialog);
        QTRY_VERIFY(socket.bytesAvailable() > 0 || socket.waitForReadyRead(10));
        QVERIFY(socket.readAll().contains("Fix the kettle"));
        QTRY_VERIFY(there()->agents()->waiting().isEmpty());

        there()->ask();
        dialog = there()->findChild<AskDialog *>();
        dialog->findChild<QPlainTextEdit *>()->setPlainText(u"In the chat"_s);
        QTest::mouseClick(button(dialog, u"Send"_s), Qt::LeftButton);
        QTRY_VERIFY(lastText(chat(here())).startsWith(u"Got: In the chat"_s));
    }

    // Hidden terminals leave their place to the files, as in the window here
    void hideTerminals()
    {
        auto *button = mTab->findChild<QToolButton *>(u"terminalButton"_s);
        auto *bottom = mTab->findChild<QWidget *>(u"terminals"_s);
        QVERIFY(button && bottom);
        there()->chats()->setOpen(true);
        mTab->showTerminals(true); // It was not seen yet, and opens them when it comes
        QTRY_VERIFY(mTab->current());
        QTest::qWait(300);
        mTab->showTerminals(false);
        QTest::qWait(300);
        const int closed = bottom->height(), all = there()->height();
        QVERIFY(closed < 50);
        for (int i = 0; i < 3; i++) {
            button->click();
            QTRY_VERIFY(mTab->current());
            QTRY_VERIFY(bottom->height() > 100);
            QTest::qWait(200);
            auto *splitter = qobject_cast<QSplitter *>(bottom->parentWidget());
            QVERIFY(splitter && splitter->handle(1)->isEnabled());
            const QPoint middle = splitter->handle(1)->rect().center();
            const int before = bottom->height(), by = i == 1 ? 60 : -60;
            QTest::mousePress(splitter->handle(1), Qt::LeftButton, {}, middle);
            QTest::mouseMove(splitter->handle(1), middle + QPoint(0, by));
            QTest::mouseRelease(splitter->handle(1), Qt::LeftButton, {}, middle);
            QVERIFY(bottom->height() != before);
            QTest::qWait(100);
            button->click();
            QTRY_COMPARE(bottom->height(), closed);
            QCOMPARE(there()->height(), all);
        }
    }

    // Beside the terminals, or there alone. Each window has its own place for them.
    void chatsBelow()
    {
        auto *bottom = mTab->findChild<LowerPanel *>();
        ChatPanel *chats = there()->chats();
        mTab->showTerminals(false);
        chats->setOpen(true);
        QVERIFY(there()->isAncestorOf(chats));
        QTest::qWait(300);
        const int closed = bottom->height();
        QVERIFY(side(chats) && !side(chats)->isHidden());
        side(chats)->click();
        QVERIFY(bottom->isAncestorOf(chats));
        QTRY_VERIFY(chats->isVisible() && chats->height() > 150);
        QCOMPARE(chats->width(), bottom->width());
        QVERIFY(here()->isAncestorOf(here()->chats()) && !here()->terminals()->isAncestorOf(here()->chats()));
        QVERIFY(bottom->isAncestorOf(chats->button()) && chats->button()->isVisible());

        // It works there as at the side
        page(there())->setDraft(QString());
        input(there())->setFocus();
        QTest::keyClicks(input(there()), u"from below"_s);
        QTRY_COMPARE(page(here())->draft(), u"from below"_s);
        QTest::keyClick(input(there()), Qt::Key_Return);
        QTRY_COMPARE(lastText(chat(here())), u"Got: from below"_s);
        QTRY_COMPARE(chat(there())->state(), AgentChat::Idle);

        // Both, and then the terminals are hidden
        mTab->showTerminals(true);
        QTRY_VERIFY(mTab->current());
        QTRY_VERIFY(mTab->current()->isVisible() && mTab->current()->height() > 100);
        QVERIFY(chats->isVisible() && chats->width() < bottom->width());
        const auto count = here()->terminals()->shared().size();
        mTab->activateWindow();
        QTRY_VERIFY(mTab->isActiveWindow());
        input(there())->setFocus();
        QTest::keyClick(input(there()), Qt::Key_W, Qt::ControlModifier | Qt::ShiftModifier); // Of the terminals
        QTest::qWait(300);
        QCOMPARE(here()->terminals()->shared().size(), count);
        const int up = bottom->height();
        mTab->showTerminals(false);
        QTest::qWait(300);
        QCOMPARE(bottom->height(), up);
        QCOMPARE(chats->width(), bottom->width());
        chats->setOpen(false);
        chats->setOpen(false);
        QTRY_COMPARE(bottom->height(), closed);
        chats->setOpen(true);
        QTRY_COMPARE(bottom->height(), up);

        // Gray without the connection, and in the same place later
        cut();
        QTRY_VERIFY(!mTab->isConnected());
        QVERIFY(!input(there())->isEnabled());
        QTRY_VERIFY(mTab->isConnected() && there()->isEnabled());
        QVERIFY(input(there())->isEnabled());
        mTab->saveAll();
        const QString file = mTab->file();
        mTab.reset();
        mTab = std::make_unique<RemoteTab>(file);
        mTab->resize(1000, 600);
        mTab->show();
        QTRY_VERIFY(there() && chat(there()) && chat(there())->state() == AgentChat::Idle);
        bottom = mTab->findChild<LowerPanel *>();
        QVERIFY(bottom->isAncestorOf(there()->chats()));
        QTRY_VERIFY(there()->chats()->isVisible());
        QTRY_COMPARE(bottom->height(), up);
        side(there()->chats())->click();
        QVERIFY(there()->isAncestorOf(there()->chats()));
        QTRY_VERIFY(there()->chats()->isVisible());
        QTRY_COMPARE(bottom->height(), closed);
    }

    void closeTerminals()
    {
        mTab->showTerminals(true);
        QTRY_VERIFY(mTab->current());
        QTRY_COMPARE(here()->terminals()->shared().size(), 1);
        QTRY_VERIFY(mTab->current()->text().contains(u"$"_s));
        TabBar *bar = nullptr;
        for (TabBar *one : mTab->findChildren<TabBar *>()) {
            bar = one->tabsClosable() && !there()->isAncestorOf(one) ? one : bar;
        }
        mTab->activateWindow();
        QTRY_VERIFY(mTab->isActiveWindow());
        mTab->current()->setFocus();
        QTest::keyClick(mTab->current(), Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(here()->terminals()->shared().size(), 2);
        QTRY_COMPARE(bar->count(), 2);
        emit bar->tabCloseRequested(1);
        QTRY_COMPARE(here()->terminals()->shared().size(), 1);
        QTRY_COMPARE(bar->count(), 1);
        // It asks when something runs
        QTRY_VERIFY(mTab->current());
        emit mTab->current()->typed("sleep 100\r");
        QTRY_VERIFY(!here()->terminals()->shared()[0].program.isEmpty());
        QTest::qWait(500);
        for (const auto answer : {QMessageBox::No, QMessageBox::Yes}) {
            bool isAsked = false;
            QTimer::singleShot(300, this, [&]() {
                auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                isAsked = box;
                if (box) {
                    box->button(answer)->click();
                }
            });
            emit bar->tabCloseRequested(0);
            QVERIFY(isAsked);
            QTest::qWait(300);
            QCOMPARE(here()->terminals()->shared().size(), answer == QMessageBox::No ? 1 : 0);
        }
        QTRY_VERIFY(!mTab->current());
    }
};

QTEST_MAIN(TestRemoteChat)
#include "test_remotechat.moc"
