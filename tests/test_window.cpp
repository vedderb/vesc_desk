#include "diffview.h"
#include "mainwindow.h"
#include "temprepo.h"
#include <QAbstractItemModelTester>
#include <QDialog>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QRegularExpression>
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
    static QString shown(MainWindow &window)
    {
        return window.findChild<DiffView *>()->toPlainText();
    }
    static QString selected(MainWindow &window)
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
        MainWindow window(dir.filePath(u"settings.ini"_s));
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

    void dropAndChoose()
    {
        TempRepo temp;
        temp.write(u"src/a.txt"_s, "a\n");
        temp.commit();
        temp.git({"branch", "other"});
        temp.git({"worktree", "add", "-q", "-b", "work", "../tree"});
        QTemporaryDir dir;
        MainWindow window(dir.filePath(u"settings.ini"_s));
        window.show();

        // A folder inside a repository adds the repository and offers its other worktree
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(temp.path + u"/src"_s)});
#if QT_VERSION < QT_VERSION_CHECK(6, 12, 0)
        const QPoint pos(10, 10);
#else
        const QPointF pos(10, 10);
#endif
        QDragEnterEvent enter(pos, Qt::CopyAction | Qt::LinkAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(10, 10), Qt::CopyAction | Qt::LinkAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &drop);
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
            if (button->text() == u"Since main"_s) {
                button->click();
            }
        }
        QTRY_VERIFY(window.findChild<QMenu *>());
        QStringList names;
        for (QAction *action : window.findChild<QMenu *>()->actions()) {
            names.append(action->text());
            if (action->text() == u"other"_s) {
                action->trigger();
            }
        }
        QCOMPARE(names.filter(QRegularExpression(u"."_s)).size(), 4); // Automatically, main, other and Other…
        QTRY_COMPARE(tree->state().base, u"other"_s);
    }

    void remembers()
    {
        TempRepo a(u"first"_s), b(u"second"_s);
        a.write(u"a.txt"_s, "a\n");
        QTemporaryDir dir;
        const QString settings = dir.filePath(u"settings.ini"_s);
        {
            MainWindow window(settings);
            window.show();
            window.addFolders({a.path, b.path}, false);
            QTRY_COMPARE(window.model()->repos().size(), 2);
            window.model()->repos()[1]->setCompare(true, u"some/branch"_s);
            window.model()->repos()[0]->setCompare(false, QString());
            window.setFollow(false);
            window.resize(700, 500);
            window.close();
        }
        MainWindow window(settings);
        window.show();
        QCOMPARE(window.size(), QSize(700, 500));
        QCOMPARE(window.model()->repos().size(), 2);
        QCOMPARE(window.model()->repos()[0]->path(), a.path);
        QCOMPARE(window.model()->repos()[0]->wholeBranch(), false);
        QCOMPARE(window.model()->repos()[1]->wantedBase(), u"some/branch"_s);
        QVERIFY(!window.follow());
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
