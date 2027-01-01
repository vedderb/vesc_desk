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

#include "logpanel.h"
#include "repomodel.h"
#include "agentclient.h"
#include "config.h"
#include "diffview.h"
#include "mainwindow.h"
#include "pdfpages.h"
#include "remotesource.h"
#include "remotetab.h"
#include "searchdialog.h"
#include "sharedtab.h"
#include "tabbar.h"
#include "temprepo.h"
#include "testpdf.h"
#include "terminal.h"
#include "terminalpanel.h"
#include "twowindows.h"
#include "viewer.h"
#include "workspace.h"
#include <QLineEdit>
#include <QLabel>
#include <QMessageBox>
#include <QSignalSpy>

using namespace Qt::StringLiterals;

// The repositories in the window on another computer
class TestRemoteRepos : public QObject, private TwoWindows
{
    Q_OBJECT

    std::unique_ptr<TempRepo> mFirst, mSecond;
    static QStringList files(const Workspace *tab, int repo = 0)
    {
        QStringList list;
        for (const FileChange &file : tab->model()->repos().value(repo)->state().files) {
            list.append(QChar::fromLatin1(file.status) + file.path);
        }
        return list;
    }
    static QStringList repos(const Workspace *tab)
    {
        QStringList list;
        for (const Repo *repo : tab->model()->repos()) {
            list.append(repo->path());
        }
        return list;
    }
    static QString text(const Workspace *tab) { return tab->viewer()->view()->toPlainText(); }
    static QString shown(const Workspace *tab)
    {
        const Location now = tab->viewer()->current();
        return now.repo ? now.repo->name() + u'/' + now.path + (now.wholeFile ? u" all"_s : QString()) + now.commit : QString();
    }
    static void open(Workspace *tab, const QString &file, bool whole = false, int repo = 0)
    {
        act(tab);
        tab->viewer()->open({tab->model()->repos()[repo], file, whole}, Viewer::Keep);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(prepare());
        mFirst = std::make_unique<TempRepo>(u"first"_s);
        mFirst->write(u"src/long.cpp"_s, numbered(1, 3000));
        mFirst->write(u"src/other.cpp"_s, "int other = 1;\n");
        mFirst->write(u"readme.md"_s, "# Title\n");
        mFirst->commit("Start");
        mFirst->git({"branch", "side"});
        mSecond = std::make_unique<TempRepo>(u"second"_s);
        mSecond->write(u"b.txt"_s, "b\n");
        mSecond->commit("Second start");
        mFirst->write(u"src/other.cpp"_s, "int other = 2;\n");

        openHere({mFirst->path, mSecond->path});
        QTRY_COMPARE(repos(here()).size(), 2);
        QTRY_COMPARE(files(here()), QStringList{u"Msrc/other.cpp"_s});

        openThere();
    }
    void cleanupTestCase()
    {
        closeBoth();
    }

    void sameAsThere()
    {
        QTRY_VERIFY(mTab->isConnected() && there());
        QCOMPARE(repos(there()), repos(here()));
        QTRY_COMPARE(files(there()), files(here()));
        QCOMPARE(there()->model()->repos()[0]->state().branch, u"main"_s);
        QCOMPARE(there()->model()->repos()[0]->color(), here()->model()->repos()[0]->color());
        const auto *tabs = mTab->findChild<TabBar *>();
        QCOMPARE(tabs->count(), 1);
        QCOMPARE(tabs->tabText(0), here()->title());

        // What changes there is here too
        mFirst->write(u"new.txt"_s, "new\n");
        QTRY_COMPARE(files(here()).size(), 2);
        QTRY_COMPARE(files(there()), files(here()));
    }

