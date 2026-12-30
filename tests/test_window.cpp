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

#include "diffview.h"
#include "config.h"
#include "mainwindow.h"
#include "placelabel.h"
#include "temprepo.h"
#include "theme.h"
#include "workspace.h"
#include <QAbstractButton>
#include <QAbstractItemModelTester>
#include <QDialog>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTabBar>
#include <QScrollBar>
#include <QTextBlock>
#include <QTreeView>

using namespace Qt::StringLiterals;

class TestWindow : public QObject
{
    Q_OBJECT

private:
    static Diff makeDiff(const QStringList &texts)
    {
        Diff diff;
        for (int i = 0; i < texts.size(); i++) {
            DiffLine line;
            line.text = texts[i];
            line.newNumber = i + 1;
            diff.lines.append(line);
        }
        return diff;
    }
    static QString shown(Workspace &window)
    {
        return window.findChild<DiffView *>()->toPlainText();
    }
    static QString selected(Workspace &window)
    {
        const QModelIndexList list = window.findChild<QTreeView *>()->selectionModel()->selectedIndexes();
        return list.isEmpty() ? QString() : list.first().data().toString();
    }

private slots:
    // Every kind of change of the text has to give the same as when all of it is set
    void updateDiff()
    {
        const QList<QStringList> versions = {
            {u"a"_s, u"b"_s, u"c"_s, u"d"_s}, {u"a"_s, u"b"_s, u"x"_s, u"c"_s, u"d"_s}, {u"b"_s, u"x"_s, u"c"_s, u"d"_s},
            {u"b"_s, u"x"_s}, {u"b"_s}, {u"b"_s, u"b"_s}, {u""_s, u"b"_s}, {u""_s}, {u""_s, u""_s, u"q"_s}, {u"q"_s},
            {u"r"_s, u"s"_s}, {}, {u"a"_s, u"b"_s, u"c"_s, u"d"_s}, {u"a"_s, u"d"_s}, {u"a"_s, u"e"_s, u"f"_s, u"d"_s}};
        for (const QStringList &from : versions) {
            for (const QStringList &to : versions) {
                DiffView view;
                view.setDiff(makeDiff(from));
                int line = view.updateDiff(makeDiff(to));
                QCOMPARE(view.toPlainText(), to.join(u'\n'));
                QCOMPARE(view.lines().size(), to.size());
                if (!to.isEmpty()) {
                    QCOMPARE(view.blockCount(), int(to.size()));
                    QCOMPARE(line < 0, from == to);
                }
            }
        }
    }

    // The lines that the user sees stay when there are more lines before them
    void keepsPlace()
    {
        DiffView view;
        view.resize(400, 200);
        view.show();
        QStringList texts;
        for (int i = 0; i < 1000; i++) {
            texts.append(u"line %1"_s.arg(i));
        }
        view.setDiff(makeDiff(texts));
        view.verticalScrollBar()->setValue(500);
        texts.insert(10, u"new"_s);
        texts.insert(10, u"new"_s);
        view.updateDiff(makeDiff(texts));
        QCOMPARE(view.verticalScrollBar()->value(), 502);
        texts.insert(900, u"new"_s);
        view.updateDiff(makeDiff(texts));
        QCOMPARE(view.verticalScrollBar()->value(), 502);
        view.grab();
    }

    void longDiff()
    {
        QStringList texts;
        for (int i = 0; i < 50000; i++) {
            texts.append(u"    a line of code that is about as long as they are, number %1"_s.arg(i));
        }
        DiffView view;
        view.resize(800, 600);
        view.show();
        QElapsedTimer timer;
        timer.start();
        view.setDiff(makeDiff(texts));
        view.grab();
        const qint64 set = timer.restart();
        texts.insert(25000, u"new"_s);
        view.updateDiff(makeDiff(texts));
        view.grab();
        qInfo("50000 lines: %lld ms, update %lld ms", set, timer.elapsed());
        QVERIFY(set < 2000 && timer.elapsed() < 1000);
    }

