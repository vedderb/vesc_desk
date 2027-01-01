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

#include "askdialog.h"
#include "markdownedit.h"
#include "pagetab.h"
#include "reposet.h"
#include "reviewpanel.h"
#include "startpage.h"
#include "tabbar.h"
#include "mainmenu.h"
#include "diffpanes.h"
#include "commitdialog.h"
#include "comments.h"
#include "config.h"
#include "fileprogram.h"
#include "filespanel.h"
#include "offerdialog.h"
#include "repomodel.h"
#include "mainwindow.h"
#include "messagebutton.h"
#include "pageview.h"
#include "pdfpages.h"
#include "pictureview.h"
#include "placelabel.h"
#include "temprepo.h"
#include "testpdf.h"
#include "toolsdialog.h"
#include "tooltips.h"
#include "sidesplitter.h"
#include "theme.h"
#ifdef HAS_TERMINAL
#include "terminal.h"
#include "terminalpanel.h"
#endif
#include "workspace.h"
#include <QStackedWidget>
#include <QCheckBox>
#include <QClipboard>
#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <QAbstractButton>
#include <QAbstractItemModelTester>
#include <QDesktopServices>
#include <QDialog>
#include <QHelpEvent>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QLayout>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTabBar>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSlider>
#include <QTextBlock>
#include <QToolTip>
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

    QList<QUrl> mOpened;

private slots:
    void initTestCase()
    {
        applyTheme(false);
    }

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
        QTRY_VERIFY(first->hasState() && second->hasState() && (!isWatched || (first->watchedFolders() > 1 && second->watchedFolders() > 1)));
        QTest::qWait(500);
        auto *view = window.findChild<DiffView *>();
        auto *tree = window.findChild<QTreeView *>();
        QVERIFY(window.follow());

        // It goes to what is written
        a.write(u"file1.txt"_s, "one\n");
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"one"_s), soonMs);
        QCOMPARE(selected(window), u"file1.txt"_s);
        b.write(u"file2.txt"_s, "two\n");
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"two"_s), soonMs);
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
        QTRY_COMPARE_WITH_TIMEOUT(second->file(u"file2.txt"_s)->added, 2, soonMs);
        QTRY_VERIFY_WITH_TIMEOUT(first->file(u"file3.txt"_s), soonMs);
        QTest::qWait(1700);
        QCOMPARE(selected(window), u"file2.txt"_s);
        QCOMPARE(view->verticalScrollBar()->value(), top);

        // The selected file has no changes any more, which must not select another one
        b.git({"checkout", "file2.txt"});
        QTRY_VERIFY_WITH_TIMEOUT(!second->file(u"file2.txt"_s), soonMs);
        QTRY_COMPARE(shown(window), QString());
        QCOMPARE(selected(window), QString());
        b.write(u"file2.txt"_s, "again\n");
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"again"_s), soonMs);
        QCOMPARE(selected(window), u"file2.txt"_s);

        // The same with a selection
        window.setFollow(true);
        QVERIFY(window.follow());
        const QModelIndex index = window.model()->find(first, u"file1.txt"_s);
        tree->scrollTo(index);
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(index).center());
        QVERIFY(!window.follow());
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"one"_s), soonMs);

        // All changes, where it goes to the right place
        window.showChanges(first, QString());
        window.setFollow(true);
        for (int i = 10; i < 30; i++) {
            a.write(u"file%1.txt"_s.arg(i), "other\n");
        }
        QTRY_COMPARE_WITH_TIMEOUT(first->state().fileCount, 22, soonMs);
        QTest::qWait(1700);
        a.write(u"file25.txt"_s, "here\n");
        QTRY_VERIFY_WITH_TIMEOUT(shown(window).contains(u"here"_s), soonMs);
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
        QCOMPARE(place.rest, u"worktree of first · branch work · since main"_s);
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
        QTRY_COMPARE_WITH_TIMEOUT(view->lines().size(), 302, soonMs);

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

    // What README.md says about the files of other versions
    void otherVersions()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        const QString file = home.dir.path() + u"/tab.vesc_desk"_s;
        {
            QSettings state(file, QSettings::IniFormat);
            state.beginWriteArray(u"repositories"_s, 1);
            state.setArrayIndex(0);
            state.setValue("path"_L1, repo.path);
            state.setValue("fromLater"_L1, 1);
            state.endArray();
            state.setValue("fromLater"_L1, u"as it is"_s);
            state.setValue("sides"_L1, 99);
        }
        {
            Workspace window(file);
            window.show();
            QCOMPARE(window.model()->repos().size(), 1);
            QCOMPARE(window.viewer()->sidesOf(false), Sides::Aligned); // The last one that there is
            QVERIFY(window.follow() && !window.agents()->allowed());
            window.saveAll();
        }
        const QSettings state(file, QSettings::IniFormat);
        QCOMPARE(state.value("fromLater"_L1).toString(), u"as it is"_s);
        QCOMPARE(state.value("sides"_L1).toInt(), int(Sides::Aligned));
        QCOMPARE(state.value("repositories/1/path"_L1).toString(), repo.path);
        QVERIFY(!state.contains("repositories/1/fromLater"_L1));
    }

    // A long one gets several lines of about the same length
    void linesOfTooltips()
    {
        QCOMPARE(inLines(u"Short"_s), u"Short"_s);
        QCOMPARE(inLines(u"First\nSecond"_s), u"First\nSecond"_s);
        const QString path = u"/folder/"_s.repeated(20);
        QCOMPARE(inLines(path), path);
        const QString text = u"Finds files, text and commits in all repositories of this tab. Letters can be left out."_s;
        QCOMPARE(inLines(text), u"Finds files, text and commits in all repositories\nof this tab. Letters can be left out."_s);

        QPushButton button(u"Search"_s);
        button.setToolTip(text);
        button.show();
        QHelpEvent help(QEvent::ToolTip, QPoint(3, 3), button.mapToGlobal(QPoint(3, 3)));
        QApplication::sendEvent(&button, &help);
        QCOMPARE(QToolTip::text(), inLines(text));
        QToolTip::hideText();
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

        // What it is compared with, which is in the menu of the list
        window.showChanges(tree, QString());
        for (QPushButton *button : window.findChildren<QPushButton *>()) {
            if (button->accessibleName() == u"View"_s) {
                button->click();
            }
        }
        QTRY_VERIFY(window.findChild<QMenu *>(u"view"_s));
        auto *menu = window.findChild<QMenu *>(u"view"_s);
        const auto find = [](const QMenu *in, const QString &text) {
            const QList<QAction *> actions = in->actions();
            const auto found = std::find_if(actions.cbegin(), actions.cend(), [&](const QAction *action) { return action->text().section(u'\t', 0, 0) == text; });
            return found == actions.cend() ? nullptr : *found;
        };
        const auto click = [](QMenu *in, QAction *action) {
            QTest::mouseClick(in, Qt::LeftButton, Qt::NoModifier, in->actionGeometry(action).center());
        };
        QMenu *others = find(menu, u"Another Branch"_s)->menu();
        QVERIFY(find(others, u"main"_s) && find(others, u"other"_s) && find(others, u"Other…"_s) && !find(others, u"work"_s));
        QVERIFY(find(menu, u"The Branch That It Came From"_s)->isChecked());
        menu->setActiveAction(others->menuAction());
        QTest::keyClick(menu, Qt::Key_Right);
        QTRY_VERIFY(others->isVisible());
        click(others, find(others, u"other"_s));
        QTRY_COMPARE(tree->state().base, u"other"_s);
        QCOMPARE(tree->comparedWith(), u"since other"_s);

        // The menu is still there, and knows what was chosen in it
        QVERIFY(menu->isVisible() && others->isVisible());
        QVERIFY(find(menu, u"Another Branch: other"_s));
        others->hide();
        click(menu, find(menu, u"Also What Is New in the Other One"_s));
        QVERIFY(tree->compare().direct);
        QCOMPARE(tree->compare().base, u"other"_s);
        click(menu, find(menu, u"Its Last Commit"_s));
        QVERIFY(!tree->compare().wholeBranch);
        QVERIFY(!find(menu, u"Also What Is New in the Other One"_s)->isEnabled());
        QVERIFY(find(menu, u"Another Branch"_s));
        QVERIFY(menu->isVisible());
        menu->close();
    }

    // Those that can be added, by name or by age, and with a filter that forgets nothing
    void offers()
    {
        TempHome home;
        QWidget parent;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        auto *dialog = new OfferDialog(u"Which?"_s, {{u"/x/pump"_s, QString(), now - 1000}, {u"/x/Board"_s, u"rev2"_s, now - 9000000}, {u"/x/app"_s, QString(), 0},
                                                     {u"/x/motor-board"_s, QString(), now - 60000000}}, &parent);
        dialog->show();
        auto *list = dialog->findChild<QListWidget *>();
        const auto shown = [&]() {
            QStringList names;
            for (int i = 0; i < list->count(); i++) {
                if (!list->item(i)->isHidden()) {
                    names.append(list->item(i)->text());
                }
            }
            return names;
        };
        const auto button = [&](const QString &text) {
            const QList<QPushButton *> buttons = dialog->findChildren<QPushButton *>();
            const auto found = std::find_if(buttons.cbegin(), buttons.cend(), [&](const QPushButton *one) { return one->text() == text; });
            return found == buttons.cend() ? nullptr : *found;
        };
        QCOMPARE(shown(), QStringList({u"app"_s, u"Board  (rev2)"_s, u"motor-board"_s, u"pump"_s}));
        QVERIFY(button(u"Add"_s) && !button(u"Add"_s)->isEnabled());

        auto *filter = dialog->findChild<QLineEdit *>();
        QTRY_VERIFY(filter->hasFocus());
        QTest::keyClicks(filter, u"board"_s);
        QCOMPARE(shown(), QStringList({u"Board  (rev2)"_s, u"motor-board"_s}));
        QTest::keyClick(filter, Qt::Key_Down);
        QTest::keyClick(list, Qt::Key_Space);
        QVERIFY(button(u"Add 1"_s) && button(u"Add 1"_s)->isEnabled());
        filter->setText(u"PUMP"_s);
        QCOMPARE(shown(), QStringList{u"pump"_s});
        list->item(3)->setCheckState(Qt::Checked);
        filter->setText(u"rev2 bo"_s);
        QCOMPARE(shown(), QStringList{u"Board  (rev2)"_s});

        button(u"Latest"_s)->click();
        QCOMPARE(shown(), QStringList{u"Board  (rev2)"_s});
        filter->clear();
        QCOMPARE(shown(), QStringList({u"pump"_s, u"Board  (rev2)"_s, u"motor-board"_s, u"app"_s}));
        QSignalSpy chosen(dialog, &OfferDialog::chosen);
        button(u"Add 2"_s)->click();
        QCOMPARE(chosen.size(), 1);
        QCOMPARE(chosen[0][0].toStringList(), QStringList({u"/x/pump"_s, u"/x/Board"_s}));

        OfferDialog again(u"Which?"_s, {{u"/x/a"_s, QString(), 1}, {u"/x/b"_s, QString(), 2}}, &parent);
        QCOMPARE(again.findChild<QListWidget *>()->item(0)->text(), u"b"_s); // As it was the last time
        again.setAttribute(Qt::WA_DeleteOnClose, false);
    }

    void opened(const QUrl &url) { mOpened.append(url); }

    // Files that another program is for have an icon that opens them
    void programs()
    {
#ifdef Q_OS_LINUX
        TempHome home;
        const QString data = home.dir.path() + u"/data"_s;
        qputenv("XDG_DATA_HOME", data.toUtf8());
        const auto write = [&](const QString &name, const QByteArray &bytes) {
            QDir().mkpath(QFileInfo(data + u'/' + name).path());
            QFile file(data + u'/' + name);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(bytes);
        };
        QImage image(32, 32, QImage::Format_RGB32);
        image.fill(Qt::magenta);
        QDir().mkpath(data);
        image.save(data + u"/board.png"_s);
        write(u"mime/packages/board.xml"_s, "<?xml version=\"1.0\"?><mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">"
              "<mime-type type=\"application/x-board\"><sub-class-of type=\"text/plain\"/><glob pattern=\"*.board\"/></mime-type>"
              "<mime-type type=\"application/x-notes\"><sub-class-of type=\"text/plain\"/><glob pattern=\"*.notes\"/></mime-type></mime-info>");
        write(u"applications/board.desktop"_s, "[Desktop Entry]\nName=Board Maker\nIcon=" + data.toUtf8() + "/board.png\nMimeType=application/x-board;\n[Desktop Action x]\nName=No\n");
        write(u"applications/other.desktop"_s, "[Desktop Entry]\nName=Other\nMimeType=application/x-board;\n");
        write(u"applications/editor.desktop"_s, "[Desktop Entry]\nName=Editor\nIcon=" + data.toUtf8() + "/board.png\nMimeType=text/plain;application/x-notes;\n");
        write(u"applications/mimeinfo.cache"_s, "[MIME Cache]\napplication/x-board=gone.desktop;other.desktop;board.desktop;\napplication/x-notes=editor.desktop;\n");
        write(u"applications/mimeapps.list"_s, "[Default Applications]\napplication/x-board=board.desktop;\n");
        QCOMPARE(programFor(u"a/pump.board"_s).name, u"Board Maker"_s);
        QVERIFY(programFor(u"a.notes"_s).name.isEmpty()); // Only text
        for (const QString &name : {u"a.cpp"_s, u"a.md"_s, u"a.png"_s, u"a.txt"_s, u"board"_s, u".board"_s, u"a.unknown"_s, u"a.json"_s, u"a.vbs"_s, u"a.REG"_s, u"a.hta"_s}) {
            QVERIFY2(programFor(name).name.isEmpty(), qPrintable(name));
        }

        TempRepo repo;
        repo.write(u"src/a.txt"_s, "a\n");
        repo.write(u"src/pump.board"_s, "a\n");
        repo.write(u"src/old.board"_s, "a\n");
        repo.commit();
        repo.write(u"src/a.txt"_s, "b\n");
        repo.write(u"src/pump.board"_s, "b\n");
        QFile::remove(repo.path + u"/src/old.board"_s);
        Workspace window(home.dir.path() + u"/one.vesc_desk"_s);
        window.resize(1000, 600);
        window.addRepo(repo.path);
        window.show();
        QTRY_COMPARE(window.model()->rowCount(window.model()->index(0, 0)), 3);
        QDesktopServices::setUrlHandler(u"file"_s, this, "opened");
        const auto check = [&](RepoTree *tree, const QModelIndex &board, const QModelIndex &text) {
            QVERIFY(board.isValid() && text.isValid());
            QVERIFY(tree->iconRect(text).isEmpty());
            const QRect icon = tree->iconRect(board);
            QVERIFY(!icon.isEmpty() && tree->visualRect(board).contains(icon));
            const QImage picture = tree->viewport()->grab().toImage();
            QCOMPARE(picture.pixelColor(icon.center()), QColor(Qt::magenta));
            const QString before = shown(window);
            mOpened.clear();
            QTest::mouseMove(tree->viewport(), icon.center());
            QTRY_VERIFY(tree->isIconUnderMouse(board));
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, icon.center());
            QCOMPARE(mOpened, QList<QUrl>{QUrl::fromLocalFile(repo.path + u"/src/pump.board"_s)});
            QCOMPARE(shown(window), before); // And nothing else happens
            QTest::mousePress(tree->viewport(), Qt::LeftButton, Qt::NoModifier, icon.center());
            QTest::mouseRelease(tree->viewport(), Qt::LeftButton, Qt::NoModifier, tree->visualRect(text).center());
            QCOMPARE(mOpened.size(), 1);
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, icon.center() + QPoint(3 * icon.width(), 0));
            QCOMPARE(mOpened.size(), 1); // The name is as for all other files
            QCOMPARE(window.viewer()->current().path, u"src/pump.board"_s);
        };
        Repo *one = window.model()->repos()[0];
        window.showChanges(one, u"src/a.txt"_s);
        QTRY_VERIFY(shown(window).contains(u'b'));
        auto *changes = window.findChild<RepoTree *>();
        QVERIFY(changes->iconRect(window.model()->find(one, u"src/old.board"_s)).isEmpty()); // It is gone
        check(changes, window.model()->find(one, u"src/pump.board"_s), window.model()->find(one, u"src/a.txt"_s));

        window.showList(Workspace::Files);
        window.showChanges(one, u"src/a.txt"_s);
        auto *files = window.findChild<FilesPanel *>()->findChild<RepoTree *>();
        const auto *model = static_cast<const FilesModel *>(files->model());
        QTRY_VERIFY(model->find(one, u"src/pump.board"_s).isValid());
        files->expandAll();
        check(files, model->find(one, u"src/pump.board"_s), model->find(one, u"src/a.txt"_s));
        QDesktopServices::unsetUrlHandler(u"file"_s);
