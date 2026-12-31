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

#include "diffview.h"
#include "filespanel.h"
#include "commitdialog.h"
#include "pageview.h"
#include "logpanel.h"
#include "logmodel.h"
#include "repobox.h"
#include "repomodel.h"
#include "temprepo.h"
#include "theme.h"
#include "viewer.h"
#include "workspace.h"
#include <QAbstractItemModelTester>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QToolButton>

using namespace Qt::StringLiterals;

// The history of a repository, as it is read and as it is listed
class TestLog : public QObject
{
    Q_OBJECT

private:
    static QStringList subjects(const Log &log)
    {
        QStringList list;
        for (const Log::Entry &entry : log.entries) {
            list.append(entry.subject);
        }
        return list;
    }
    static QStringList subjects(const QAbstractItemModel *model)
    {
        QStringList list;
        for (int row = 0; row < model->rowCount(); row++) {
            list.append(model->index(row, 0).data().toString());
        }
        return list;
    }
    // main: One, Two, Merge work (tag v1), Last. work: Work, More work. Each commit has another time.
    static void fill(const TempRepo &repo)
    {
        int time = 1700000000;
        const auto commit = [&](const QByteArray &subject) {
            qputenv("GIT_COMMITTER_DATE", QByteArray::number(time += 1000) + " +0000");
            repo.commit(subject);
        };
        repo.write(u"src/old name.txt"_s, numbered(1, 30));
        commit("One");
        repo.git({"checkout", "-q", "-b", "work"});
        repo.write(u"work.txt"_s, "1\n");
        commit("Work");
        repo.write(u"work.txt"_s, "2\n");
        repo.write(u"doc/a.md"_s, "2\n");
        commit("More work");
        repo.git({"checkout", "-q", "main"});
        repo.git({"mv", "src/old name.txt", "src/new.txt"});
        commit("Two\n\nWith more about it");
        qputenv("GIT_COMMITTER_DATE", QByteArray::number(time += 1000) + " +0000");
        repo.git({"merge", "-q", "--no-ff", "-m", "Merge work", "work"});
        repo.git({"tag", "v1"});
        repo.git({"update-ref", "refs/remotes/origin/main", "HEAD"});
        repo.write(u"src/new.txt"_s, numbered(1, 31));
        commit("Last");
        qunsetenv("GIT_COMMITTER_DATE");
    }
    static QMenu *menuOf(Workspace &window)
    {
        for (QMenu *menu : window.findChildren<QMenu *>()) {
            if (menu->isVisible()) {
                return menu;
            }
        }
        return nullptr;
    }
    static QAction *find(const QMenu *menu, const QString &text)
    {
        for (QAction *action : menu ? menu->actions() : QList<QAction *>()) {
            if (action->text() == text) {
                return action;
            }
        }
        return nullptr;
    }
    static QString hint(const LogPanel *panel)
    {
        return panel->findChild<QLabel *>(u"hint"_s)->text();
    }

private slots:
    void initTestCase()
    {
        applyTheme(false);
    }