    void follow()
    {
        TempRepo a(u"first"_s), b(u"second"_s);
        for (const TempRepo *repo : {&a, &b}) {
            for (int i = 0; i < 40; i++) {
                repo->write(u"file%1.txt"_s.arg(i), numbered(1, 400));
            }
            repo->commit();
        }
        QTemporaryDir dir;
        Workspace window(dir.filePath(u"settings.ini"_s));
        QAbstractItemModelTester tester(window.findChild<QTreeView *>()->model());
        window.show();
        Repo *first = window.addRepo(a.path);
        Repo *second = window.addRepo(b.path);
        QTRY_VERIFY(first->watchedFolders() > 1 && second->watchedFolders() > 1);
        QTest::qWait(500);
        auto *view = window.findChild<DiffView *>();
        auto *tree = window.findChild<QTreeView *>();
        QVERIFY(window.follow());

        // It goes to what is written
        a.write(u"file1.txt"_s, "one\n");
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"one"_s), 2000);
        QCOMPARE(selected(window), u"file1.txt"_s);
        b.write(u"file2.txt"_s, "two\n");
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"two"_s), 3000);
        QCOMPARE(selected(window), u"file2.txt"_s);
        QVERIFY(window.follow());

        // Scrolling turns it off, and then the view stays, also when the same file changes
        QWheelEvent wheel(QPointF(50, 50), view->viewport()->mapToGlobal(QPointF(50, 50)), QPoint(), QPoint(0, -240),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(view->viewport(), &wheel);
        QVERIFY(!window.follow());
        const int top = view->verticalScrollBar()->value();
        QVERIFY(top > 0);
        a.write(u"file3.txt"_s, "three\n");
        b.write(u"file2.txt"_s, "two\ntwo\n");
        QTRY_COMPARE_WITH_TIMEOUT(second->file(u"file2.txt"_s)->added, 2, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(first->file(u"file3.txt"_s), 2000);
        QTest::qWait(1700);
        QCOMPARE(selected(window), u"file2.txt"_s);
        QCOMPARE(view->verticalScrollBar()->value(), top);

        // The selected file has no changes any more, which must not select another one
        b.git({"checkout", "file2.txt"});
        QTRY_VERIFY_WITH_TIMEOUT(!second->file(u"file2.txt"_s), 2000);
        QTRY_COMPARE(shown(window), QString());
        QCOMPARE(selected(window), QString());
        b.write(u"file2.txt"_s, "again\n");
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"again"_s), 2000);
        QCOMPARE(selected(window), u"file2.txt"_s);

        // The same with a selection
        window.setFollow(true);
        QVERIFY(window.follow());
        const QModelIndex index = window.model()->find(first, u"file1.txt"_s);
        tree->scrollTo(index);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(index).center());
        QVERIFY(!window.follow());
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"one"_s), 2000);

        // All changes, where it goes to the right place
        window.showChanges(first, QString());
        window.setFollow(true);
        for (int i = 10; i < 30; i++) {
            a.write(u"file%1.txt"_s.arg(i), "other\n");
        }
        QTRY_COMPARE_WITH_TIMEOUT(first->state().fileCount, 22, 2000);
        QTest::qWait(1700);
        a.write(u"file25.txt"_s, "here\n");
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"here"_s), 2000);
        QVERIFY(selected(window) == u"first"_s);
        QVERIFY(view->verticalScrollBar()->value() > 1000);
        QCOMPARE(view->findFile(u"file1.txt"_s), 0);
        window.grab();
    }

    void tabsAndHistory()
    {
        TempRepo a(u"first"_s);
        a.write(u"src/a.cpp"_s, numbered(1, 300));
        a.write(u"src/same.cpp"_s, "int same;\n");
        a.commit("Start");
        a.git({"worktree", "add", "-q", "-b", "work", "../second"});
        const QString second = QDir::cleanPath(a.path + u"/../second"_s);
        a.write(u"src/a.cpp"_s, numbered(1, 100) + "new\n" + numbered(101, 300));
        QTemporaryDir dir;
        Workspace window(dir.filePath(u"settings.ini"_s));
        window.show();
        Repo *one = window.addRepo(a.path);
        Repo *two = window.addRepo(second);
        QVERIFY(one->color() != two->color());
        QTRY_VERIFY(one->file(u"src/a.cpp"_s) && !two->state().branch.isEmpty());
        window.setFollow(false);
        Viewer *viewer = window.viewer();
        auto *tabs = window.viewer()->findChild<QTabBar *>();
        QTRY_VERIFY(shown(window).contains(u"new"_s));

        // A file without changes, at a line and with a note
        viewer->open({one, u"src/a.cpp"_s}, Viewer::Keep);
        Location location{two, u"src/a.cpp"_s, true};
        location.firstLine = 200;
        location.lastLine = 202;
        location.note = u"<b>Here</b> it is"_s;
        viewer->open(location);
        QTRY_VERIFY(shown(window).contains(u"<b>Here</b> it is\nline 200"_s));
        DiffView *view = viewer->view();
        QVERIFY(view->visibleNumbers().first > 150 && view->visibleNumbers().first <= 200);
        QVERIFY(view->lines()[200].marked && view->lines()[202].marked && !view->lines()[203].marked);

        // The same name from two worktrees
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(tabs->tabText(0), u"a.cpp · first"_s);
        QCOMPARE(tabs->tabText(1), u"a.cpp · second"_s);
        const PlaceLabel::Place &place = window.findChild<PlaceLabel *>()->place();
        QCOMPARE(place.repo, u"second"_s);
        QCOMPARE(place.file, u"src/a.cpp"_s);
        QCOMPARE(place.folder, two->path());
        QCOMPARE(place.rest, u"worktree of first"_s);
        QCOMPARE(place.path, two->path() + u"/src/a.cpp"_s);

        // The tab that is not kept is used again, and back goes to the place in the file
        const int top = view->verticalScrollBar()->value();
        viewer->open({two, u"src/same.cpp"_s, true});
        QTRY_COMPARE(shown(window), u"int same;"_s);
        QCOMPARE(tabs->count(), 2);
        viewer->goBack();
        QTRY_VERIFY(shown(window).contains(u"line 200"_s));
        QTRY_COMPARE(view->verticalScrollBar()->value(), top);
        viewer->goBack();
        QTRY_VERIFY(shown(window).startsWith(u"@@"_s));
        QCOMPARE(tabs->currentIndex(), 0);
        viewer->goForward();
        viewer->goForward();
        QTRY_COMPARE(shown(window), u"int same;"_s);
        QVERIFY(!viewer->canGoForward());

        // The whole file shows which lines changed, and stays there when it changes
        viewer->open({one, u"src/a.cpp"_s, true});
        QTRY_COMPARE(view->lines().size(), 301);
        QVERIFY(view->lines()[100].changed && !view->lines()[101].changed);
        a.write(u"src/a.cpp"_s, numbered(1, 100) + "new\nnewer\n" + numbered(101, 300));
        QTRY_COMPARE_WITH_TIMEOUT(view->lines().size(), 302, 2000);

        // A commit
        a.commit("Another");
        Location commit{one};
        commit.commit = u"HEAD"_s;
        viewer->open(commit);
        QTRY_VERIFY(shown(window).contains(u"  Another\nTest, "_s));
        QVERIFY(shown(window).contains(u"\nsrc/a.cpp\n@@"_s));
        QCOMPARE(tabs->tabText(tabs->currentIndex()), u"first @ HEAD"_s);
        window.grab();

        // The search
        for (QAction *action : window.actions()) {
            if (action->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_P)) {
                action->trigger();
            }
        }
        auto *search = window.findChild<QDialog *>();
        QVERIFY(search);
        auto *text = search->findChild<QLineEdit *>();
        auto *list = search->findChild<QListWidget *>();
        QTest::keyClicks(text, u"same second"_s);
        QTRY_COMPARE(list->count(), 1);
        QTest::keyClick(text, Qt::Key_Return);
        QTRY_COMPARE(shown(window), u"int same;"_s);
        QCOMPARE(viewer->current().repo.data(), two);

        viewer->closeTab();
        QCOMPARE(tabs->count(), 1);
        viewer->closeTab();
        QCOMPARE(tabs->count(), 0);
        QCOMPARE(shown(window), QString());
        viewer->goBack();
        QTRY_VERIFY(!shown(window).isEmpty());
    }

    void tooltips()
    {
        QTemporaryDir dir;
        Workspace window(dir.filePath(u"settings.ini"_s));
        const QList<QAbstractButton *> buttons = window.findChildren<QAbstractButton *>();
        QVERIFY(buttons.size() > 10);
        for (const QAbstractButton *button : buttons) {
            if (!button->objectName().startsWith(u"qt_"_s) && !qobject_cast<QTabBar *>(button->parent())
                && !qobject_cast<QLineEdit *>(button->parent())) {
                QVERIFY2(!button->toolTip().isEmpty(), qPrintable(button->text() + u' ' + QString::fromLatin1(button->metaObject()->className())));
            }
        }
    }

    void dropAndChoose()
    {
        TempRepo temp;
        temp.write(u"src/a.txt"_s, "a\n");
        temp.commit();
        temp.git({"branch", "other"});
        temp.git({"worktree", "add", "-q", "-b", "work", "../tree"});
        TempHome home;
        MainWindow main;
        main.show();

        // A folder inside a repository adds the repository and offers its other worktree
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(temp.path + u"/src"_s)});
#if QT_VERSION < QT_VERSION_CHECK(6, 12, 0)
        const QPoint pos(10, 10);