    void openInBoth()
    {
        open(there(), u"src/other.cpp"_s);
        QTRY_VERIFY(text(there()).contains(u"int other = 2;"_s));
        QVERIFY(text(there()).contains(u"int other = 1;"_s));
        QTRY_COMPARE(shown(here()), u"first/src/other.cpp"_s);
        QTRY_COMPARE(text(here()), text(there()));

        open(here(), u"src/long.cpp"_s, true);
        QTRY_COMPARE(shown(there()), u"first/src/long.cpp all"_s);
        QTRY_COMPARE(text(there()), text(here()));
        QCOMPARE(there()->viewer()->openTabs().size(), here()->viewer()->openTabs().size());

        // Also where it is scrolled to, and back
        QTRY_VERIFY(!here()->viewer()->view()->isLayingOut());
        act(here());
        here()->viewer()->view()->setTopLine(1500);
        QTRY_COMPARE(there()->viewer()->view()->topLine(), 1500);
        act(there());
        there()->viewer()->view()->setTopLine(700);
        QTRY_COMPARE(here()->viewer()->view()->topLine(), 700);
        there()->viewer()->goBack();
        QTRY_COMPARE(shown(here()), u"first/src/other.cpp"_s);
    }

    // Each window answers what the user does, and not what the other one does because of it
    void quiet()
    {
        QTest::qWait(400);
        QSignalSpy hereSpy(here(), &Workspace::stateChanged), thereSpy(there(), &Workspace::stateChanged);
        QTest::qWait(1500);
        QCOMPARE(hereSpy.count(), 0);
        QCOMPARE(thereSpy.count(), 0);
        const QVariantMap first = here()->shared(), second = there()->shared();
        for (auto it = first.cbegin(); it != first.cend(); ++it) {
            QVERIFY2(second.value(it.key()) == it.value(), qPrintable(it.key()));
        }
        QCOMPARE(first.size(), second.size());
    }

    void comments()
    {
        act(there());
        there()->viewer()->setComments({{{there()->model()->repos()[0], u"src/other.cpp"_s, false, QString(), 1, 1}, u"int other = 2;"_s, u"Why?"_s}});
        emit there()->viewer()->commentsChanged();
        QTRY_COMPARE(here()->viewer()->comments().size(), 1);
        QCOMPARE(here()->viewer()->comments()[0].text, u"Why?"_s);
        QCOMPARE(here()->viewer()->comments()[0].location.repo, here()->model()->repos()[0]);
        act(here());
        here()->viewer()->setComments({});
        emit here()->viewer()->commentsChanged();
        QTRY_VERIFY(there()->viewer()->comments().isEmpty());
    }

    void compare()
    {
        mFirst->commit("Newer");
        QTRY_VERIFY(files(there()).isEmpty());
        act(there());
        Compare compare = there()->model()->repos()[0]->compare();
        compare.wholeBranch = true;
        compare.base = u"side"_s;
        there()->model()->repos()[0]->setCompare(compare);
        emit there()->viewer()->compareChanged();
        QTRY_COMPARE(here()->model()->repos()[0]->compare().base, u"side"_s);
        QTRY_COMPARE(files(there()), (QStringList{u"Anew.txt"_s, u"Msrc/other.cpp"_s}));
        act(here());
        compare = {};
        here()->model()->repos()[0]->setCompare(compare);
        emit here()->viewer()->compareChanged();
        QTRY_VERIFY(there()->model()->repos()[0]->compare().base.isEmpty());
        QTRY_VERIFY(files(there()).isEmpty());
    }

    void lists()
    {
        act(there());
        there()->showList(Workspace::Files);
        QTRY_COMPARE(here()->list(), Workspace::Files);
        act(here());
        here()->showList(Workspace::Review);
        QTRY_COMPARE(there()->list(), Workspace::Review);
        act(there());
        there()->showList(Workspace::History);
        QTRY_COMPARE(here()->list(), Workspace::History);
        auto *log = here()->findChild<LogPanel *>();
        QTRY_VERIFY(log->findChild<RepoTree *>()->model()->rowCount() >= 2);
        there()->findChild<LogPanel *>()->showOnly(there()->model()->repos()[0], u"src/long.cpp"_s, true);
        there()->findChild<LogPanel *>()->findChild<QLineEdit *>()->setText(u"new"_s);
        QTRY_COMPARE(log->findChild<QLineEdit *>()->text(), u"new"_s);
        QVERIFY(!log->findChild<QWidget *>(u"onlyFolders"_s)->isHidden());
        act(here());
        log->findChild<QLineEdit *>()->clear();
        log->showOnly(log->repo(), QString(), false);
        QTRY_VERIFY(there()->findChild<LogPanel *>()->findChild<QWidget *>(u"onlyFolders"_s)->isHidden());
        QCOMPARE(there()->findChild<LogPanel *>()->findChild<QLineEdit *>()->text(), QString());
        act(there());
        there()->showList(Workspace::Changes);
        QTRY_COMPARE(here()->list(), Workspace::Changes);
    }