    void reads()
    {
        TempRepo repo;
        QVERIFY(readLog(repo.path, {}).entries.isEmpty()); // No commits yet
        QVERIFY(readLog(repo.path, {LogRequest::All}).error.isEmpty());
        fill(repo);

        const Log log = readLog(repo.path, {});
        QVERIFY2(log.error.isEmpty(), qPrintable(log.error));
        QCOMPARE(subjects(log), QStringList({u"Last"_s, u"Merge work"_s, u"Two"_s, u"More work"_s, u"Work"_s, u"One"_s}));
        QVERIFY(log.isAll && !log.isSame);
        QCOMPARE(log.entries[0].branches, QStringList{u"main"_s});
        QCOMPARE(log.entries[0].author, u"Test"_s);
        QCOMPARE(log.entries[0].time, 1700006000000);
        QCOMPARE(log.entries[1].tags, QStringList{u"v1"_s});
        QCOMPARE(log.entries[1].remotes, QStringList{u"origin/main"_s});
        QCOMPARE(log.entries[1].parents, QStringList({log.entries[2].hash, log.entries[3].hash}));
        QCOMPARE(log.entries[3].branches, QStringList{u"work"_s});
        QVERIFY(log.entries[5].parents.isEmpty());
        QCOMPARE(readLog(repo.path, {LogRequest::One, u"work"_s}).entries.size(), 3);
        QVERIFY(!readLog(repo.path, {LogRequest::One, u"--all"_s}).error.isEmpty());

        // Only the newest ones, and it is known that there are more
        const Log short_ = readLog(repo.path, {}, {}, {}, 2);
        QCOMPARE(subjects(short_), QStringList({u"Last"_s, u"Merge work"_s}));
        QVERIFY(!short_.isAll && readLog(repo.path, {}, {}, {}, 6).isAll);

        // A file with the name that it had before, and a folder
        const Log file = readLog(repo.path, {LogRequest::CheckedOut, QString(), u"src/new.txt"_s, true});
        QCOMPARE(subjects(file), QStringList({u"Last"_s, u"Two"_s, u"One"_s}));
        QCOMPARE(file.entries[0].files.size(), 1);
        QCOMPARE(file.entries[0].files[0].added, 1);
        QCOMPARE(file.entries[1].files[0].oldPath, u"src/old name.txt"_s);
        QCOMPARE(file.entries[2].files[0].path, u"src/old name.txt"_s);
        QCOMPARE(subjects(readLog(repo.path, {LogRequest::CheckedOut, QString(), u"doc"_s})), QStringList{u"More work"_s});

        const QList<FileChange> files = listCommitFiles(repo.path, log.entries[3].hash);
        QCOMPARE(files.size(), 2);
        QCOMPARE(files[0].path, u"doc/a.md"_s);
        QCOMPARE(files[1].added, 1);
        QCOMPARE(listCommitFiles(repo.path, log.entries[1].hash).size(), 2); // What the merge brought
        QCOMPARE(listCommitFiles(repo.path, log.entries[3].hash, u"doc"_s).size(), 1);

        // It is only read again when something in it can be different
        QVERIFY(readLog(repo.path, {}, log.key).isSame);
        repo.write(u"src/new.txt"_s, "other\n");
        QVERIFY(readLog(repo.path, {}, log.key).isSame);
        repo.git({"branch", "another"});
        QVERIFY(!readLog(repo.path, {}, log.key).isSame);
        const Log now = readLog(repo.path, {});
        repo.git({"symbolic-ref", "HEAD", "refs/heads/another"}); // The same commit
        QVERIFY(!readLog(repo.path, {}, now.key).isSame);
    }

    void lines()
    {
        const auto make = [](const QList<QStringList> &rows) { // A commit and its parents
            QList<Log::Entry> entries;
            for (const QStringList &row : rows) {
                Log::Entry entry;
                entry.hash = row[0];
                entry.parents = row.mid(1);
                entries.append(entry);
            }
            return findLines(entries);
        };
        const auto check = [](const LogLines &lines, int column, quint64 past, quint64 up, quint64 down) {
            QCOMPARE(lines.column, column);
            QCOMPARE(lines.past, past);
            QCOMPARE(lines.up, up);
            QCOMPARE(lines.down, down);
        };
        QList<LogLines> lines = make({{u"c"_s, u"b"_s}, {u"b"_s, u"a"_s}, {u"a"_s}});
        check(lines[0], 0, 0, 0, 1);
        check(lines[1], 0, 0, 1, 1);
        check(lines[2], 0, 0, 1, 0);

        // m merges b, which came from a as c did
        lines = make({{u"m"_s, u"c"_s, u"b"_s}, {u"b"_s, u"a"_s}, {u"c"_s, u"a"_s}, {u"a"_s}});
        check(lines[0], 0, 0, 0, 3);
        check(lines[1], 1, 1, 2, 2);
        check(lines[2], 0, 2, 1, 2); // It goes to the line that is on its way to a
        check(lines[3], 1, 0, 2, 0);

        // Two branches that nothing merged, and a place that is used again
        lines = make({{u"x"_s, u"a"_s}, {u"y"_s, u"a"_s}, {u"a"_s, u"0"_s}, {u"z"_s, u"0"_s}});
        check(lines[1], 1, 1, 0, 1);
        check(lines[2], 0, 0, 1, 1);
        check(lines[3], 1, 1, 0, 1);

        QList<QStringList> many;
        for (int i = 0; i < 100; i++) { // More than there are bits
            many.append({u"t%1"_s.arg(i), u"p%1"_s.arg(i)});
        }
        QCOMPARE(make(many)[99].column, 99);
        QCOMPARE(make(many)[99].down, 0);
    }