#endif
    }

    // Only a command closes them
    void openMenus()
    {
        QMenu menu;
        QAction *setting = menu.addAction(u"Setting"_s), *command = menu.addAction(u"Command"_s);
        setting->setCheckable(true);
        const QSignalSpy done(command, &QAction::triggered);
        const auto click = [&](QAction *action) { QTest::mouseClick(&menu, Qt::LeftButton, Qt::NoModifier, menu.actionGeometry(action).center()); };
        menu.popup(QPoint(50, 50));
        for (const bool on : {true, false}) {
            click(setting);
            QCOMPARE(setting->isChecked(), on);
            QVERIFY(menu.isVisible());
        }
        menu.setActiveAction(setting);
        QTest::keyClick(&menu, Qt::Key_Return);
        QVERIFY(setting->isChecked() && menu.isVisible());
        click(command);
        QCOMPARE(done.count(), 1);
        QVERIFY(!menu.isVisible());
    }

    // What is missing has its command, and what was installed meanwhile does not
    void install()
    {
        QStringList run;
        ToolsDialog dialog(nullptr, [&run](const QString &task) { run.append(task); });
        const auto withText = [&dialog](const QString &text) {
            QList<QPushButton *> found;
            for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
                if (button->text() == text && !button->isHidden() && !button->parentWidget()->isHidden()) {
                    found.append(button);
                }
            }
            return found;
        };
        ToolsDialog::State state;
        state.tools = {std::pair(tools::Git, tools::Tool{u"git"_s, u"All"_s, u"/usr/bin/git"_s, u"get git"_s, u"https://a.example"_s}),
                       std::pair(tools::Claude, tools::Tool{u"Claude Code"_s, u"Some"_s, {}, u"get claude"_s, u"https://b.example"_s})};
        dialog.showState(state);
        QCOMPARE(withText(u"Copy"_s).size(), 1);
        withText(u"Copy"_s)[0]->click();
        QCOMPARE(QGuiApplication::clipboard()->text(), u"get claude"_s);
        withText(u"In a Terminal"_s)[0]->click();
        QCOMPARE(run, QStringList{tools::installTask(tools::Claude)});
        state.tools[1].second.file = u"/usr/bin/claude"_s;
        dialog.showState(state);
        QVERIFY(withText(u"In a Terminal"_s).isEmpty());
        withText(u"Log In"_s)[0]->click();
        QCOMPARE(run.last(), tools::loginTask(u"claude"_s));
        state.isLoggedIn = true;
        dialog.showState(state);
        QVERIFY(withText(u"Log In"_s).isEmpty() && withText(u"Copy"_s).isEmpty());
    }

    // The list comes when the dialog is open already, and all of it has to be seen with any size of the text
    void installFits_data()
    {
        QTest::addColumn<double>("zoom");
        for (const double zoom : {0.8, 1.0, 1.3, 1.8}) {
            QTest::addRow("%.1f", zoom) << zoom;
        }
    }
    void installFits()
    {
        QFETCH(double, zoom);
        TempHome home;
        MainWindow window;
        window.show();
        applyZoom(zoom);
        const auto back = qScopeGuard([]() { applyZoom(1); });
        ToolsDialog dialog(&window, [](const QString &) {});
        dialog.show();
        ToolsDialog::State state;
        for (const tools::Id id : tools::used()) {
            tools::Tool tool = tools::tool(id);
            tool.file = id == tools::Codex || id == tools::ClaudeChat ? QString() : u"/usr/bin/a"_s;
            state.tools.append(std::pair(id, tool));
        }
        const auto fits = [&dialog]() {
            QCoreApplication::processEvents();
            const QList<QWidget *> all = dialog.findChildren<QWidget *>();
            for (const QWidget *one : all) {
                const int wanted = one->hasHeightForWidth() ? one->heightForWidth(one->width()) : one->sizeHint().height();
                const bool isPart = one->inherits("QScrollArea") || one->inherits("QScrollBar") || one->parent()->inherits("QAbstractScrollArea");
                if (one->isVisible() && !isPart && one->height() < wanted) {
                    qWarning() << one << one->height() << "of" << wanted;
                    return false;
                }
            }
            return all.size() > 4 * tools::used().size(); // Something is there
        };
        dialog.showState(state);
        QTRY_VERIFY(fits());
        state.tools[0].second.file.clear(); // One more has a command
        dialog.showState(state);
        QTRY_VERIFY(fits());
        const QScrollBar *bar = dialog.findChild<QScrollArea *>()->verticalScrollBar();
        QVERIFY(bar->maximum() == 0 || dialog.height() >= dialog.screen()->availableGeometry().height() * 8 / 10);
        applyZoom(zoom * 1.3);
        QTRY_VERIFY(fits());
        dialog.resize(dialog.minimumSize());
        QTRY_VERIFY(fits());
    }

    // Another text size has to be quick with many tabs. Qt can give each widget its style once for each of its parents.
    void fewStyles()
    {
        struct Counter : QObject {
            QHash<QObject *, int> times;
            QStringList tooOften;
            bool eventFilter(QObject *object, QEvent *event) override
            {
#ifdef Q_OS_MACOS
                const int most = qobject_cast<QMenu *>(object) ? 6 : 3; // Qt gives it to them more often there
#else
                const int most = 3;
#endif
                if (event->type() == QEvent::StyleChange && ++times[object] > most) {
                    tooOften.append(QLatin1StringView(object->metaObject()->className()) + u' ' + object->objectName());
                }
                return false;
            }
        } counter;
        const TempRepo repo;
        TempHome home;
        MainWindow window;
        window.show();
        window.openFolders({repo.path});
        applyZoom(1.2); // The tab had the style itself until now
        qApp->installEventFilter(&counter);
        applyZoom(1);
        qApp->removeEventFilter(&counter);
        QVERIFY(counter.times.size() > 200);
        QVERIFY2(counter.tooOften.isEmpty(), qPrintable(counter.tooOften.join(u", "_s)));
        QMenu menu;
        menu.addAction(u"One"_s);
        menu.ensurePolished();
        QVERIFY(!menu.styleSheet().isEmpty()); // In no window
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
                if (button->accessibleName() == u"View"_s) {
                    button->click();
                }
            }
            QVERIFY(QTest::qWaitFor([&]() { return window.findChild<QMenu *>(u"view"_s); }));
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
        QCOMPARE(shown(), u"a.txt src/b.txt lib/C.txt z.txt Put older files away…"_s);
        click(4); // The way back is there too
        auto *ages = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(ages);
        for (QAction *action : ages->actions()) {
            if (action->text() == u"After 1 day"_s) {
                action->trigger();
            }
        }
        ages->close();
        QCOMPARE(shown(), u"a.txt src/b.txt 2 older files"_s);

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
        applyTheme(false); // Or the buttons are larger, and the window has to be too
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

    // What an agent showed does not stay for ever
    void placesGo()
    {
        TempRepo a;
        a.write(u"a.txt"_s, "a\n");
        a.write(u"b.txt"_s, "b\n");
        a.write(u"c.txt"_s, "c\n");
        QTemporaryDir dir;
        const QString settings = dir.filePath(u"settings.ini"_s);
        auto count = [](Workspace &window) { return window.findChild<QListWidget *>(u"places"_s)->count(); };
        {
            Workspace window(settings);
            window.show();
            Repo *repo = window.addRepo(a.path);
            QTRY_VERIFY(repo->hasState());
            window.showPlaces(u"One"_s, {{repo, u"a.txt"_s}});
            QCOMPARE(count(window), 1);
            window.saveAll();
            const QString copy = dir.filePath(u"copy.ini"_s);
            QVERIFY(QFile::copy(settings, copy));
            QCOMPARE(count(*std::make_unique<Workspace>(copy)), 1); // Not while it is still shown
            window.showChanges(repo, u"b.txt"_s); // The user goes on
            QCOMPARE(count(window), 0);
            window.showPlaces(u"Two"_s, {{repo, u"a.txt"_s}, {repo, u"b.txt"_s}});
            window.showChanges(repo, u"c.txt"_s); // And can come back to these
            QCOMPARE(count(window), 2);
            window.saveAll();
        }
        {
            Workspace window(settings);
            QCOMPARE(count(window), 2);
        }
        {
            QSettings state(settings, QSettings::IniFormat);
            state.setValue("placesUsed"_L1, QDateTime::currentDateTime().addSecs(-3700));
        }
        Workspace window(settings);
        QCOMPARE(count(window), 0);
        QCOMPARE(window.viewer()->current().path, u"c.txt"_s);
    }

    // The menu of the window, and the one for a new tab
    void menus()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.txt"_s, "1\n");
        repo.write(u"a.md"_s, "# A\n");
        MainWindow window;
        window.show();
        window.open({repo.path});
        auto open = [&](QToolButton *button) {
            button->click();
            return qobject_cast<MainMenu *>(QApplication::activePopupWidget());
        };
        auto row = [](MainMenu *menu, const QString &text) {
            const auto rows = menu->findChildren<MenuRow *>();
            const auto found = std::find_if(rows.cbegin(), rows.cend(), [&](const MenuRow *one) { return one->accessibleName() == text; });
            return found == rows.cend() ? nullptr : *found;
        };
        auto *button = window.findChild<QToolButton *>(u"menu"_s);
        QPointer<MainMenu> menu = open(button);
        QVERIFY(menu);
        QVERIFY(row(menu, u"Follow Changes"_s));
        const bool follow = window.current()->follow();
        QTest::mouseClick(row(menu, u"Follow Changes"_s), Qt::LeftButton);
        QCOMPARE(window.current()->follow(), !follow);
        QTest::qWait(50);
        QVERIFY(menu && menu->isVisible()); // It is a setting
        QCOMPARE(row(menu, u"Follow Changes"_s)->isChecked(), !follow);
        const bool dark = colors().dark;
        for (int i = 0; i < 2; i++) {
            QTest::mouseClick(row(menu, u"Light Colors"_s), Qt::LeftButton);
            QCOMPARE(colors().dark, i == 0 ? !dark : dark);
        }
        QTest::keyClick(menu, Qt::Key_Return); // The same, as the mouse was there
        QCOMPARE(row(menu, u"Light Colors"_s)->isChecked(), dark);
        QTest::keyClick(menu, Qt::Key_Return);
        QTest::mouseClick(row(menu, u"Home"_s), Qt::LeftButton);
        QTRY_VERIFY(!menu);
        window.findChild<QTabBar *>(u"workspaces"_s)->setCurrentIndex(1);

        // The size of the text can be changed more than once
        menu = open(button);
        const int height = menu->height();
        for (int i = 0; i < 2; i++) {
            QTest::mouseClick(row(menu, u"Text Size"_s)->findChildren<QToolButton *>().last(), Qt::LeftButton);
        }
        QVERIFY(menu && menu->isVisible());
        QTRY_VERIFY(textZoom() > 1.1);
        QTRY_VERIFY(menu->height() > height);
        QTest::mouseClick(row(menu, u"Text Size"_s)->findChildren<QToolButton *>()[1], Qt::LeftButton);
        QTRY_COMPARE(textZoom(), 1.0);

        // With the keys
        QTest::keyClick(menu, Qt::Key_Down);
        QCOMPARE(menu->focusWidget(), row(menu, u"Search Everywhere…"_s));
        QTest::keyClick(menu, Qt::Key_Up);
        QCOMPARE(menu->focusWidget(), row(menu, u"Restart"_s));
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!menu);

        // Each one says what it does
        const PageTab *page = window.openPage(repo.path + u"/a.md"_s);
        QVERIFY(page);
        for (int i = 0; i < 3; i++) { // Home, the repository and the page
            window.findChild<QTabBar *>(u"workspaces"_s)->setCurrentIndex(i);
            menu = open(button);
            const auto rows = menu->findChildren<MenuRow *>();
            QVERIFY(rows.size() > 5);
            for (const MenuRow *one : rows) {
                QVERIFY2(one->toolTip().size() > 10, qPrintable(one->accessibleName()));
            }
            menu->close();
        }

        // In Home there is only what is for the window
        auto *tabs = window.findChild<QTabBar *>(u"workspaces"_s);
        tabs->setCurrentIndex(0);
        menu = open(button);
        QVERIFY(row(menu, u"Restart"_s));
        QVERIFY(!row(menu, u"Terminal"_s));
        menu->close();

        menu = open(window.findChild<QToolButton *>(u"addTab"_s));
        QVERIFY(menu);
        QVERIFY(row(menu, u"Repository or Folder…"_s));
        menu->close();
    }

    // Only what is in one folder of a repository
    void oneFolder()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"app/ui/a.txt"_s, "1\n");
        repo.write(u"lib/b.txt"_s, "1\n");
        repo.commit("Start");
        repo.git({"checkout", "-q", "-b", "work"});
        repo.write(u"app/ui/a.txt"_s, "1\n2\n");
        repo.commit("Change a");
        repo.write(u"lib/b.txt"_s, "1\n2\n");
        repo.commit("Change b");
        const QString settings = home.dir.path() + u"/folder.vesc_desk"_s;
        auto close = [](Workspace &window) {
            const auto buttons = window.findChildren<QToolButton *>();
            for (QToolButton *button : buttons) {
                if (button->accessibleName() == "The Whole Repository"_L1 && button->isVisible()) {
                    return button;
                }
            }
            return static_cast<QToolButton *>(nullptr);
        };
        {
            Workspace window(settings);
            window.show();
            Repo *one = window.addRepo(repo.path);
            QTRY_COMPARE(one->state().fileCount, 2);
            QVERIFY(!close(window));
            window.showChanges(one, QString());
            QTRY_VERIFY(window.viewer()->view()->toPlainText().contains(u"lib/b.txt"_s));

            // The button beside all changes has the folders with changes
            auto *button = window.viewer()->findChild<QPushButton *>(u"folder"_s);
            QVERIFY(button->isVisible());
            QCOMPARE(button->text(), u"All Folders"_s);
            button->click();
            auto *folders = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(folders);
            QCOMPARE(folders->actions().size(), 3);
            for (QAction *action : folders->actions()) {
                if (action->text().startsWith(u"app"_s)) {
                    action->trigger();
                }
            }
            folders->close();
            QCOMPARE(one->compare().folder, u"app"_s);
            QCOMPARE(button->text(), u"app"_s);
            QVERIFY(close(window));
            QTRY_COMPARE(one->state().fileCount, 1);
            QTRY_VERIFY(!window.viewer()->view()->toPlainText().contains(u"lib/b.txt"_s));
            QVERIFY(window.viewer()->view()->toPlainText().contains(u"app/ui/a.txt"_s));
            const QString text = Agents::describe(window.viewer()->current());
            QVERIFY(text.contains(u"all changes in the folder app since"_s));
            QVERIFY(text.contains(u" -- app\n"_s));

            // A file outside of it can be open and is still up to date
            window.showChanges(one, u"lib/b.txt"_s);
            QVERIFY(!button->isVisible());
            QTRY_VERIFY(window.viewer()->view()->toPlainText().contains(u"2"_s));
            repo.write(u"lib/b.txt"_s, "1\n2\nlater\n");
            QTRY_VERIFY(window.viewer()->view()->toPlainText().contains(u"later"_s));

            window.showList(Workspace::Review);
            const QAbstractItemModel *model = window.findChild<ReviewPanel *>()->findChild<RepoTree *>()->model();
            QTRY_COMPARE(model->rowCount(), 3);
            QCOMPARE(model->index(2, 0).data().toString(), u"Change a"_s);
            QVERIFY(close(window));
            window.saveAll();
        }
        Workspace again(settings);
        again.show();
        Repo *one = again.model()->repos()[0];
        QCOMPARE(one->compare().folder, u"app"_s);
        QTRY_COMPARE(one->state().fileCount, 1);
        close(again)->click();
        QVERIFY(one->compare().folder.isEmpty());
        QVERIFY(!close(again));
        const QAbstractItemModel *model = again.findChild<ReviewPanel *>()->findChild<RepoTree *>()->model();
        QTRY_COMPARE(model->rowCount(), 4);
    }

    // A folder in a repository has the name of that, and one with repositories its own
    void nameOfTab()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"dist/a.txt"_s, "a\n");
        repo.commit();
        MainWindow main;
        main.show();
        auto *bar = main.findChild<TabBar *>();
        QCOMPARE(bar->count(), 1);
        QTRY_COMPARE(bar->width(), bar->tabRect(0).right() + 1); // The + is right after the only tab
        main.show();
        main.open({repo.path + u"/dist"_s});
        QCOMPARE(main.current()->title(), QFileInfo(repo.path).fileName());
        const QString above = QFileInfo(repo.path).path();
        main.open({above});
        QCOMPARE(main.current()->title(), QFileInfo(above).fileName());
    }

    void renameTab()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.md"_s, "a\n");
        repo.commit();
        const QString usual = QFileInfo(repo.path).fileName();
        {
            MainWindow main;
            main.show();
            QVERIFY(QTest::qWaitForWindowActive(&main));
            main.open({repo.path});
            auto *tabs = main.findChild<TabBar *>(u"workspaces"_s);
            auto rename = [&](const QString &name, Qt::Key key) {
                emit tabs->customContextMenuRequested(tabs->tabRect(1).center());
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                QVERIFY(menu);
                QCOMPARE(menu->actions().size(), 2);
                QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(menu->actions()[0]).center());
                auto *editor = main.findChild<QLineEdit *>(u"tabName"_s);
                QVERIFY(editor);
                QTest::qWait(50);
                main.activateWindow(); // No window is active after a menu without a window manager
                QTRY_VERIFY(editor->hasFocus());
                QCOMPARE(editor->selectedText(), main.current()->title());
                editor->clear();
                QTest::keyClicks(editor, name);
                QTest::keyClick(editor, key);
                QVERIFY(!editor->isVisible());
                QVERIFY(QApplication::focusWidget() && QApplication::focusWidget() != editor);
                QTRY_VERIFY(!main.findChild<QLineEdit *>(u"tabName"_s));
            };
            rename(u"My & tab"_s, Qt::Key_Return);
            QCOMPARE(main.current()->title(), u"My & tab"_s);
            QCOMPARE(tabs->tabText(1), u"My && tab"_s);
            rename(u"other"_s, Qt::Key_Escape);
            QCOMPARE(main.current()->title(), u"My & tab"_s);
            rename(QString(), Qt::Key_Return);
            QCOMPARE(main.current()->title(), usual);
            rename(u"Mine"_s, Qt::Key_Return);

            // A page has the name of its file, and Home its own
            main.open({repo.path + u"/a.md"_s});
            emit tabs->customContextMenuRequested(tabs->tabRect(2).center());
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QCOMPARE(menu->actions().size(), 1);
            menu->close();
            emit tabs->customContextMenuRequested(tabs->tabRect(0).center());
            QVERIFY(!QApplication::activePopupWidget());

            // Closing the tab or the window while a name is edited
            tabs->rename(2, u"x"_s, QString());
            main.closeTab(2);
            QCOMPARE(main.current()->title(), u"Mine"_s);
            tabs->rename(1, u"Mine"_s, usual);
        }
        MainWindow main;
        main.show();
        QCOMPARE(main.current()->title(), u"Mine"_s);
        const QList<RepoSetFile> sets = findRepoSets(repo.path, {});
        QVERIFY(std::any_of(sets.cbegin(), sets.cend(), [](const RepoSetFile &set) { return set.title == "Mine"_L1; }));
    }

    // Next to the last tab, also right after a start
    void addButton()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.md"_s, "a\n");
        repo.commit();
        {
            MainWindow main;
            main.show();
            main.open({repo.path});
            main.open({repo.path + u"/a.md"_s});
            QTest::qWait(100);
        }
        MainWindow main;
        main.show();
        const auto *tabs = main.findChild<QTabBar *>(u"workspaces"_s);
        const auto *add = main.findChild<QToolButton *>(u"addTab"_s);
        QCOMPARE(tabs->count(), 3);
        QTRY_COMPARE(tabs->width(), tabs->sizeHint().width());
        QVERIFY(add->x() - tabs->geometry().right() <= 6);
    }

    // The tabs of the window can be dragged, but nothing goes before Home
    void moveTabs()
    {
        TempHome home;
        TempRepo repo;
        for (const QString &name : {u"a.md"_s, u"b.md"_s, u"c.md"_s}) {
            repo.write(name, "x\n");
        }
        const auto names = [](const QTabBar *tabs) {
            QStringList names;
            for (int i = 0; i < tabs->count(); i++) {
                names.append(tabs->tabText(i));
            }
            return names;
        };
        QStringList moved;
        {
            MainWindow main;
            main.resize(900, 500);
            main.show();
            for (const QString &name : {u"/a.md"_s, u"/b.md"_s, u"/c.md"_s}) {
                main.open({repo.path + name});
            }
            auto *tabs = main.findChild<TabBar *>(u"workspaces"_s);
            const QStringList before = names(tabs);
            QCOMPARE(before.size(), 4);
            const auto drag = [&](int tab, int x) {
                const QPoint from = tabs->tabRect(tab).center();
                QTest::mousePress(tabs, Qt::LeftButton, Qt::NoModifier, from);
                for (int step = 1; step <= 10; step++) {
                    QTest::mouseMove(tabs, QPoint(from.x() + (x - from.x()) * step / 10, from.y()));
                }
                QTest::mouseRelease(tabs, Qt::LeftButton, Qt::NoModifier, QPoint(x, from.y()));
                QTest::qWait(400); // It slides to its place
            };
            drag(3, 0);
            moved = {before[0], before[3], before[1], before[2]};
            QCOMPARE(names(tabs), moved);
            QCOMPARE(tabs->currentIndex(), 1);
            QCOMPARE(tabs->tabRect(0).left(), 0);
            drag(0, tabs->width() - 1);
            QCOMPARE(names(tabs), moved);
        }
        MainWindow main;
        QCOMPARE(names(main.findChild<TabBar *>(u"workspaces"_s)), moved);
    }

    // From the changes to the whole file and back, with a comment that stays at its lines
    void wholeFile()
    {
        TempHome home;
        TempRepo repo;
        QByteArray text;
        for (int i = 1; i <= 60; i++) {
            text += i % 20 == 9 ? QByteArray("}\n") : "line " + QByteArray::number(i) + '\n';
        }
        repo.write(u"a.txt"_s, text);
        repo.commit("Start");
        repo.write(u"a.txt"_s, QByteArray(text).replace("line 30\n", "line 30 is new\n"));
        Workspace window(home.dir.path() + u"/a.vesc_desk"_s);
        window.show();
        Repo *one = window.addRepo(repo.path);
        QTRY_VERIFY(one->hasState());
        Viewer *viewer = window.viewer();
        viewer->open({one, u"a.txt"_s});
        QTRY_VERIFY(shown(window).contains(u"line 30 is new"_s));
        QVERIFY(!shown(window).contains(u"line 5\n"_s));
        Location lines{one, u"a.txt"_s, true};
        lines.firstLine = lines.lastLine = 49;
        viewer->setComments({{lines, u"  }"_s, u"Why?"_s}});
        viewer->toggleWholeFile();
        QVERIFY(viewer->current().wholeFile);
        QTRY_VERIFY(shown(window).contains(u"line 5\n"_s));
        viewer->toggleWholeFile();
        QTRY_VERIFY(!shown(window).contains(u"line 5\n"_s));
        QCOMPARE(viewer->comments().first().location.firstLine, 49); // There is another } in the changes

        // The menu is about the line that was clicked
        DiffView *view = viewer->view();
        view->moveCursor(QTextCursor::Start);
        const QTextBlock block = view->document()->lastBlock();
        const QPoint pos = view->cursorRect(QTextCursor(block)).center();
        QTimer::singleShot(0, view, []() {
            if (QWidget *menu = QApplication::activePopupWidget()) {
                menu->close();
            }
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, pos, view->viewport()->mapToGlobal(pos));
        QApplication::sendEvent(view->viewport(), &event);
        QCOMPARE(view->textCursor().blockNumber(), block.blockNumber());
    }

    // While a comment is written, others can be sent or removed
    void editedComment()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.txt"_s, "1\n2\n3\n");
        Workspace window(home.dir.path() + u"/a.vesc_desk"_s);
        window.show();
        Repo *one = window.addRepo(repo.path);
        QTRY_VERIFY(one->hasState());
        Viewer *viewer = window.viewer();
        QList<Comment> comments;
        for (int i = 1; i <= 3; i++) {
            Location line{one, u"a.txt"_s, true};
            line.firstLine = line.lastLine = i;
            comments.append({line, QString::number(i), u"About %1"_s.arg(i)});
        }
        viewer->setComments(comments);
        viewer->editComment(1);
        auto *text = viewer->findChild<QPlainTextEdit *>(u"wish"_s);
        QVERIFY(text && text->isVisible());
        comments.removeFirst();
        for (Comment &comment : comments) {
            comment.sent = true;
        }
        viewer->setComments(comments);
        text->setPlainText(u"Another"_s);
        QTest::keyClick(text, Qt::Key_Return);
        QCOMPARE(viewer->comments().size(), 2);
        QCOMPARE(viewer->comments()[0].text, u"Another"_s);
        QCOMPARE(viewer->comments()[1].text, u"About 3"_s);
    }

    // The commits of a branch, and the description of its pull request
    void review()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.txt"_s, "1\n2\n");
        repo.commit("Start");
        repo.git({"checkout", "-q", "-b", "faster"});
        repo.write(u"a.txt"_s, "1\n2\n3\n");
        repo.commit("Three\n\nIt was missing.");
        repo.write(u"src/b.txt"_s, "b\n");
        repo.commit("Add b");
        QString file;
        const QString settings = home.dir.path() + u"/review.vesc_desk"_s;
        {
            Workspace window(settings);
            window.show();
            Repo *one = window.addRepo(repo.path);
            QTRY_VERIFY(one->hasState());
            window.showList(Workspace::Review);
            auto *tree = window.findChild<ReviewPanel *>()->findChild<RepoTree *>();
            QVERIFY(tree->isVisible());
            const QAbstractItemModel *model = tree->model();
            QTRY_COMPARE(model->rowCount(), 4);
            QStringList rows;
            for (int i = 0; i < model->rowCount(); i++) {
                rows.append(model->index(i, 0).data().toString());
            }
            QCOMPARE(rows, QStringList({u"Description"_s, u"All Changes"_s, u"Add b"_s, u"Three"_s}));
            const QModelIndex three = model->index(3, 0);
            QVERIFY(three.data(Qt::ToolTipRole).toString().contains(u"It was missing."_s));
            QCOMPARE(model->rowCount(three), 1);

            tree->setCurrentIndex(three);
            QTRY_VERIFY(window.viewer()->view()->toPlainText().contains(u"It was missing."_s));
            QVERIFY(!window.viewer()->current().commit.isEmpty());
            tree->setCurrentIndex(model->index(0, 0, three));
            QCOMPARE(window.viewer()->current().path, u"a.txt"_s);

            // The button for the whole message, which is not on the rows that are no commits
            auto *button = tree->findChild<MessageButton *>();
            QTRY_VERIFY(button->isVisible() && tree->visualRect(three).contains(button->geometry()));
            button->click();
            QPointer<CommitDialog> dialog = window.findChild<ReviewPanel *>()->findChild<CommitDialog *>();
            QVERIFY(dialog && dialog->isVisible());
            QVERIFY(dialog->findChild<PageView *>()->toPlainText().contains(u"It was missing."_s));
            tree->setCurrentIndex(model->index(2, 0));
            QCOMPARE(dialog->findChild<PageView *>()->toPlainText(), u"Add b"_s);
            tree->setCurrentIndex(model->index(1, 0));
            QTRY_VERIFY(!button->isVisible());
            dialog->reject();
            QTRY_VERIFY(!dialog);
            QVERIFY(window.viewer()->current().commit.isEmpty());

            // A new commit comes in, and what is selected stays
            tree->setCurrentIndex(three);
            repo.write(u"c.txt"_s, "c\n");
            repo.commit("Add c");
            QTRY_COMPARE(model->rowCount(), 5);
            QCOMPARE(tree->currentIndex().data().toString(), u"Three"_s);

            tree->setCurrentIndex(model->index(0, 0));
            PageTab *page = window.description();
            QVERIFY(page && page->isVisible());
            QVERIFY(!window.viewer()->isVisible());
            file = page->path();
            QVERIFY(QFileInfo(file).path().startsWith(home.dir.path()));
            QTest::keyClicks(page->edit(), u"Makes it faster"_s);
            page->saveAll();
            QFile saved(file);
            QVERIFY(saved.open(QIODevice::ReadOnly));
            QCOMPARE(saved.readAll(), "Makes it faster");

            // The viewer is there again with what is opened in it
            window.viewer()->open({one, u"a.txt"_s});
            QVERIFY(window.viewer()->isVisible());
            tree->setCurrentIndex(model->index(1, 0));
            tree->setCurrentIndex(model->index(0, 0));
            QVERIFY(page->isVisible());

            // The keyboard stays where it is when something changes, and another branch has its own description
            window.activateWindow();
            tree->setFocus();
            QTRY_VERIFY(tree->hasFocus());
            repo.write(u"c.txt"_s, "c\nc\n");
            repo.commit("More c");
            QTRY_COMPARE(model->rowCount(), 6);
            QVERIFY(tree->hasFocus());
            QCOMPARE(window.description(), page);
            repo.git({"checkout", "-q", "-b", "other"});
            QTRY_VERIFY(window.description()->path() != file);
            QCOMPARE(window.description()->edit()->text(), QString());
            repo.git({"checkout", "-q", "faster"});
            QTRY_COMPARE(window.description()->path(), file);
            QCOMPARE(window.description()->edit()->text(), u"Makes it faster"_s);

            // What an agent is told
            QTimer::singleShot(0, &window, [&]() { window.ask(); });
            QTRY_VERIFY(window.findChild<AskDialog *>());
            const QString text = window.findChild<AskDialog *>()->text();
            QVERIFY2(text.contains(file) && text.contains(u"faster"_s) && text.contains(u"log "_s), qPrintable(text));
            delete window.findChild<AskDialog *>();
            window.saveAll();
        }
        // After a restart
        Workspace window(settings);
        window.show();
        QVERIFY(window.list() == Workspace::Review);
        QTRY_VERIFY(window.description() && window.description()->isVisible());
        QCOMPARE(window.description()->path(), file);
        QCOMPARE(window.description()->edit()->text(), u"Makes it faster"_s);
        window.showList(Workspace::Changes);
        QVERIFY(window.viewer()->isVisible());

        // A click on the repository goes to its changes from a commit, also when it is marked already
        Repo *one = window.model()->repos()[0];
        QTreeView *list = window.findChild<QTreeView *>();
        window.viewer()->open({one, QString(), false, QString::fromUtf8(repo.git({"rev-parse", "HEAD"}).trimmed())});
        const QModelIndex row = list->model()->index(0, 0);
        QCOMPARE(list->currentIndex(), row);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualRect(row).center());
        QVERIFY(window.viewer()->current().commit.isEmpty());
    }

    // Pictures are shown, as they were and as they are now
    void pictures()
    {
        TempHome home;
        TempRepo repo;
        const auto draw = [&](const QString &name, const QSize &size, QColor color) {
            QImage image(size, QImage::Format_ARGB32);
            image.fill(color);
            QVERIFY(image.save(repo.path + u'/' + name));
        };
        const auto drawing = [](const char *color) {
            return QByteArray("<svg xmlns='http://www.w3.org/2000/svg' width='20' height='10'>\n<rect width='20' height='10' fill='") + color + "'/>\n</svg>\n";
        };
        draw(u"a.png"_s, {400, 200}, Qt::blue);
        draw(u"gone.png"_s, {20, 20}, Qt::blue);
        draw(u"same.png"_s, {20, 20}, Qt::blue);
        repo.write(u"wrong.png"_s, "No picture\n");
        repo.write(u"d.svg"_s, drawing("#0000ff"));
        repo.commit();
        draw(u"a.png"_s, {200, 200}, Qt::yellow);
        draw(u"new.png"_s, {20, 20}, Qt::yellow);
        repo.write(u"wrong.png"_s, "Still no picture\n");
        repo.write(u"d.svg"_s, drawing("#ffff00"));
        QVERIFY(QFile::remove(repo.path + u"/gone.png"_s));
        Workspace window(home.dir.path() + u"/pictures.vesc_desk"_s);
        window.resize(1200, 600);
        window.show();
        Repo *one = window.addRepo(repo.path);
        QTRY_COMPARE(one->state().files.size(), 5);
        Viewer *viewer = window.viewer();
        auto *panes = window.findChild<DiffPanes *>();
        const auto hasColors = [&](bool before, bool now) { // Of the pictures, at the left and at the right
            auto *view = panes->findChild<PictureView *>();
            if (!view || !view->isVisible() || panes->now()->isVisible() || panes->before()->isVisible()) {
                return false;
            }
            const QImage image = view->grab().toImage();
            const auto has = [&](int from, int to, QRgb color) {
                for (int x = from; x < to; x += 2) {
                    for (int y = 0; y < image.height(); y += 2) {
                        if (image.pixel(x, y) == color) {
                            return true;
                        }
                    }
                }
                return false;
            };
            const int middle = before && now ? image.width() / 2 : 0;
            return has(0, middle > 0 ? middle : image.width(), qRgb(0, 0, 255)) == before && has(middle, image.width(), qRgb(255, 255, 0)) == now;
        };
        viewer->chooseSides(Sides::Joined); // Which is for text
        viewer->open({one, u"a.png"_s});
        QTRY_VERIFY(hasColors(true, true));
        viewer->open({one, u"new.png"_s});
        QTRY_VERIFY(hasColors(false, true));
        viewer->open({one, u"gone.png"_s});
        QTRY_VERIFY(hasColors(true, false));
        viewer->open({one, u"same.png"_s, true});
        QTRY_VERIFY(hasColors(true, false));

        // Something else with that name is text
        viewer->open({one, u"wrong.png"_s});
        QTRY_VERIFY(panes->now()->isVisible() && shown(window).contains(u"Still no picture"_s));
        QVERIFY(!panes->findChild<PictureView *>()->isVisible());

        // A drawing is text too
        viewer->open({one, u"d.svg"_s});
        QTRY_VERIFY(hasColors(true, true));
        QCheckBox *box = nullptr;
        for (QCheckBox *other : viewer->findChildren<QCheckBox *>()) {
            box = other->text() == "Picture"_L1 ? other : box;
        }
        QVERIFY(box && box->isVisible() && box->isChecked());
        box->click();
        QTRY_VERIFY(panes->now()->isVisible() && panes->now()->toPlainText().contains(u"#ffff00"_s));
        box->click();
        QTRY_VERIFY(hasColors(true, true));
        Location line{one, u"d.svg"_s, true};
        line.firstLine = line.lastLine = 2; // Such as from the search
        viewer->open(line);
        QTRY_VERIFY(panes->now()->isVisible() && !box->isChecked());
        box->click();
        QTRY_VERIFY(hasColors(true, true));

        // It changes with the file, and a commit has both too
        viewer->open({one, u"same.png"_s, true});
        QTRY_VERIFY(hasColors(true, false));
        QVERIFY(!box->isVisible());
        draw(u"same.png"_s, {20, 20}, Qt::yellow);
        QTRY_VERIFY(hasColors(true, true));
        repo.commit();
        Location commit{one, u"a.png"_s};
        commit.commit = u"HEAD"_s;
        viewer->open(commit);
        QTRY_VERIFY(hasColors(true, true));
    }

    void pdf()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.pdf"_s, makePdf(3, Qt::blue, u"Old"_s));
        repo.write(u"wrong.pdf"_s, "No PDF\n");
        repo.write(u"damaged.pdf"_s, "%PDF-1.4\n");
        repo.commit();
        repo.write(u"a.pdf"_s, makePdf(5, Qt::yellow, u"Word"_s));
        repo.write(u"wrong.pdf"_s, "Still no PDF\n");
        MainWindow main;
        main.resize(1300, 800);
        main.show();
        main.openFolders({repo.path}, false);
        Workspace &window = *main.current();
        QTRY_COMPARE(window.model()->repos().size(), 1);
        Repo *one = window.model()->repos()[0];
        QTRY_COMPARE(one->state().files.size(), 2);
        Viewer *viewer = window.viewer();
        auto *panes = window.findChild<DiffPanes *>();
        viewer->open({one, u"a.pdf"_s});
        QTRY_VERIFY(panes->findChildren<PdfPages *>().size() == 2);
        auto *view = panes->findChild<PictureView *>();
        PdfPages *before = panes->findChildren<PdfPages *>()[0], *now = panes->findChildren<PdfPages *>()[1];
        QTRY_VERIFY(view->isVisible() && !panes->now()->isVisible());
        QCOMPARE(before->count(), 3);
        QCOMPARE(now->count(), 5);
        // A few pixels that are far from the text
        const auto isFilled = [](PdfPages *pages, QRgb color) {
            const QImage image = pages->viewport()->grab().toImage();
            return image.pixel(40, 40) == color && image.pixel(image.width() - 40, 40) == color && image.pixel(40, image.height() / 3) == color;
        };
        const QRgb blue = qRgb(0, 0, 255), yellow = qRgb(255, 255, 0);
        QTRY_VERIFY(isFilled(before, blue) && isFilled(now, yellow));

        // Both sides scroll and zoom together, and the text around them keeps its size
        now->verticalScrollBar()->setValue(now->verticalScrollBar()->maximum() / 4);
        QVERIFY(now->top() > 500);
        QCOMPARE(before->top(), now->top());
        const QPointF middle = now->viewport()->rect().center();
        const QPointF there = now->viewport()->mapToGlobal(middle);
        for (int i = 0; i < 12; i++) {
            QWheelEvent wheel(main.mapFromGlobal(there), there, {}, {0, 120}, Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(main.windowHandle(), &wheel);
        }
        QCOMPARE(now->zoom(), 12);
        QCOMPARE(before->zoom(), 12);
        QCOMPARE(textZoom(), 1.0);
        QTRY_VERIFY(isFilled(now, yellow)); // In tiles
        auto *slider = view->findChild<QSlider *>();
        QCOMPARE(slider->value(), 12);
        slider->setValue(0);
        QCOMPARE(now->zoom(), 0);
        QCOMPARE(before->zoom(), 0);

        // To a page, and it stays there when the file is written again, also with another length
        const auto goTo = [view](const QString &page) {
            auto *field = view->findChild<QLineEdit *>();
            field->setText(page);
            QTest::keyClick(field, Qt::Key_Return);
        };
        goTo(u"3"_s);
        QCOMPARE(now->top(), 2000);
        repo.write(u"a.pdf"_s, makePdf(4, Qt::blue, u"Word"_s));
        QTRY_COMPARE(now->count(), 4);
        QCOMPARE(now->top(), 2000);
        QTRY_VERIFY(isFilled(now, blue));

        // Dragging moves the pages
        const auto mouse = [&](QEvent::Type type, const QPoint &at, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent event(type, at, now->viewport()->mapToGlobal(at), button, buttons, Qt::NoModifier);
            QCoreApplication::sendEvent(now->viewport(), &event);
        };
        const auto drag = [&](const QPoint &from, const QPoint &to) {
            mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
            mouse(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
            mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
        };
        const int scrolled = now->verticalScrollBar()->value();
        drag({200, 300}, {200, 250});
        QCOMPARE(now->verticalScrollBar()->value(), scrolled + 50);
        QVERIFY(now->selectedText().isEmpty());

        // Or selects, also over several pages
        for (QPushButton *button : view->findChildren<QPushButton *>()) {
            if (button->text() == "Select"_L1) {
                button->click();
            }
        }
        goTo(u"1"_s);
        drag({0, 0}, {now->viewport()->width() - 1, now->viewport()->height() - 1});
        QVERIFY2(now->selectedText().startsWith("Word on page 1"_L1), qPrintable(now->selectedText()));
        QTest::keyClick(now, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), now->selectedText());

        // Goes around, and then to what is only at the other side
        QVERIFY(panes->find(u"word ON page 3"_s, false));
        QCOMPARE(now->selectedText(), u"Word on page 3"_s);
        QVERIFY(now->top() > 1500 && now->top() < 2500); // In the middle
        QVERIFY(panes->find(u"word"_s, false));
        QVERIFY(panes->find(u"word"_s, false));
        QVERIFY(now->top() < 1000);
        QVERIFY(panes->find(u"word"_s, true));
        QVERIFY(now->top() > 2000);
        QVERIFY(panes->find(u"Old on page 2"_s, false));
        QCOMPARE(before->selectedText(), u"Old on page 2"_s);
        QVERIFY(!panes->find(u"Missing"_s, false));

        // Back goes to the same place
        viewer->open({one, u"a.pdf"_s}, Viewer::Keep);
        goTo(u"2"_s);
        viewer->open({one, u"wrong.pdf"_s}, Viewer::Keep);
        QTRY_VERIFY(panes->now()->isVisible() && shown(window).contains(u"Still no PDF"_s));
        viewer->goBack();
        QTRY_VERIFY(view->isVisible());
        QTRY_COMPARE(now->top(), 1000);

        viewer->open({one, u"damaged.pdf"_s, true});
        QTRY_VERIFY(view->isVisible() && before->isVisible() && !now->isVisible());
        QCOMPARE(before->count(), 0);
    }

    // A Markdown file beside the page that it makes
    void besidePage()
    {
        TempHome home;
        TempRepo repo;
        QByteArray before = "# Kettle\n\n";
        for (int i = 1; i <= 60; i++) {
            before += "Paragraph " + QByteArray::number(i) + " of it.\n\n";
        }
        repo.write(u"doc.md"_s, before);
        repo.write(u"other.md"_s, "# Other\n");
        repo.write(u"a.txt"_s, "a\n");
        repo.commit();
        repo.write(u"doc.md"_s, QByteArray(before).replace("Paragraph 30 of it.\n", "Paragraph 30 is new, see [other](other.md).\n")
                   .replace("Paragraph 40 of it.\n\n", ""));
        repo.write(u"a.txt"_s, "b\n");
        Workspace window(home.dir.path() + u"/page.vesc_desk"_s);
        window.resize(1200, 600);
        window.show();
        Repo *one = window.addRepo(repo.path);
        Viewer *viewer = window.viewer();
        viewer->open({one, u"doc.md"_s, true});
        auto *panes = window.findChild<DiffPanes *>();
        QTRY_VERIFY(panes->now()->blockCount() > 100);
        QVERIFY(!panes->page());
        viewer->chooseSides(Sides::Page);
        QTRY_VERIFY(panes->page() && panes->page()->isVisible());
        const PageView *page = panes->page();
        QVERIFY(page->toPlainText().contains(u"Paragraph 30 is new, see other."_s));
        QCOMPARE(page->extraSelections().size(), 1); // What is new
        QVERIFY(page->extraSelections()[0].cursor.selectedText().startsWith(u"Paragraph 30"_s));

        // They show the same, whichever is scrolled, and both get to the ends
        QScrollBar *text = panes->now()->verticalScrollBar(), *bar = page->verticalScrollBar();
        QVERIFY(text->maximum() > 0 && bar->maximum() > 0);
        const auto inMiddle = [&]() {
            const double line = panes->now()->lineAt(text->value() + text->pageStep() / 2.0) + 1;
            return qAbs(line - page->lineAt(bar->value() + bar->pageStep() / 2.0));
        };
        text->setValue(text->maximum() / 2);
        QVERIFY2(inMiddle() < 1.5, qPrintable(QString::number(inMiddle())));
        bar->setValue(bar->maximum() / 3);
        QVERIFY2(inMiddle() < 1.5, qPrintable(QString::number(inMiddle())));
        text->setValue(text->maximum());
        QCOMPARE(bar->value(), bar->maximum());
        bar->setValue(0);
        QCOMPARE(text->value(), 0);
        window.grab();

        // It changes with the file, and stays where it is
        bar->setValue(bar->maximum() / 2);
        const int value = bar->value();
        repo.write(u"doc.md"_s, before + "The end\n");
        QTRY_VERIFY(page->toPlainText().contains(u"The end"_s));
        QVERIFY(qAbs(bar->value() - value) < 60);

        // Other files have a choice of their own. A link goes to the file in this window.
        viewer->open({one, u"a.txt"_s});
        QTRY_VERIFY(!page->isVisible());
        QCOMPARE(viewer->sides(), Sides::One);
        viewer->goBack();
        QTRY_VERIFY(page->isVisible());
        emit panes->linkClicked(QUrl(u"other.md"_s));
        QCOMPARE(viewer->current().path, u"other.md"_s);
        emit panes->linkClicked(QUrl(u"../../../../etc/passwd"_s));
        QCOMPARE(viewer->current().path, u"other.md"_s);
        QTRY_COMPARE(page->toPlainText(), u"Other"_s);
        viewer->toggleSides();
        QTRY_VERIFY(!page->isVisible());
        viewer->toggleSides();
        QTRY_VERIFY(page->isVisible());

        // What was removed has only its place
        viewer->open({one, u"doc.md"_s, false});
        repo.write(u"doc.md"_s, QByteArray(before).replace("Paragraph 20 of it.\n\n", ""));
        QTRY_VERIFY(!page->toPlainText().contains(u"Paragraph 20"_s) && page->toPlainText().contains(u"Paragraph 21"_s));
        QCOMPARE(page->extraSelections().size(), 0);
        window.grab();
    }

    void sideBySide()
    {
        applyTheme(false);
        TempHome home;
        TempRepo repo;
        const QByteArray wide(300, 'w');
        repo.write(u"a.txt"_s, numbered(1, 100) + wide + "\n" + numbered(101, 400));
        repo.write(u"b.txt"_s, "same\n");
        repo.commit("Start");
        repo.write(u"a.txt"_s, numbered(1, 50) + "new\n" + numbered(51, 100) + "short\n" + numbered(121, 400));
        const QString settings = home.dir.path() + u"/sides.vesc_desk"_s;
        {
            Workspace window(settings);
            window.resize(1000, 500);
            window.show();
            Repo *one = window.addRepo(repo.path);
            QTRY_VERIFY(one->hasState());
            Viewer *viewer = window.viewer();
            auto *panes = window.findChild<DiffPanes *>();
            DiffView *now = panes->now(), *before = panes->before();
            auto *map = window.findChild<ChangeMap *>();
            viewer->open({one, u"a.txt"_s, true});
            QTRY_VERIFY(shown(window).startsWith(u"line 1\n"_s));
            QVERIFY(!before->isVisible());
            QVERIFY(map->isVisible());

            // At the same line, also when it goes back
            now->verticalScrollBar()->setValue(200);
            const int line = now->visibleNumbers().first;
            viewer->chooseSides(Sides::Aligned);
            QTRY_VERIFY(before->isVisible());
            QCOMPARE(now->visibleNumbers().first, line);
            QCOMPARE(now->blockCount(), before->blockCount());
            QCOMPARE(before->verticalScrollBar()->value(), now->verticalScrollBar()->value());
            QCOMPARE(before->verticalScrollBar()->maximum(), now->verticalScrollBar()->maximum());

            // They scroll together
            before->verticalScrollBar()->setValue(95);
            QCOMPARE(now->verticalScrollBar()->value(), 95);
            now->verticalScrollBar()->setValue(now->verticalScrollBar()->maximum());
            QCOMPARE(before->verticalScrollBar()->value(), now->verticalScrollBar()->value());
            QCOMPARE(before->verticalScrollBar()->maximum(), now->verticalScrollBar()->maximum());
            before->verticalScrollBar()->setValue(95);
            QTRY_VERIFY(before->horizontalScrollBar()->maximum() > 0);
            before->horizontalScrollBar()->setValue(before->horizontalScrollBar()->maximum());
            QCOMPARE(before->horizontalScrollBar()->value(), before->horizontalScrollBar()->maximum());
            QCOMPARE(before->viewport()->height(), now->viewport()->height());

            // The strip goes to a place
            window.setFollow(true);
            QTest::mouseClick(map, Qt::LeftButton, {}, QPoint(3, map->height() - 1));
            QCOMPARE(now->verticalScrollBar()->value(), now->verticalScrollBar()->maximum());
            QVERIFY(!window.follow());

            // A comment on what was removed, which is only selected on one side
            now->selectAll();
            QTextCursor cursor = before->document()->find(u"line 110"_s);
            before->setTextCursor(cursor);
            QCOMPARE(viewer->selectedView(), before);
            QVERIFY(!now->textCursor().hasSelection());
            QCOMPARE(before->selection().code, u"- line 110"_s);
            viewer->startComment();
            window.findChild<QPlainTextEdit *>(u"wish"_s)->setPlainText(u"Why?"_s);
            for (QPushButton *button : window.findChild<CommentBox *>()->findChildren<QPushButton *>()) {
                if (button->text() == u"Add"_s) {
                    button->click();
                }
            }
            QCOMPARE(viewer->comments().size(), 1);
            QCOMPARE(viewer->comments()[0].code, u"- line 110"_s);
            QCOMPARE(viewer->comments()[0].location.path, u"a.txt"_s);

            // Both change with the file
            repo.write(u"a.txt"_s, numbered(1, 50) + "newer\n" + numbered(53, 100) + "short\n" + numbered(121, 400));
            QTRY_VERIFY(shown(window).contains(u"newer"_s));
            QCOMPARE(now->blockCount(), before->blockCount());
            QVERIFY(before->toPlainText().contains(u"line 51"_s));
            window.grab();

            // Joined with bands, and still at the same line
            now->verticalScrollBar()->setValue(200);
            const int second = now->visibleNumbers().first;
            viewer->chooseSides(Sides::Joined);
            QTRY_VERIFY(now->blockCount() != before->blockCount());
            QCOMPARE(now->visibleNumbers().first, second);
            QCOMPARE(before->blockCount(), 401);
            const auto text = [](DiffView *view, int row) { return view->document()->findBlockByNumber(view->verticalScrollBar()->value() + row).text(); };
            QCOMPARE(text(before, 10), text(now, 10));
            QCOMPARE(qRound(before->topOf(210)), qRound(now->topOf(210 + now->blockCount() - before->blockCount())));
            before->verticalScrollBar()->setValue(300);
            QCOMPARE(text(before, 10), u"line 310"_s);
            QCOMPARE(text(now, 10), u"line 310"_s);
            now->verticalScrollBar()->setValue(now->verticalScrollBar()->maximum());
            QCOMPARE(before->verticalScrollBar()->value(), before->verticalScrollBar()->maximum());
            before->verticalScrollBar()->setValue(0);
            QCOMPARE(now->verticalScrollBar()->value(), 0);
            window.grab();

            // Without a change there is only one
            viewer->open({one, u"b.txt"_s, true});
            QTRY_COMPARE(shown(window), u"same"_s);
            QVERIFY(!before->isVisible());
            viewer->goBack();
            QTRY_VERIFY(before->isVisible());
            viewer->toggleWholeFile();
            QTRY_VERIFY(shown(window).startsWith(u"@@"_s));
            QVERIFY(before->isVisible());
            window.saveAll();
        }
        Workspace window(settings);
        window.show();
        QCOMPARE(window.viewer()->sides(), Sides::Joined);
        QTRY_VERIFY(window.findChild<DiffPanes *>()->before()->isVisible());
        window.viewer()->toggleSides();
        QTRY_VERIFY(!window.findChild<DiffPanes *>()->before()->isVisible());
    }

    // Above a narrow list the buttons have symbols instead of their texts, first those at the right
    void narrowList()
    {
        applyTheme(false);
        TempHome home;
        Workspace window(home.dir.path() + u"/narrow.vesc_desk"_s);
        window.resize(1200, 400);
        window.show();
        QPushButton *log = nullptr, *agents = nullptr;
        for (QPushButton *button : window.findChildren<QPushButton *>()) {
            log = button->accessibleName() == "Log"_L1 ? button : log;
            agents = button->accessibleName() == "Agents"_L1 ? button : agents;
        }
        QVERIFY(log && agents);
        auto *splitter = window.findChild<SideSplitter *>();
        const auto check = [&](int width, bool logText, bool agentsText) {
            splitter->setSizes({width, 1200 - width});
            QTRY_COMPARE(log->text().isEmpty(), !logText);
            QTRY_COMPARE(agents->text().isEmpty(), !agentsText);
            QCOMPARE(log->icon().isNull(), logText);
            QTRY_VERIFY(log->parentWidget()->parentWidget()->width() >= log->parentWidget()->parentWidget()->layout()->minimumSize().width());
        };
        check(700, true, true);
        int width = 700; // Where the last button has no room for its text any more, which depends on the font
        while (width > 1 && !agents->text().isEmpty()) {
            width -= 10;
            splitter->setSizes({width, 1200 - width});
            QTest::qWait(1);
        }
        check(width, true, false);
        check(1, false, false);
        QVERIFY(splitter->sizes()[0] < width);
        check(700, true, true);
    }

    // The buttons for more lines around a change. What was there does not move, unless the new lines would not be seen.
    void moreLines_data()
    {
        QTest::addColumn<int>("sides");
        QTest::addColumn<bool>("clickBefore"); // On the numbers of the other side
        QTest::newRow("one") << int(Sides::One) << false;
        QTest::newRow("joined") << int(Sides::Joined) << false;
        QTest::newRow("joined before") << int(Sides::Joined) << true;
        QTest::newRow("aligned") << int(Sides::Aligned) << false;
        QTest::newRow("aligned before") << int(Sides::Aligned) << true;
    }
    void moreLines()
    {
        QFETCH(int, sides);
        QFETCH(bool, clickBefore);
        applyTheme(false);
        TempHome home;
        TempRepo repo;
        const QByteArray before = numbered(1, 400);
        repo.write(u"src/a.txt"_s, before);
        repo.write(u"b.txt"_s, before);
        repo.commit("Start");
        const auto change = [](QByteArray text, const QList<int> &lines) {
            for (int line : lines) {
                const QByteArray number = QByteArray::number(line);
                text.replace("line " + number + '\n', "changed " + number + "\nand new\n");
            }
            return text;
        };
        repo.write(u"src/a.txt"_s, change(before, {50, 100, 121, 200, 300}));
        repo.write(u"b.txt"_s, change(before, {50, 380}));
        const QString state = home.dir.path() + u"/more.vesc_desk"_s;
        int count = 0;
        {
            Workspace window(state);
            window.setFollow(false);
            window.resize(1000, 700);
            window.show();
            Repo *one = window.addRepo(repo.path);
            QTRY_VERIFY(one->hasState());
            window.viewer()->chooseSides(Sides(sides));
            window.viewer()->open({one, u"src/a.txt"_s});
            auto *panes = window.findChild<DiffPanes *>();
            QTRY_VERIFY(panes->now()->toPlainText().contains(u"line 299"_s));
            DiffView *view = clickBefore ? panes->before() : panes->now();
            QTRY_VERIFY(view->isVisible());
            QScrollBar *bar = view->verticalScrollBar();
            auto *gutter = view->findChild<QWidget *>(u"gutter"_s);
            const auto hunkBefore = [&](int number) { // The one above this line
                int line = view->findNumberBefore(QString(), number);
                while (line >= 0 && view->lines()[line].kind != DiffLine::Hunk) {
                    line--;
                }
                return line;
            };
            const auto click = [&](int line, int place) {
                QTest::mouseClick(gutter, Qt::LeftButton, Qt::NoModifier, view->moreButton(line, place).center());
            };
            const auto topOf = [&](int number) { return qRound(view->topOf(view->findNumberBefore(QString(), number))); };
            const auto has = [&](int number) { return view->findNumberBefore(QString(), number) >= 0; };

            // Above a change in the middle of the view. All that is below stays.
            bar->setValue(view->rowOf(hunkBefore(198)) - 15);
            int line = hunkBefore(198);
            QCOMPARE(view->buttonsAt(line), std::pair(DiffView::Below, DiffView::Above));
            int top = topOf(197);
            click(line, 1);
            QTRY_VERIFY(has(196));
            QVERIFY(has(187) && !has(186)); // Not more than ten
            QCOMPARE(topOf(197), top);

            // Below the first one all that is above stays
            line = hunkBefore(98);
            bar->setValue(view->rowOf(line) - 15);
            top = topOf(53);
            click(line, 0);
            QTRY_VERIFY(has(54));
            QVERIFY(has(63) && !has(64));
            QCOMPARE(topOf(53), top);

            // At the top there is no room above, so the new lines push the others down
            line = hunkBefore(98);
            bar->setValue(view->rowOf(line));
            click(line, 1);
            QTRY_VERIFY(has(96));
            QCOMPARE(qRound(view->topOf(hunkBefore(98))), qRound(view->topOf(view->topLine())));

            // At the bottom they come up from below
            line = hunkBefore(198);
            bar->setValue(view->rowOf(line) - bar->pageStep() + 1);
            click(line, 0);
            QTRY_VERIFY(has(134));
            QVERIFY(topOf(134) + view->fontMetrics().height() <= view->viewport()->height());

            // Few lines between two changes all come at once, and then there is no hunk
            line = hunkBefore(119);
            QCOMPARE(view->buttonsAt(line), std::pair(DiffView::All, DiffView::NoMore));
            bar->setValue(view->rowOf(line) - 10);
            top = topOf(103);
            click(line, 0);
            QTRY_VERIFY(has(104));
            QVERIFY(has(117));
            QCOMPARE(topOf(103), top);
            QVERIFY(hunkBefore(119) < view->findNumberBefore(QString(), 98));

            // At the end of the file
            line = int(view->lines().size()) - 1;
            QCOMPARE(view->lines()[line].hidden, 97); // Which is known now, as all of the file was read
            QCOMPARE(view->buttonsAt(line), std::pair(DiffView::Below, DiffView::NoMore));
            bar->setValue(bar->maximum());
            click(line, 0);
            QTRY_VERIFY(has(313));

            // A click on the numbers beside the buttons selects the line, as everywhere
            line = hunkBefore(98);
            bar->setValue(view->rowOf(line) - 15);
            QTest::mouseClick(gutter, Qt::LeftButton, Qt::NoModifier, QPoint(gutter->width() - 2, view->moreButton(line, 0).center().y()));
            QVERIFY(view->textCursor().hasSelection());

            // They stay when the file changes, also when all the numbers are others
            QCOMPARE(panes->now()->hasNumber(1), false);
            repo.write(u"src/a.txt"_s, "first\n" + change(before, {50, 100, 121, 200, 300}));
            QTRY_VERIFY(panes->now()->toPlainText().contains(u"first"_s));
            QVERIFY(has(87) && has(63) && has(110) && has(134) && !has(135));
            count = view->blockCount();

            // Something else, and back
            const int place = view->rowOf(view->findNumberBefore(QString(), 90));
            bar->setValue(place);
            window.viewer()->open({one, u"b.txt"_s});
            QTRY_VERIFY(panes->now()->toPlainText().contains(u"changed 380"_s));
            QCOMPARE(view->lines().last().hidden, -1);
            window.viewer()->goBack();
            QTRY_COMPARE(view->blockCount(), count);
            QTRY_COMPARE(bar->value(), place);
            window.saveAll();
        }

        Workspace again(state);
        again.resize(1000, 700);
        again.show();
        auto *panes = again.findChild<DiffPanes *>();
        DiffView *view = clickBefore ? panes->before() : panes->now();
        QTRY_COMPARE(view->blockCount(), count);
        if (sides != int(Sides::One)) {
            return;
        }

        // In the list with all files each one has its own
        again.viewer()->open({again.model()->repos()[0], QString()});
        QTRY_VERIFY(view->findFile(u"b.txt"_s) >= 0);
        const int line = view->findNumberBefore(u"b.txt"_s, 377) - 1;
        QCOMPARE(view->lines()[line].kind, DiffLine::Hunk);
        view->setTopLine(line - 5);
        QTest::mouseClick(view->findChild<QWidget *>(u"gutter"_s), Qt::LeftButton, Qt::NoModifier, view->moreButton(line, 1).center());
        QTRY_VERIFY(view->findNumberBefore(u"b.txt"_s, 376) >= 0);
        QCOMPARE(view->findNumberBefore(u"src/a.txt"_s, 376), -1);
    }

    // Long lines of Markdown go on below, and the rest still counts lines
    void wrap()
    {
        applyTheme(false);
        TempHome home;
        TempRepo repo;
        const auto page = [](const QByteArray &word, int from, int to) {
            QByteArray text;
            for (int i = from; i <= to; i++) {
                text += "Paragraph " + QByteArray::number(i) + " " + QByteArray(word + ' ').repeated(i % 3 * 60) + "end\n\n";
            }
            return text;
        };
        const QByteArray longer = "Paragraph 31 " + QByteArray("much longer ").repeated(120) + "end\n\n";
        repo.write(u"a.md"_s, page("word", 1, 60));
        repo.write(u"a.cpp"_s, "int a; // " + QByteArray("word ").repeated(100) + "\n");
        repo.commit("Start");
        repo.write(u"a.md"_s, page("word", 1, 30) + longer + "New\n\n" + page("word", 32, 60));
        Workspace window(home.dir.path() + u"/wrap.vesc_desk"_s);
        window.setFollow(false); // It would go to what changes
        window.resize(1000, 500);
        window.show();
        Repo *one = window.addRepo(repo.path);
        QTRY_VERIFY(one->hasState());
        Viewer *viewer = window.viewer();
        auto *panes = window.findChild<DiffPanes *>();
        DiffView *now = panes->now(), *before = panes->before();
        viewer->open({one, u"a.cpp"_s, true});
        QTRY_VERIFY(shown(window).startsWith(u"int"_s));
        QVERIFY(!now->isWrapped());
        viewer->open({one, u"a.md"_s, true});
        QTRY_VERIFY(shown(window).startsWith(u"Paragraph 1 "_s));
        QVERIFY(now->isWrapped());
        for (int width = 1000; width < 1010; width++) {
            window.resize(width, 500);
            QVERIFY(!now->horizontalScrollBar()->isVisible());
        }
        window.resize(1000, 500);
        QVERIFY(now->document()->lineCount() > now->blockCount() + 100);
        const auto topText = [](DiffView *view, int line) { return view->document()->findBlockByNumber(line).text().left(12); };

        // The place is a line, also with another width, and when it is opened again
        now->setTopLine(50);
        QCOMPARE(now->topLine(), 50);
        QCOMPARE(now->visibleNumbers().first, 51);
        QVERIFY(now->visibleNumbers().second < 51 + 20);
        window.resize(780, 500);
        QTRY_COMPARE(now->topLine(), 50);
        QCOMPARE(viewer->current().top, 50);
        repo.write(u"a.md"_s, "First\n\n" + page("word", 1, 30) + longer + "New\n\n" + page("word", 32, 60));
        QTRY_VERIFY(shown(window).startsWith(u"First"_s));
        QCOMPARE(now->topLine(), 52);
        QCOMPARE(now->verticalScrollBar()->value(), now->rowOf(52));

        // Lines beside each other have as many rows
        viewer->chooseSides(Sides::Aligned);
        QTRY_VERIFY(before->isVisible());
        const auto isAligned = [&]() {
            if (now->blockCount() != before->blockCount() || now->verticalScrollBar()->value() != before->verticalScrollBar()->value()) {
                return false;
            }
            for (int i = 0; i < now->blockCount(); i++) {
                if (now->rowOf(i) != before->rowOf(i) || qRound(now->topOf(i)) != qRound(before->topOf(i))) {
                    return false;
                }
            }
            return true;
        };
        QTRY_VERIFY(isAligned());
        QVERIFY(now->toPlainText() != now->document()->toRawText() || before->document()->toRawText().contains(QChar::LineSeparator));
        window.resize(1100, 500);
        QTRY_VERIFY(isAligned());
        now->verticalScrollBar()->setValue(now->rowOf(60) + 2);
        QVERIFY(isAligned());
        window.grab();

        // The empty rows are not a part of what is selected
        before->selectAll();
        QCOMPARE(before->selectedText().count(QChar::LineSeparator), 0);
        QVERIFY(!before->selection().code.contains(QChar::LineSeparator));
        before->copy();
        QVERIFY(!QGuiApplication::clipboard()->text().contains(QChar::LineSeparator));
        QVERIFY(QGuiApplication::clipboard()->text().contains(u"end\n\nParagraph 2 word"_s));
        before->clearSelection();

        // It changes while there are some
        repo.write(u"a.md"_s, "Another\n\n" + page("word", 1, 30) + longer + "New\n\n" + page("word", 32, 60));
        QTRY_VERIFY(shown(window).startsWith(u"Another"_s));
        QTRY_VERIFY(isAligned());

        // Joined, the same paragraph is at the same height
        viewer->chooseSides(Sides::Joined);
        QTRY_VERIFY(now->blockCount() != before->blockCount());
        QVERIFY(!before->document()->toRawText().contains(QChar::LineSeparator));
        const auto lineOf = [&](DiffView *view, const QString &text) {
            for (int i = 0; i < view->blockCount(); i++) {
                if (topText(view, i) == text) {
                    return i;
                }
            }
            return -1;
        };
        const int left = lineOf(before, u"Paragraph 45"_s), right = lineOf(now, u"Paragraph 45"_s);
        QVERIFY(left > 0 && right > left);
        now->setTopLine(right - 4);
        QVERIFY(std::abs(now->topOf(right) - before->topOf(left)) < 2 * now->fontMetrics().lineSpacing());
        now->verticalScrollBar()->setValue(now->verticalScrollBar()->maximum());
        QCOMPARE(before->verticalScrollBar()->value(), before->verticalScrollBar()->maximum());
        window.grab();
    }

    // All files in their folders, also those that did not change
    void files()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"src/ui/window.cpp"_s, "int window;\n");
        repo.write(u"src/ui/Button.cpp"_s, "int button;\n");
        repo.write(u"src/main.cpp"_s, "int main;\n");
        repo.write(u"doc/a.md"_s, "# A\n");
        repo.write(u"README.md"_s, "# Read\n");
        repo.write(u".gitignore"_s, "build/\n");
        repo.commit("Start");
        repo.write(u"build/out.txt"_s, "ignored\n");
        repo.write(u"src/main.cpp"_s, "int main;\nint more;\n");
        repo.write(u"src/new.cpp"_s, "int added;\n");
        const QString settings = home.dir.path() + u"/files.vesc_desk"_s;
        const auto treeOf = [](Workspace &window) { return window.findChild<FilesPanel *>()->findChild<RepoTree *>(); };
        const auto rows = [](RepoTree *tree) { // Those that can be seen
            QStringList names;
            for (QModelIndex index = tree->model()->index(0, 0); index.isValid(); index = tree->indexBelow(index)) {
                names.append(index.data().toString());
            }
            return names.join(u' ');
        };
        const auto click = [](RepoTree *tree, const QString &name) {
            const auto found = tree->model()->match(tree->model()->index(0, 0), Qt::DisplayRole, name, 1, Qt::MatchExactly | Qt::MatchRecursive);
            QVERIFY2(!found.isEmpty(), qPrintable(name));
            QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualRect(found[0]).center());
        };
        {
            Workspace window(settings);
            window.resize(900, 600);
            QAbstractItemModelTester tester(treeOf(window)->model());
            window.show();
            Repo *one = window.addRepo(repo.path);
            QTRY_VERIFY(one->hasState());
            window.showChanges(one, u"src/main.cpp"_s);

            // It goes to the file that is open
            window.showList(Workspace::Files);
            QVERIFY(!window.follow());
            RepoTree *tree = treeOf(window);
            QTRY_COMPARE(rows(tree), u"repo doc src ui main.cpp new.cpp .gitignore README.md"_s);
            QTRY_COMPARE(tree->currentIndex().data().toString(), u"main.cpp"_s);
            const auto *model = static_cast<const FilesModel *>(tree->model());
            QCOMPARE(model->node(model->find(one, u"src"_s))->added, 2);
            QCOMPARE(model->node(model->find(one, u"src/main.cpp"_s))->status, 'M');
            QCOMPARE(model->node(model->find(one, u"src/new.cpp"_s))->status, '?');
            QCOMPARE(model->node(model->find(one, u"README.md"_s))->status, 0);

            // A click opens a folder or the whole file
            click(tree, u"ui"_s);
            QCOMPARE(rows(tree), u"repo doc src ui Button.cpp window.cpp main.cpp new.cpp .gitignore README.md"_s);
            click(tree, u"window.cpp"_s);
            QTRY_COMPARE(shown(window), u"int window;"_s);
            QVERIFY(window.viewer()->current().wholeFile);
            QCOMPARE(window.viewer()->keptTabs().size(), 0);
            window.grab();

            // The changes of the marked file are shown, and a click goes to all of it again
            click(tree, u"main.cpp"_s);
            window.viewer()->toggleWholeFile();
            QVERIFY(!window.viewer()->current().wholeFile);
            click(tree, u"main.cpp"_s);
            QVERIFY(window.viewer()->current().wholeFile);

            // Files come and go, and what the user closed stays closed
            click(tree, u"src"_s);
            repo.write(u"doc/b/c.md"_s, "# C\n");
            QTRY_VERIFY(model->find(one, u"doc/b/c.md"_s).isValid());
            QCOMPARE(rows(tree), u"repo doc src .gitignore README.md"_s);
            QFile::remove(repo.path + u"/README.md"_s);
            QTRY_VERIFY(!model->find(one, u"README.md"_s).isValid());
            QFile::remove(repo.path + u"/doc/b/c.md"_s);
            QTRY_VERIFY(!model->find(one, u"doc/b"_s).isValid());

            // A file from somewhere else is shown in its folder
            window.viewer()->open({one, u"src/ui/Button.cpp"_s, true});
            QCOMPARE(tree->currentIndex().data().toString(), u"Button.cpp"_s);
            QVERIFY(tree->isExpanded(model->find(one, u"src/ui"_s)));

            // Only one folder
            QMenu folders;
            for (const auto &[folder, changed] : {std::pair(u"b"_s, 5), std::pair(u"A"_s, 1), std::pair(u"c"_s, 9)}) {
                repo.write(folder + u"/x.txt"_s, "x\n");
                QFile file(repo.path + u'/' + folder + u"/x.txt"_s);
                QVERIFY(file.open(QIODevice::ReadWrite) && file.setFileTime(QDateTime::currentDateTime().addSecs(changed - 20), QFileDevice::FileModificationTime));
            }
            const auto listed = [&]() {
                folders.clear();
                window.viewer()->addFolders(&folders, one);
                QStringList names;
                for (const QAction *action : folders.actions()) {
                    names.append(action->text().section(u'\t', 0, 0));
                }
                return names;
            };
            QTRY_VERIFY(listed().contains(u"A"_s) && listed().contains(u"b"_s) && listed().contains(u"c"_s));
            QStringList sorted = listed().sliced(1);
            sorted.sort(Qt::CaseInsensitive);
            QCOMPARE(listed(), QStringList(u"All Folders"_s) + sorted);
            for (const QString &folder : {u"A"_s, u"b"_s, u"c"_s}) {
                QVERIFY(QDir(repo.path + u'/' + folder).removeRecursively());
                QTRY_VERIFY(!listed().contains(folder));
            }
            window.viewer()->setFolder(one, u"src/ui"_s);
            QTRY_COMPARE(rows(tree), u"repo src ui Button.cpp window.cpp"_s);
            window.viewer()->setFolder(one, QString());
            QTRY_COMPARE(rows(tree), u"repo doc src ui Button.cpp window.cpp main.cpp new.cpp .gitignore"_s);
            click(tree, u"doc"_s);

            // What git ignores only when it is asked for
            const auto menuAction = [&window](const QString &name) {
                const auto actions = window.findChildren<QAction *>();
                const auto found = std::find_if(actions.cbegin(), actions.cend(), [&](const QAction *action) { return action->text() == name; });
                return found == actions.cend() ? nullptr : *found;
            };
            const auto toggleIgnored = [&]() {
                for (QPushButton *button : window.findChildren<QPushButton *>()) {
                    if (button->accessibleName() == u"View"_s) {
                        button->click();
                    }
                }
                QTRY_VERIFY(QApplication::activePopupWidget());
                menuAction(u"Also Those That Git Ignores"_s)->trigger();
                QApplication::activePopupWidget()->close();
            };
            repo.write(u"src/build/x.o"_s, "ignored\n");
            toggleIgnored();
            QTRY_COMPARE(rows(tree), u"repo build doc a.md src build ui Button.cpp window.cpp main.cpp new.cpp .gitignore"_s);
            QCOMPARE(model->node(model->find(one, u"build"_s))->status, '!');
            QCOMPARE(model->node(model->find(one, u"src"_s))->status, 0);
            QCOMPARE(model->node(model->find(one, u"src/build/x.o"_s))->status, '!');
            click(tree, u"build"_s);
            click(tree, u"out.txt"_s);
            QTRY_COMPARE(shown(window), u"ignored"_s);
            window.grab();
            repo.write(u"build/later.txt"_s, "ignored\n");
            click(tree, u"build"_s);
            QVERIFY(!model->find(one, u"build/later.txt"_s).isValid()); // Nothing tells
            click(tree, u"build"_s);
            QTRY_VERIFY(model->find(one, u"build/later.txt"_s).isValid());
            window.viewer()->setFolder(one, u"src"_s);
            QTRY_VERIFY(!model->find(one, u"build"_s).isValid());
            QVERIFY(model->find(one, u"src/build/x.o"_s).isValid());
            window.viewer()->setFolder(one, QString());
            QTRY_VERIFY(model->find(one, u"build"_s).isValid());
            click(tree, u"doc"_s);
            toggleIgnored();
            QTRY_VERIFY(!model->find(one, u"build"_s).isValid());
            window.viewer()->open({one, u"src/ui/Button.cpp"_s, true});

#ifdef HAS_TERMINAL
            // A terminal in a folder, and in that of a file
            for (const auto &[path, isFolder, folder] : {std::tuple(u"src/ui"_s, true, u"src/ui"_s), std::tuple(u"doc/a.md"_s, false, u"doc"_s)}) {
                emit window.findChild<FilesPanel *>()->menuWanted(one, path, isFolder, QPoint());
                QTRY_VERIFY(QApplication::activePopupWidget());
                menuAction(u"Open Terminal Here"_s)->trigger();
                QApplication::activePopupWidget()->close();
                auto *terminal = qobject_cast<Terminal *>(window.terminals()->findChild<QStackedWidget *>()->currentWidget());
                QTRY_VERIFY(terminal && terminal->isVisible() && !terminal->text().trimmed().isEmpty()); // The prompt
                QTest::keyClicks(terminal, u"pwd\r"_s);
                QTRY_VERIFY2(terminal->text().contains(repo.path + u'/' + folder + u'\n'), qPrintable(terminal->text()));
            }
            window.terminals()->setOpen(false);
#endif

            // Another repository, and the first one goes
            TempRepo other(u"other"_s);
            other.write(u"b.txt"_s, "b\n");
            window.addRepo(other.path);
            QTRY_VERIFY(rows(tree).endsWith(u".gitignore other"_s));
            window.showList(Workspace::Changes);
            QVERIFY(!tree->isVisible());
            QVERIFY(window.findChild<QTreeView *>()->isVisible());
            window.showList(Workspace::Files);
            window.saveAll();
        }
        // After a restart
        Workspace window(settings);
        window.show();
        QCOMPARE(window.list(), Workspace::Files);
        QTRY_VERIFY(rows(treeOf(window)).startsWith(u"repo doc a.md src ui Button.cpp window.cpp main.cpp"_s));
        QTRY_COMPARE(treeOf(window)->currentIndex().data().toString(), u"Button.cpp"_s);
    }

    // The sets on the Home tab open with the keyboard too
    void startWithKeys()
    {
        TempHome home;
        QTemporaryDir dir;
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        QFile file(dir.filePath(u"set.md"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("# A Set\n\n- [a](" + repo.path.toUtf8() + "): One\n");
        file.close();
        const QString before = QDir::currentPath();
        QVERIFY(QDir::setCurrent(dir.path())); // It looks around the working folder
        StartPage page;
        QDir::setCurrent(before);
        page.find();
        page.show();
        QTRY_COMPARE(page.sets().size(), 1);
        QString chosen;
        connect(&page, &StartPage::chosen, &page, [&](const QString &path) { chosen = path; });
        auto *list = page.findChild<QListWidget *>();
        page.activateWindow();
        list->setFocus();
        QTRY_VERIFY(list->hasFocus());
        list->setCurrentRow(0);
        QTest::keyClick(list, Qt::Key_Return);
        QCOMPARE(QFileInfo(chosen).fileName(), u"set.md"_s);
    }

    // The wheel scrolls the sets from beside them too
    void scrollStart()
    {
        TempHome home;
        QTemporaryDir dir;
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        for (int i = 0; i < 40; i++) {
            QFile file(dir.filePath(u"set%1.md"_s.arg(i)));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("# A Set\n\n- [a](" + repo.path.toUtf8() + "): One\n");
        }
        const QString before = QDir::currentPath();
        QVERIFY(QDir::setCurrent(dir.path())); // It looks around the working folder
        StartPage page;
        QDir::setCurrent(before);
        page.resize(2600, 600);
        page.find();
        page.show();
        const QScrollBar *bar = page.findChild<QListWidget *>()->verticalScrollBar();
        QTRY_VERIFY(bar->maximum() > 0);
        QTest::wheelEvent(page.windowHandle(), QPointF(50, 300), QPoint(0, -120));
        QTRY_VERIFY(bar->value() > 0);
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