    void reads()
    {
        // The same as when it is read directly
        RepoSource &local = *RepoSource::local();
        const auto source = there()->model()->repos()[0]->source();
        QVERIFY(!source->isLocal());
        const QString path = mFirst->path;
        QStringList files;
        QList<Commit> commits;
        QList<Branch> branches;
        QList<FileChange> commitFiles;
        Log log, same;
        Commit message;
        DiffRequest request{path, QString(), {}, true};
        request.commit = u"HEAD~1"_s;
        request.more = {{u"src/long.cpp"_s, 1, 5}};
        Diff diff;
        FoundRepos found;
        bool ok = false;
        std::atomic_bool done = false;
        auto *thread = QThread::create([&]() {
            files = source->files(path, true, ok, nullptr);
            commits = source->commits(path, QString(), 10, QString(), nullptr);
            branches = source->branches(path, nullptr);
            diff = source->diff(request, nullptr);
            log = source->log(path, {LogRequest::All}, {}, nullptr);
            same = source->log(path, {LogRequest::All}, log.key, nullptr);
            commitFiles = source->commitFiles(path, commits.value(0).hash, QString(), nullptr);
            message = source->message(path, commits.value(0).hash, nullptr);
            found = source->find({QFileInfo(path).path(), mSecond->path}, false, nullptr);
            done = true;
        });
        thread->start();
        QTRY_VERIFY(done);
        thread->wait();
        delete thread;
        QVERIFY(ok);
        bool localOk = false;
        QCOMPARE(files, local.files(path, true, localOk, nullptr));
        QCOMPARE(commits.size(), 2);
        QCOMPARE(commits[0].subject, u"Newer"_s);
        QCOMPARE(branches.size(), local.branches(path, nullptr).size());
        const Diff localDiff = local.diff(request, nullptr);
        QVERIFY(!diff.lines.isEmpty());
        QCOMPARE(diff.lines.size(), localDiff.lines.size());
        for (qsizetype i = 0; i < diff.lines.size(); i++) {
            QCOMPARE(diff.lines[i].text, localDiff.lines[i].text);
            QCOMPARE(diff.lines[i].hidden, localDiff.lines[i].hidden);
        }
        const Log localLog = local.log(path, {LogRequest::All}, {}, nullptr);
        QCOMPARE(log.entries, localLog.entries);
        QVERIFY(log.entries.size() >= 2 && log.key == localLog.key && log.isAll && same.isSame);
        QCOMPARE(message.hash.size(), 40);
        QCOMPARE(message, local.message(path, commits[0].hash, nullptr));
        QVERIFY(!commitFiles.isEmpty());
        QCOMPARE(commitFiles, local.commitFiles(path, commits[0].hash, QString(), nullptr));
        QCOMPARE(found.repos, QStringList{mSecond->path});
        QCOMPARE(found.inside.size(), 1);
        QCOMPARE(found.inside[0].path, path);

        SearchDialog search(there()->model()->repos(), there()->model()->repos()[0], u"line 2999"_s);
        search.show();
        QTRY_VERIFY(!search.rows().isEmpty());
        QCOMPARE(search.rows()[0].hit.file, u"src/long.cpp"_s);
        QCOMPARE(search.rows()[0].hit.line, 2999);
    }