    void model()
    {
        QList<Log::Entry> entries;
        for (int i = 0; i < 5; i++) {
            Log::Entry entry;
            entry.hash = u"abc%1"_s.arg(i);
            entry.subject = u"Subject %1"_s.arg(i);
            entry.author = i % 2 ? u"Ann"_s : u"Bob"_s;
            entries.append(entry);
        }
        entries[4].tags = QStringList{u"v2"_s};
        LogModel model;
        const QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setEntries(entries, true, true);
        QSignalSpy wanted(&model, &LogModel::filesWanted);
        const QModelIndex third = model.index(2, 0);
        wanted.clear();
        QVERIFY(model.hasChildren(third) && model.lines(third));
        model.fetchMore(third);
        model.fetchMore(third);
        QVERIFY(wanted.size() <= 1); // The tester can have asked for it
        FileChange file;
        file.path = u"a.txt"_s;
        model.setFiles(u"abc2"_s, {file, file});
        QCOMPARE(model.rowCount(third), 2);
        QCOMPARE(model.parent(model.index(1, 0, third)), third);
        QCOMPARE(model.file(model.index(1, 0, third))->path, u"a.txt"_s);

        model.setFilter(u"bob SUB"_s);
        QCOMPARE(subjects(&model), QStringList({u"Subject 0"_s, u"Subject 2"_s, u"Subject 4"_s}));
        QCOMPARE(model.rowCount(model.index(1, 0)), 2);
        QCOMPARE(model.parent(model.index(0, 0, model.index(1, 0))).row(), 1);
        QVERIFY(!model.lines(model.index(0, 0))); // They would go to commits that are not listed
        model.setFilter(u"v2"_s);
        QCOMPARE(model.rowCount(), 1);
        model.setFilter(u"ABC1"_s);
        QCOMPARE(model.rowCount(), 1);
        model.setFilter(u"abc1234567"_s); // A whole hash
        QCOMPARE(model.rowCount(), 1);
        QVERIFY(!model.find(u"abc2"_s).isValid() && model.find(u"abc1234567"_s).isValid());
        model.setFilter(u"nothing"_s);
        QCOMPARE(model.rowCount(), 0);
        model.setFiles(u"abc0"_s, {file}); // While it is not listed
        model.setFilter(QString());
        QCOMPARE(model.rowCount(), 5);
    }