#else
        const QPointF pos(10, 10);
#endif
        QDragEnterEvent enter(pos, Qt::CopyAction | Qt::LinkAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&main, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(10, 10), Qt::CopyAction | Qt::LinkAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&main, &drop);
        QVERIFY(main.current()); // From Home it is in a new tab
        Workspace &window = *main.current();
        QTRY_VERIFY(window.findChild<QDialog *>());
        QCOMPARE(window.model()->repos().size(), 1);
        QCOMPARE(window.model()->repos()[0]->path(), temp.path);
        auto *dialog = window.findChild<QDialog *>();
        auto *list = dialog->findChild<QListWidget *>();
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), u"tree  (work)"_s);
        list->item(0)->setCheckState(Qt::Checked);
        dialog->accept();
        QCOMPARE(window.model()->repos().size(), 2);
        Repo *tree = window.model()->repos()[1];
        QTRY_COMPARE(tree->state().base, u"main"_s);

        window.showChanges(tree, QString());
        for (QPushButton *button : window.findChildren<QPushButton *>()) {
            if (button->text() == u"work since main"_s) {
                button->click();
            }
        }
        QTRY_VERIFY(window.findChild<QMenu *>(u"bases"_s));
        QStringList names;
        for (QAction *action : window.findChild<QMenu *>(u"bases"_s)->actions()) {
            names.append(action->text());
            if (action->text().startsWith(u"other\t"_s)) {
                action->trigger();
            }
        }
        QCOMPARE(names.filter(QRegularExpression(u"."_s)).size(), 6); // The last commit, automatically, main, other, Other… and both ways
        QTRY_COMPARE(tree->state().base, u"other"_s);
        QCOMPARE(tree->comparedWith(), u"since other"_s);
    }

    // It is beside the text of the line where the selection ends, also after zooming, scrolling and resizing
    void commentButton()
    {
        DiffView view;
        view.resize(1200, 400);
        view.show();
        QStringList lines;
        for (int i = 0; i < 100; i++) {
            lines.append(u"line %1"_s.arg(i));
        }
        view.setDiff(makeDiff(lines));
        QPushButton *button = nullptr;
        for (QPushButton *one : view.findChildren<QPushButton *>()) {
            button = one->text() == u"Comment"_s ? one : button;
        }
        QVERIFY(button);
        auto isBeside = [&](int number) {
            QTextCursor end(view.document()->findBlockByNumber(number));
            end.movePosition(QTextCursor::EndOfBlock);
            const QRect text = view.cursorRect(end);
            const int gap = button->x() - text.right();
            return button->isVisible() && gap > 0 && gap < 3 * text.height() && button->size() == button->sizeHint()
                   && qAbs(button->geometry().center().y() - text.center().y()) <= 2;
        };
        auto select = [&](int from, int to) {
            QTextCursor cursor(view.document()->findBlockByNumber(from));
            cursor.setPosition(view.document()->findBlockByNumber(to).position(), QTextCursor::KeepAnchor);
            view.setTextCursor(cursor);
        };
        select(3, 6); // Whole lines, so the last one is 5
        QVERIFY(isBeside(5));
        for (const double zoom : {1.1, 1.5, 0.8, 1.0}) {
            applyZoom(zoom);
            QTRY_VERIFY(isBeside(5));
        }
        view.resize(700, 300);
        QVERIFY(isBeside(5));
        view.verticalScrollBar()->setValue(2);
        QVERIFY(isBeside(5));
        view.verticalScrollBar()->setValue(50);
        QVERIFY(!button->isVisible());
        view.verticalScrollBar()->setValue(0);
        QVERIFY(isBeside(5));
        select(8, 6); // Upwards
        QVERIFY(isBeside(6));
        view.hideCommentButton();
        view.verticalScrollBar()->setValue(1);
        QVERIFY(!button->isVisible());
    }

    // Files that were changed long ago are below a line that opens, and the order can be chosen
    void olderFiles()
    {
        TempRepo temp;
        for (const QString &name : {u"a.txt"_s, u"z.txt"_s, u"lib/C.txt"_s}) {
            temp.write(name, "1\n");
        }
        temp.commit();
        // Nobody knows when they were removed, so it was long ago. The times of files that exist can not be made older.
        QVERIFY(QFile::remove(temp.path + u"/z.txt"_s) && QFile::remove(temp.path + u"/lib/C.txt"_s));
        temp.write(u"a.txt"_s, "2\n");
        QTest::qWait(20);
        temp.write(u"src/b.txt"_s, "1\n");
        TempHome home;
        MainWindow main;
        main.show();
        main.openFolders({temp.path}, false);
        QTRY_COMPARE(main.current()->model()->repos().size(), 1);
        Workspace &window = *main.current();
        const RepoModel *model = window.model();
        const QAbstractItemModelTester tester(const_cast<RepoModel *>(model));
        auto shown = [&]() {
            QStringList names;
            for (int i = 0; i < model->rowCount(model->index(0, 0)); i++) {
                names.append(model->index(i, 0, model->index(0, 0)).data().toString());
            }
            return names.join(u' ');
        };
        auto choose = [&](const QString &text) {
            for (QPushButton *button : window.findChildren<QPushButton *>()) {
                if (button->text() == u"View…"_s) {
                    button->click();
                }
            }
            auto *menu = window.findChild<QMenu *>(u"view"_s);
            for (QAction *action : menu->actions()) {
                if (action->text() == text) {
                    action->trigger();
                }
            }
            delete menu;
        };
        QTRY_COMPARE(shown(), u"src/b.txt a.txt 2 older files"_s);
        auto *tree = window.findChild<QTreeView *>();
        auto click = [&](int row) {
            const QRect rect = tree->visualRect(model->index(row, 0, model->index(0, 0)));
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
        };
        window.setFollow(true);
        click(2);
        QCOMPARE(shown(), u"src/b.txt a.txt 2 older files lib/C.txt z.txt"_s);
        QVERIFY(window.follow()); // Nothing else is shown for it

        // Dragging and the arrow keys go over the line, which is no file
        auto current = [&]() { return window.viewer()->current().path; };
        auto place = [&](int row) { return tree->visualRect(model->index(row, 0, model->index(0, 0))).center(); };
        QTest::mousePress(tree->viewport(), Qt::LeftButton, Qt::NoModifier, place(0));
        for (const int row : {1, 2, 3, 4, 3, 2, 1, 2}) {
            QTest::mouseMove(tree->viewport(), place(row));
            QVERIFY(row == 2 || current() == model->index(row, 0, model->index(0, 0)).data().toString());
            QCOMPARE(tree->selectionModel()->selectedIndexes().size(), 1); // What is shown stays marked
        }
        QTest::mouseRelease(tree->viewport(), Qt::LeftButton, Qt::NoModifier, place(2));
        click(1);
        QTest::keyClick(tree, Qt::Key_Down);
        QCOMPARE(current(), u"lib/C.txt"_s);
        QTest::keyClick(tree, Qt::Key_Up);
        QCOMPARE(current(), u"a.txt"_s);

        choose(u"File Name"_s);
        QCOMPARE(shown(), u"a.txt src/b.txt 2 older files lib/C.txt z.txt"_s);
        QVERIFY(model->index(2, 0, model->index(0, 0)).data(Qt::ToolTipRole).toString().contains(u"more than 1 day ago"_s));
        click(2);
        QCOMPARE(shown(), u"a.txt src/b.txt 2 older files"_s);
        choose(u"Never"_s);
        QCOMPARE(shown(), u"a.txt src/b.txt lib/C.txt z.txt"_s);
        choose(u"After 1 day"_s);

        // It moves up when it is written
        temp.write(u"z.txt"_s, "2\n");
        QTRY_COMPARE(shown(), u"a.txt src/b.txt z.txt 1 older file"_s);
        choose(u"Also Those That Git Does Not Track"_s);
        QTRY_COMPARE(shown(), u"a.txt z.txt 1 older file"_s);

        // A new tab starts like this one
        TempRepo other;
        main.openFolders({other.path}, false);
        QVERIFY(main.current() != &window);
        QVERIFY(main.current()->model()->order().byName);
        QTRY_COMPARE(main.current()->model()->repos().size(), 1);
        QVERIFY(!main.current()->model()->repos()[0]->compare().untracked);
    }

    // The window with its tabs, also when it is not closed as it should
    void remembers()
    {
        TempRepo a(u"first"_s), b(u"second"_s), c(u"third"_s);
        a.write(u"a.txt"_s, "a\n");
        TempHome home;
        {
            MainWindow window;
            window.show();
            auto *tabs = window.findChild<QTabBar *>(u"workspaces"_s);
            QCOMPARE(tabs->count(), 1); // Home
            QVERIFY(!window.current());
            window.open({a.path, b.path});
            Workspace *both = window.current();
            QVERIFY(both);
            QTRY_COMPARE(both->model()->repos().size(), 2);
            both->model()->repos()[1]->setCompare({true, u"some/branch"_s, true});
            both->model()->repos()[0]->setCompare({false});
            both->setFollow(false);
            window.open({c.path});
            QVERIFY(window.current() != both);
            QTRY_COMPARE(window.current()->model()->repos().size(), 1);
            window.open({a.path, b.path}); // It is there already
            QCOMPARE(window.current(), both);
            QCOMPARE(tabs->count(), 3);
            QCOMPARE(tabs->tabText(1), u"first, second"_s);
            QCOMPARE(window.workspaceFor(QString(), c.path + u"/sub"_s), window.workspaces()[1]);
            QCOMPARE(window.workspaceFor(QString(), u"/"_s), both);
            QCOMPARE(window.workspaceFor(tabIdFor(both->file()), c.path), both);
            QVERIFY(!window.workspaceFor(u"nothere"_s, c.path));
            window.resize(760, 500);
            QTest::qWait(1300);
        }
        {
            MainWindow window;
            window.show();
            QCOMPARE(window.size(), QSize(760, 500));
            QCOMPARE(window.workspaces().size(), 2);
            Workspace *both = window.current();
            QCOMPARE(both, window.workspaces()[0]);
            QCOMPARE(both->model()->repos().size(), 2);
            QCOMPARE(both->model()->repos()[0]->path(), a.path);
            QCOMPARE(both->model()->repos()[0]->compare().wholeBranch, false);
            QCOMPARE(both->model()->repos()[1]->compare().base, u"some/branch"_s);
            QVERIFY(both->model()->repos()[1]->compare().direct);
            QVERIFY(!both->follow());

            // Closed and opened again it is as it was
            window.closeTab(1);
            QCOMPARE(window.workspaces().size(), 1);
            window.open({a.path, b.path});
            QCOMPARE(window.current()->model()->repos().size(), 2);
            QVERIFY(!window.current()->follow());
            window.closeTab(2);
            window.closeTab(1);
            QVERIFY(!window.current());
            QVERIFY(window.findChild<QListWidget *>(u"sets"_s)->isVisible());
            QTRY_COMPARE(window.findChild<QListWidget *>(u"sets"_s)->count(), 2); // To open them again
        }
        MainWindow window;
        QVERIFY(window.workspaces().isEmpty());
    }

    // Also without closing it, as the program can end in other ways
    void goesOn()
    {
        TempRepo a(u"first"_s);
        a.write(u"long.txt"_s, numbered(1, 400));
        a.commit("Long");
        a.write(u"long.txt"_s, numbered(1, 400) + "new\n");
        a.write(u"b.txt"_s, "b\n");
        QTemporaryDir dir;
        const QString settings = dir.filePath(u"settings.ini"_s);
        const QString copy = dir.filePath(u"copy.ini"_s);
        int top = 0;
        {
            Workspace window(settings);
            window.show();
            Repo *repo = window.addRepo(a.path);
            QTRY_VERIFY(repo->hasState());
            window.setFollow(false);
            Viewer *viewer = window.viewer();
            viewer->open({repo}, Viewer::Keep);
            viewer->open({repo, u"b.txt"_s});
            Location place{repo, u"long.txt"_s, true};
            place.firstLine = place.lastLine = 200;
            place.note = u"Here; it, \"is\""_s;
            window.showPlaces(u"Claude"_s, {place, {repo, u"b.txt"_s}});
            QTRY_VERIFY(viewer->view()->toPlainText().contains(u"line 300"_s));
            viewer->view()->verticalScrollBar()->setValue(150);
            top = viewer->view()->verticalScrollBar()->value();
            QVERIFY(top > 0);
            QTest::qWait(1300);
            QVERIFY(QFile::copy(settings, copy));
        }
        Workspace window(copy);
        window.show();
        Viewer *viewer = window.viewer();
        QCOMPARE(viewer->openTabs().size(), 2);
        QCOMPARE(viewer->keptTabs().size(), 1);
        QCOMPARE(viewer->current().path, u"long.txt"_s);
        QCOMPARE(viewer->current().note, u"Here; it, \"is\""_s);
        QTRY_VERIFY(viewer->view()->toPlainText().contains(u"line 300"_s));
        QCOMPARE(viewer->view()->verticalScrollBar()->value(), top);
        QVERIFY(viewer->canGoBack());
        viewer->goBack();
        QCOMPARE(viewer->current().path, u"b.txt"_s);
        viewer->goBack();
        QCOMPARE(viewer->current().path, QString());
        QCOMPARE(window.findChild<QListWidget *>(u"places"_s)->count(), 2);
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