    void pdf()
    {
        const qsizetype count = files(here()).size();
        mFirst->write(u"new.pdf"_s, makePdf(2, Qt::blue, u"Word"_s));
        QTRY_COMPARE(files(there()).size(), count + 1);
        open(there(), u"new.pdf"_s);
        QTRY_VERIFY(there()->findChild<PdfPages *>());
        QTRY_COMPARE(there()->findChild<PdfPages *>()->count(), 2);
        QVERIFY(QFile::remove(mFirst->path + u"/new.pdf"_s));
        QTRY_COMPARE(files(there()).size(), count);
        there()->viewer()->closeTab();
    }

    // Keys do not wait for a large answer, and nothing is lost with the connection
    void largeAndLost()
    {
        mFirst->write(u"large.txt"_s, numbered(1, 100000));
        QTRY_COMPARE(files(there()).size(), 1);
        open(there(), u"large.txt"_s);
        cut();
        QTRY_VERIFY(!mTab->isConnected());
        QVERIFY(!there()->isEnabled());
        here()->viewer()->closeTab(); // What is there counts in the end
        open(here(), u"large.txt"_s, true);
        QTRY_VERIFY(mTab->isConnected());
        QTRY_COMPARE(shown(there()), u"first/large.txt all"_s);
        QTRY_VERIFY_WITH_TIMEOUT(text(there()).size() > 1000000 && text(there()) == text(here()), 20000);
        QVERIFY(there()->isEnabled());
        QFile::remove(mFirst->path + u"/large.txt"_s);
        QTRY_VERIFY(files(there()).isEmpty());
    }

    void addAndRemove()
    {
        TempRepo third(u"third"_s);
        third.write(u"c.txt"_s, "c\n");
        act(there());
        there()->addFolders({third.path}, false);
        QTRY_COMPARE(repos(here()).size(), 3);
        QCOMPARE(repos(here()), repos(there()));
        QTRY_COMPARE(files(there(), 2), QStringList{u"?c.txt"_s});

        // Opened there with a command, while the user works here
        act(there());
        TempRepo fourth(u"fourth"_s);
        fourth.write(u"d.txt"_s, "d\n");
        here()->addFolders({fourth.path}, false);
        QTRY_COMPARE(repos(there()).size(), 4);
        QTRY_COMPARE(files(there(), 3), QStringList{u"?d.txt"_s});
    }

    // What is written or added in one of them stays, also when the other one tells something at the same time
    void bothAtOnce()
    {
        const Location line{here()->model()->repos()[0], u"src/long.cpp"_s, false, QString(), 5, 5};
        open(there(), u"src/long.cpp"_s, true);
        QTRY_VERIFY(text(there()).size() > 20000);
        TempRepo fifth(u"fifth"_s);
        const qsizetype count = repos(here()).size();
        for (int i = 0; i < 100; i++) { // The user scrolls
            QTest::keyClick(there()->viewer()->view(), Qt::Key_Shift);
            there()->viewer()->view()->setTopLine(100 + 10 * i);
            QTest::qWait(10);
            if (i == 30) {
                here()->addFolders({fifth.path}, false);
                here()->viewer()->setComments({{line, u"line 5"_s, u"From here"_s}});
                emit here()->viewer()->commentsChanged();
            }
        }
        QTRY_COMPARE(repos(there()).size(), count + 1);
        QTRY_COMPARE(there()->viewer()->comments().size(), 1);
        QTRY_COMPARE(here()->viewer()->view()->topLine(), 1090);
        QCOMPARE(repos(here()), repos(there()));
        QCOMPARE(here()->viewer()->comments().size(), 1);
    }