    void panel()
    {
        TempRepo repo;
        fill(repo);
        TempHome home;
        const QString state = home.dir.path() + u"/one.vesc_desk"_s;
        const auto listOf = [](Workspace &window) { return window.findChild<LogPanel *>()->findChild<RepoTree *>(); };
        {
            Workspace window(state);
            window.resize(1000, 600);
            window.addRepo(repo.path);
            window.show();
            QTRY_VERIFY(window.model()->repos()[0]->hasState());
            for (QPushButton *button : window.findChildren<QPushButton *>()) {
                if (button->accessibleName() == "Log"_L1) {
                    button->click();
                }
            }
            QCOMPARE(window.list(), Workspace::History);
            auto *panel = window.findChild<LogPanel *>();
            RepoTree *tree = listOf(window);
            const auto *model = static_cast<const LogModel *>(tree->model());
            QTRY_COMPARE(model->rowCount(), 6);
            QCOMPARE(hint(panel), u"6 commits"_s);

            // A click shows what a commit changed, and its files are read when it is opened
            const auto click = [&](const QModelIndex &index) {
                tree->scrollTo(index);
                QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(index).center());
            };
            const auto text = [&]() { return window.viewer()->view()->toPlainText(); };
            click(model->index(2, 0));
            QTRY_VERIFY(text().contains(u"With more about it"_s));
            QCOMPARE(window.viewer()->current().commit, model->entry(model->index(2, 0))->hash);

            // The button on it shows the whole message in a dialog, which stays open for the next ones
            auto *button = tree->findChild<QToolButton *>(u"rowButton"_s);
            const auto isAt = [&](const QModelIndex &index) { return button->isVisible() && tree->visualRect(index).contains(button->geometry()); };
            QTRY_VERIFY(isAt(model->index(2, 0)));
            button->click();
            QTRY_VERIFY(panel->findChild<CommitDialog *>());
            QPointer<CommitDialog> dialog = panel->findChild<CommitDialog *>();
            const auto message = [&]() { return dialog->findChild<PageView *>()->toPlainText(); };
            QTRY_VERIFY(dialog->isVisible());
            QCOMPARE(message(), u"Two\nWith more about it"_s);
            const auto copied = [&](const QString &what) {
                for (QPushButton *one : dialog->findChildren<QPushButton *>()) {
                    if (one->text() == what) {
                        one->click();
                    }
                }
                return QGuiApplication::clipboard()->text();
            };
            QCOMPARE(copied(u"Copy Message"_s), u"Two\n\nWith more about it"_s);
            QCOMPARE(copied(u"Copy Hash"_s), QString::fromUtf8(repo.git({"rev-parse", "HEAD~2"})).trimmed());
            QTest::mouseMove(tree->viewport(), tree->visualRect(model->index(4, 0)).center()); // It is on the one under the mouse
            QTRY_VERIFY(isAt(model->index(4, 0)));
            const QString subject = model->entry(model->index(4, 0))->subject;
            button->click();
            QTRY_COMPARE(message(), subject);
            QCOMPARE(tree->currentIndex(), model->index(2, 0)); // That does not choose it
            click(model->index(3, 0));
            QTRY_COMPARE(message(), model->entry(model->index(3, 0))->subject);
            dialog->reject();
            QTRY_VERIFY(!dialog);
            window.activateWindow(); // Nothing does that here after a dialog
            QVERIFY(QTest::qWaitForWindowActive(&window));

            tree->expand(model->index(3, 0));
            QTRY_COMPARE(model->rowCount(model->index(3, 0)), 2);
            QVERIFY(tree->isExpanded(model->index(3, 0)));
            click(model->index(1, 0, model->index(3, 0)));
            QTRY_COMPARE(window.viewer()->current().path, u"work.txt"_s);
            QTRY_VERIFY(text().contains(u"+2"_s) || text().contains(u'2'));

            // A new commit comes at the top, and what is open and marked stays
            repo.write(u"src/new.txt"_s, numbered(1, 32));
            repo.commit("Newest");
            QTRY_COMPARE(model->rowCount(), 7);
            QCOMPARE(model->rowCount(model->index(4, 0)), 2); // Nothing is read again for it
            QCOMPARE(tree->currentIndex(), model->index(1, 0, model->index(4, 0)));
            QVERIFY(tree->isExpanded(model->index(4, 0)));

            // Another branch, without checking it out
            auto *branches = panel->findChildren<QComboBox *>().last();
            QTRY_COMPARE(branches->itemText(0), u"main"_s);
            QCOMPARE(branches->itemText(1), u"All Branches"_s);
            branches->setCurrentIndex(branches->findText(u"work"_s));
            emit branches->activated(branches->currentIndex());
            QTRY_COMPARE(subjects(model), QStringList({u"More work"_s, u"Work"_s, u"One"_s}));
            QCOMPARE(repo.git({"branch", "--show-current"}), "main\n");
            branches->setCurrentIndex(0);
            emit branches->activated(0);
            QTRY_COMPARE(model->rowCount(), 7);

            // The filter
            auto *filter = panel->findChild<QLineEdit *>();
            QTest::keyClicks(filter, u"work"_s);
            QCOMPARE(subjects(model), QStringList({u"Merge work"_s, u"More work"_s, u"Work"_s}));
            QCOMPARE(hint(panel), u"3 of 7"_s);
            QTest::keyClick(filter, Qt::Key_Down);
            QCOMPARE(QApplication::focusWidget(), tree);
            filter->clear();
            QCOMPARE(model->rowCount(), 7);

            // The log of one file, from the menu of the list with all files
            window.showList(Workspace::Files);
            auto *files = window.findChild<FilesPanel *>();
            emit files->menuWanted(window.model()->repos()[0], u"src/new.txt"_s, false, QPoint());
            QTRY_VERIFY(menuOf(window));
            QVERIFY(find(menuOf(window), u"Log of This File"_s));
            find(menuOf(window), u"Log of This File"_s)->trigger();
            menuOf(window)->close();
            QCOMPARE(window.list(), Workspace::History);
            QTRY_COMPARE(subjects(model), QStringList({u"Newest"_s, u"Last"_s, u"Two"_s, u"One"_s}));
            QVERIFY(!model->hasChildren(model->index(0, 0)) && !model->lines(model->index(0, 0)));
            click(model->index(3, 0));
            QCOMPARE(window.viewer()->current().path, u"src/old name.txt"_s); // Its name then
            QCOMPARE(tree->currentIndex(), model->index(3, 0));
            window.saveAll();
        }

        // It goes on there, and the whole repository is one click away
        Workspace again(state);
        again.resize(1000, 600);
        again.show();
        QCOMPARE(again.list(), Workspace::History);
        RepoTree *tree = listOf(again);
        QTRY_COMPARE(subjects(tree->model()), QStringList({u"Newest"_s, u"Last"_s, u"Two"_s, u"One"_s}));
        QTRY_COMPARE(tree->currentIndex().row(), 3);
        for (QToolButton *button : again.findChild<LogPanel *>()->findChildren<QToolButton *>()) {
            if (button->accessibleName() == "The Whole Repository"_L1) {
                QVERIFY(button->isVisible());
                button->click();
                QVERIFY(!button->isVisible());
            }
        }
        QTRY_COMPARE(tree->model()->rowCount(), 7);

        // Only a folder of the repository, as in the other lists
        again.viewer()->setFolder(again.model()->repos()[0], u"doc"_s);
        QTRY_COMPARE(subjects(tree->model()), QStringList{u"More work"_s});
        tree->expand(tree->model()->index(0, 0));
        QTRY_COMPARE(tree->model()->rowCount(tree->model()->index(0, 0)), 1); // Only what is in it
        again.viewer()->setFolder(again.model()->repos()[0], QString());
        QTRY_COMPARE(tree->model()->rowCount(), 7);
        emit again.findChild<FilesPanel *>()->menuWanted(again.model()->repos()[0], QString(), false, QPoint());
        QTRY_VERIFY(find(menuOf(again), u"Remove from List"_s));
        find(menuOf(again), u"Remove from List"_s)->trigger();
        QCOMPARE(tree->model()->rowCount(), 0);
        QVERIFY(!again.findChild<LogPanel *>()->repo());
    }

    void messages()
    {
        // Lines that were broken to keep them short are one paragraph, and others stay
        QCOMPARE(messageMarkdown(u"Fix *this* <T>"_s, QString()).trimmed(), u"### Fix \\*this\\* \\<T>"_s);
        QCOMPARE(messageMarkdown(u"One"_s, u"The first line goes on in the\nsecond one. This one ends\nhere\n\nCloses: 12\nSigned-off-by: A B <a@b.c>"_s),
                 u"### One\n\nThe first line goes on in the\nsecond one. This one ends\nhere\n\nCloses: 12  \nSigned-off-by: A B \\<a@b.c>\n"_s);
        QCOMPARE(messageMarkdown(u"One"_s, u"All of these are short\nyes\nno"_s), u"### One\n\nAll of these are short\nyes  \nno\n"_s);
        QCOMPARE(messageMarkdown(u"One"_s, u"- `QList<int>` and <b>\n- ![x](y.png)\n\n    a < b"_s),
                 u"### One\n\n- `QList<int>` and \\<b>  \n- \\![x](y.png)\n\n    a < b\n"_s);
        QCOMPARE(messageMarkdown(u"One"_s, u"Usage:\n    tool <file>"_s), u"### One\n\nUsage:  \n    tool \\<file>\n"_s); // It is no code there
        QVERIFY(messageMarkdown(u"Long "_s.repeated(40), QString()).startsWith(u"Long"_s)); // Not as a title

        const TempRepo repo;
        repo.write(u"a"_s, "a");
        repo.commit("One two\n\nThree\n");
        const Commit commit = readMessage(repo.path, u"HEAD"_s);
        QCOMPARE(commit.subject, u"One two"_s);
        QCOMPARE(commit.body, u"Three"_s);
        QCOMPARE(commit.hash.size(), 40);
        QVERIFY(commit.time > 0 && !commit.author.isEmpty());
        QVERIFY(readMessage(repo.path, u"nothing"_s).hash.isEmpty());
    }

    // What the user looks at stays there when there are new commits above it
    void keepsPlace()
    {
        TempRepo repo;
        for (int i = 0; i < 80; i++) {
            repo.git({"commit", "-q", "--allow-empty", "-m", "Commit " + QByteArray::number(i)});
        }
        TempHome home;
        Workspace window(home.dir.path() + u"/one.vesc_desk"_s);
        window.resize(1000, 400);
        window.addRepo(repo.path);
        window.show();
        window.showList(Workspace::History);
        auto *tree = window.findChild<LogPanel *>()->findChild<RepoTree *>();
        QTRY_COMPARE(tree->model()->rowCount(), 80);
        tree->verticalScrollBar()->setValue(tree->verticalScrollBar()->maximum() / 2 + 3);
        const QString top = tree->indexAt(QPoint(0, 0)).data().toString();
        const int offset = tree->visualRect(tree->indexAt(QPoint(0, 0))).top();
        repo.git({"commit", "-q", "--allow-empty", "-m", "New"});
        QTRY_COMPARE(tree->model()->rowCount(), 81);
        QCOMPARE(tree->indexAt(QPoint(0, 0)).data().toString(), top);
        QCOMPARE(tree->visualRect(tree->indexAt(QPoint(0, 0))).top(), offset);
        tree->verticalScrollBar()->setValue(0);
        repo.git({"commit", "-q", "--allow-empty", "-m", "Newer"});
        QTRY_COMPARE(tree->model()->rowCount(), 82);
        QCOMPARE(tree->indexAt(QPoint(0, 0)).data().toString(), u"Newer"_s); // At the top the new ones are seen
    }
};

QTEST_MAIN(TestLog)
#include "test_log.moc"