    // A comment that was written while nobody knew yet that the connection is lost
    void commentWhileLost()
    {
        act(there());
        QTest::qWait(300);
        freeze();
        QList<Comment> comments = there()->viewer()->comments();
        comments.append({{there()->model()->repos()[0], u"src/long.cpp"_s, false, QString(), 9, 9}, u"line 9"_s, u"Meanwhile"_s});
        there()->viewer()->setComments(comments);
        emit there()->viewer()->commentsChanged();
        QTest::qWait(300);
        cutFrozen();
        QTRY_VERIFY(!mTab->isConnected());
        QVERIFY(!there()->isEnabled());
        QTRY_VERIFY(there()->isEnabled());
        QTRY_COMPARE(here()->viewer()->comments().size(), 2);
        QCOMPARE(there()->viewer()->comments().size(), 2);
        act(there());
        there()->viewer()->setComments({});
        emit there()->viewer()->commentsChanged();
        QTRY_VERIFY(here()->viewer()->comments().isEmpty());
    }

    void places()
    {
        act(here());
        here()->showPlaces(u"Found"_s, {{here()->model()->repos()[0], u"src/long.cpp"_s, true, QString(), 20, 20},
                                       {here()->model()->repos()[0], u"src/other.cpp"_s, true, QString(), 1, 1}});
        QTRY_COMPARE(there()->shared().value(u"places/size"_s).toInt(), 2);
        QTRY_COMPARE(shown(there()), u"first/src/long.cpp all"_s);
        act(there());
        there()->clearPlaces();
        QTRY_COMPARE(here()->shared().value(u"places/size"_s).toInt(), 0);
        open(here(), u"src/other.cpp"_s);
        QTRY_COMPARE(shown(there()), u"first/src/other.cpp"_s);
        QCOMPARE(there()->shared().value(u"places/size"_s).toInt(), 0);
    }

    void merge()
    {
        auto state = [](const QStringList &paths, const QString &wish) {
            QVariantMap map{{u"wish"_s, wish}, {u"repositories/size"_s, QString::number(paths.size())}};
            for (int i = 0; i < paths.size(); i++) {
                map.insert(u"repositories/%1/path"_s.arg(i + 1), paths[i]);
                map.insert(u"repositories/%1/color"_s.arg(i + 1), paths[i] + u" color"_s);
            }
            return map;
        };
        const QVariantMap before = state({u"a"_s, u"b"_s}, u"old"_s);
        auto merged = [&](const QVariantMap &theirs, const QVariantMap &mine) {
            SharedPeer peer;
            peer.pack(u"tab"_s, before);
            peer.wasTaken(1);
            return peer.merge(1, theirs, mine);
        };
        QCOMPARE(merged(state({u"b"_s}, u"old"_s), before), state({u"b"_s}, u"old"_s));
        QCOMPARE(merged(before, state({u"a"_s, u"b"_s, u"c"_s}, u"mine"_s)), state({u"a"_s, u"b"_s, u"c"_s}, u"mine"_s));
        QCOMPARE(merged(state({u"b"_s, u"d"_s}, u"theirs"_s), state({u"a"_s, u"b"_s, u"c"_s}, u"old"_s)), state({u"b"_s, u"d"_s, u"c"_s}, u"theirs"_s));
    }

    // What the user opens in one is not lost when the other one goes somewhere by itself at the same moment, as Follow does
    void openAtTheSameTime()
    {
        open(here(), u"readme.md"_s);
        QTRY_COMPARE(shown(there()), shown(here()));
        open(there(), u"src/other.cpp"_s);
        here()->viewer()->open({here()->model()->repos()[0], u"src/long.cpp"_s}, Viewer::Follow);
        here()->findChild<SharedTab *>()->tellNow(); // Before the one there says anything
        QTRY_COMPARE(shown(here()), u"first/src/other.cpp"_s);
        QTest::qWait(500);
        QCOMPARE(shown(here()), u"first/src/other.cpp"_s);
        QCOMPARE(shown(there()), u"first/src/other.cpp"_s);
        act(here());
    }

    // Following goes to the same place in both
    void follow()
    {
        act(here());
        here()->setFollow(true);
        QTRY_VERIFY(there()->follow());
        mSecond->write(u"b.txt"_s, "b\nmore\n");
        QTRY_COMPARE(shown(here()), u"second/b.txt"_s);
        QTRY_COMPARE(shown(there()), u"second/b.txt"_s);
        QTRY_VERIFY(text(there()).contains(u"more"_s));
        mSecond->write(u"added.txt"_s, "added\n"); // Is not in the list here yet when it is opened there
        QTRY_COMPARE(shown(there()), u"second/added.txt"_s);
        QTRY_VERIFY2(text(there()).contains(u"added"_s), qPrintable(text(there()) + u" / "_s + text(here())));
        act(here());
        here()->setFollow(false);
        QTRY_VERIFY(!there()->follow());
    }

    void terminals()
    {
        mTab->activateWindow();
        QTRY_VERIFY(mTab->isActiveWindow());
        there()->setFocus();
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_F12);
        QTRY_VERIFY(mTab->current() && mTab->current()->isVisible());
        Terminal *terminal = mTab->current();
        QTRY_VERIFY(terminal->text().trimmed().startsWith(u'$'));
        QTRY_COMPARE(QApplication::focusWidget(), terminal);
        emit there()->terminalWanted(mSecond->path);
        QTRY_VERIFY(mTab->current() != terminal);
        QTest::keyClicks(mTab->current(), u"pwd\r"_s);
        QTRY_VERIFY(mTab->current()->text().contains(mSecond->path));
        emit mTab->current()->linkClicked(u"b.txt:2"_s);
        QTRY_COMPARE(shown(there()), u"second/b.txt all"_s);
        QTRY_COMPARE(there()->viewer()->current().firstLine, 2);
        QTRY_COMPARE(shown(here()), u"second/b.txt all"_s);

        // A new one in a folder
        terminal = mTab->current();
        emit there()->terminalWanted(mFirst->path, QString(), mFirst->path + u"/src"_s);
        QTRY_VERIFY(mTab->current() != terminal);
        QTest::keyClicks(mTab->current(), u"pwd\r"_s);
        QTRY_VERIFY(mTab->current()->text().contains(mFirst->path + u"/src\n"_s));
        QTest::keyClick(mTab->current(), Qt::Key_F12);
        QTRY_VERIFY(!mTab->current());
        QVERIFY(there()->isAncestorOf(QApplication::focusWidget()));
    }

    void severalTabs()
    {
        TempRepo other(u"another"_s);
        other.write(u"x.txt"_s, "x\n");
        const QString set = mDir.path() + u"/set.md"_s;
        QFile file(set);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("# Set\n\n- `" + other.path.toUtf8() + "`\n");
        file.close();
        Workspace *first = there();
        mMain->open({set});
        auto *tabs = mTab->findChild<TabBar *>();
        QTRY_COMPARE(tabs->count(), 2);
        QCOMPARE(there(), first); // Each window has its own one in front
        tabs->setCurrentIndex(1);
        QTRY_VERIFY(there() && there() != first);
        QTRY_COMPARE(files(there()), QStringList{u"?x.txt"_s});
        // Closed there while there is a question here
        bool wasOpen = false;
        QTimer::singleShot(600, this, [&]() {
            wasOpen = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            mMain->closeTab(2);
        });
        there()->addFolders({QDir::rootPath() + u"proc/self"_s});
        QTRY_VERIFY(wasOpen);
        QTRY_COMPARE(tabs->count(), 1);
        QTRY_VERIFY(!QApplication::activeModalWidget());
        QCOMPARE(there(), first);
    }

    // It is still read while only the other window is looked at
    void minimized()
    {
        mMain->setWindowState(Qt::WindowMinimized);
        mFirst->write(u"while.txt"_s, "x\n");
        QTRY_COMPARE(files(there()), QStringList{u"?while.txt"_s});
        mMain->setWindowState(Qt::WindowNoState);
    }

    void closedWhileItReads()
    {
        open(there(), u"src/long.cpp"_s, true);
        there()->showList(Workspace::Files);
        mTab.reset();
        QTRY_VERIFY(mMain->host()->names().isEmpty());
        open(here(), u"src/other.cpp"_s, true);
        QTRY_VERIFY(text(here()).contains(u"int other"_s));
    }
};

QTEST_MAIN(TestRemoteRepos)
#include "test_remoterepos.moc"
