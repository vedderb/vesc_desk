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

#include "browsedialog.h"
#include "mainwindow.h"
#include "pagetab.h"
#include "remotetab.h"
#include "tabbar.h"
#include "temprepo.h"
#include "terminal.h"
#include "terminalpanel.h"
#include "twowindows.h"
#include "workspace.h"
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>

using namespace Qt::StringLiterals;

// The tabs of the other computer are closed, moved, named and added as those of the window
class TestRemoteTabs : public QObject, private TwoWindows
{
    Q_OBJECT

    std::unique_ptr<TempRepo> mFirst, mSecond, mThird;

    TabBar *tabs() const { return mTab->findChild<TabBar *>(u"places"_s); }
    static QStringList names(const QTabBar *tabs)
    {
        QStringList names;
        for (int i = 0; i < tabs->count(); i++) {
            names.append(tabs->tabText(i));
        }
        return names;
    }
    QStringList namesHere() const { return names(mMain->findChild<TabBar *>(u"workspaces"_s)).mid(1); }
    static QStringList list(const BrowseDialog *dialog)
    {
        QStringList names;
        const auto *list = dialog->findChild<QListWidget *>();
        for (int i = 0; i < list->count(); i++) {
            names.append(list->item(i)->text());
        }
        return names;
    }
    static void pick(const BrowseDialog *dialog, const QString &name)
    {
        auto *list = dialog->findChild<QListWidget *>();
        list->setCurrentItem(list->findItems(name, Qt::MatchExactly).value(0));
    }
    static void press(const QWidget *dialog, const QString &text)
    {
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
            if (button->text() == text) {
                button->click();
                return;
            }
        }
        QFAIL("There is no such button");
    }
    BrowseDialog *addNew() // From the menu beside the tabs
    {
        const QList<QToolButton *> buttons = mTab->findChildren<QToolButton *>(u"addTab"_s);
        buttons[0]->click();
        for (QAbstractButton *row : mTab->findChildren<QAbstractButton *>()) {
            if (row->inherits("MenuRow") && row->isVisible() && row->accessibleName().startsWith("Repository, Folder"_L1)) {
                row->click();
                break;
            }
        }
        QTest::qWait(50);
        return mTab->findChild<BrowseDialog *>();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(prepare());
        for (auto [repo, name] : {std::pair(&mFirst, u"first"_s), {&mSecond, u"second"_s}, {&mThird, u"third"_s}}) {
            *repo = std::make_unique<TempRepo>(name);
            (*repo)->write(u"a.txt"_s, "a\n");
            (*repo)->write(u"notes.md"_s, "# Notes\n");
            (*repo)->commit("Start");
        }
        openHere({mFirst->path});
        openThere();
        QTRY_VERIFY(there() && there()->model()->repos().size() == 1);
    }
    void cleanupTestCase()
    {
        closeBoth();
    }

    void browse()
    {
        BrowseDialog *dialog = addNew();
        QVERIFY(dialog);
        QTRY_COMPARE(dialog->path(), QDir(mDir.path()).path()); // The home folder
        dialog->go(QFileInfo(mSecond->path).path());
        QTRY_VERIFY(list(dialog).contains(QFileInfo(mSecond->path).fileName()));
        QVERIFY(!list(dialog).contains(u".git"_s));
        pick(dialog, QFileInfo(mSecond->path).fileName());
        QCOMPARE(dialog->path(), mSecond->path);
        emit dialog->findChild<QListWidget *>()->itemActivated(dialog->findChild<QListWidget *>()->currentItem());
        QTRY_VERIFY(list(dialog).contains(u"notes.md"_s));
        QCOMPARE(dialog->path(), mSecond->path);
        QVERIFY(!list(dialog).contains(u"a.txt"_s)); // It could not be opened
        dialog->go(u"/no/such"_s);
        const auto *hint = dialog->findChild<QLabel *>(u"hint"_s);
        QTRY_VERIFY(hint->text().contains(u"There is no folder /no/such"_s));
        QCOMPARE(dialog->path(), mSecond->path);
        QTest::keyClick(dialog, Qt::Key_Up, Qt::AltModifier); // Where it was before is selected
        QTRY_COMPARE(dialog->findChild<QLineEdit *>()->text(), QFileInfo(mSecond->path).path());
        QCOMPARE(dialog->path(), mSecond->path);
        press(dialog, u"Add"_s);
        QTRY_COMPARE(tabs()->count(), 2);
        QTRY_VERIFY(there() && there()->model()->repos().size() == 1 && there()->model()->repos()[0]->path() == mSecond->path);
        QTRY_COMPARE(mMain->workspaces()[1]->model()->repos().size(), 1);
        QCOMPARE(mMain->currentTab(), here()); // Each window has its own one in front
        QTRY_VERIFY(!mTab->findChild<BrowseDialog *>());

        // A page, where the user was the last time
        dialog = addNew();
        QTRY_VERIFY(list(dialog).contains(QFileInfo(mSecond->path).fileName()));
        dialog->go(mSecond->path);
        QTRY_VERIFY(list(dialog).contains(u"notes.md"_s));
        pick(dialog, u"notes.md"_s);
        press(dialog, u"Add"_s);
        QTRY_VERIFY(mTab->page());
        QCOMPARE(mTab->page()->path(), mSecond->path + u"/notes.md"_s);
    }

    // The button above the list of repositories
    void addToTab()
    {
        tabs()->setCurrentIndex(1);
        QTRY_VERIFY(there() && there()->isVisible());
        press(there(), u"Add…"_s);
        QTRY_VERIFY(there()->findChild<BrowseDialog *>());
        auto *dialog = there()->findChild<BrowseDialog *>();
        QTRY_COMPARE(dialog->path(), QFileInfo(mSecond->path).path()); // Beside the last one
        dialog->go(mThird->path);
        QTRY_COMPARE(dialog->path(), mThird->path);
        press(dialog, u"Add"_s);
        QTRY_COMPARE(there()->model()->repos().size(), 2);
        QTRY_COMPARE(mMain->workspaces()[1]->model()->repos().size(), 2);
        QCOMPARE(tabs()->count(), 3);
    }

    // Without Enter, and when the connection is lost while the dialog is open
    void writePath()
    {
        BrowseDialog *dialog = addNew();
        QVERIFY(dialog);
        QTRY_VERIFY(!list(dialog).isEmpty());
        auto *path = dialog->findChild<QLineEdit *>();
        path->setText(mFirst->path + u"/none"_s);
        press(dialog, u"Add"_s);
        QTRY_VERIFY(dialog->findChild<QLabel *>(u"hint"_s)->text().contains(u"There is no folder"_s));
        QVERIFY(dialog->isVisible());
        path->setText(mFirst->path);
        press(dialog, u"Add"_s);
        QTRY_COMPARE(mTab->workspace() ? mTab->workspace()->model()->repos().value(0)->path() : QString(), mFirst->path); // It is open already
        QCOMPARE(tabs()->count(), 3);

        press(there(), u"Add…"_s);
        QTRY_VERIFY(there()->findChild<BrowseDialog *>());
        const QPointer<BrowseDialog> other = there()->findChild<BrowseDialog *>();
        cut();
        QTRY_VERIFY(!mTab->isConnected());
        QVERIFY(!there()->isEnabled() && other->isEnabled());
        press(other, u"Cancel"_s);
        QTRY_VERIFY(!other);
        QTRY_VERIFY(mTab->isConnected() && there()->isEnabled());
    }

    // The tabs are moved from the other computer while the user is asked at this one
    void moveWhileAsked()
    {
        Workspace *work = mMain->workspaces()[0];
        const QStringList before = namesHere();
        emit there()->terminalWanted(mFirst->path);
        QTRY_VERIFY(mTab->current() && mTab->current()->text().contains(u'$'));
        emit mTab->current()->typed("sleep 100\r");
        QTRY_VERIFY(!work->endQuestion().isEmpty());
        QTimer::singleShot(100, this, [&]() {
            QTRY_VERIFY(qobject_cast<QMessageBox *>(QApplication::activeModalWidget()));
            tabs()->moveTab(0, 2);
            emit tabs()->dropped();
            QTRY_COMPARE(namesHere().last(), before[0]);
            qobject_cast<QMessageBox *>(QApplication::activeModalWidget())->button(QMessageBox::Yes)->click();
        });
        mMain->closeTab(1);
        QCOMPARE(namesHere(), before.mid(1));
        mMain->openFolders({mFirst->path}, false);
        mMain->moveTab(mMain->workspaces().last(), mMain->tabs()[0]);
        QTRY_COMPARE(names(tabs()), before);
        QTRY_VERIFY(there() && there()->isEnabled());
        QTRY_COMPARE(mMain->workspaces()[0]->model()->repos().size(), 1);
        tabs()->setCurrentIndex(0);
        QTRY_VERIFY(there() && there()->model()->repos().size() == 1);
    }

    void move()
    {
        const QStringList before = names(tabs());
        QCOMPARE(before.size(), 3);
        QCOMPARE(namesHere(), before);
        tabs()->moveTab(2, 0);
        emit tabs()->dropped();
        QTRY_COMPARE(namesHere(), QStringList({before[2], before[0], before[1]}));
        QTest::qWait(400);
        QCOMPARE(names(tabs()), namesHere());
        tabs()->moveTab(0, 1);
        emit tabs()->dropped();
        QTRY_COMPARE(namesHere(), QStringList({before[0], before[2], before[1]}));

        // And there from here
        mMain->findChild<TabBar *>(u"workspaces"_s)->moveTab(2, 3);
        QTRY_COMPARE(names(tabs()), before);
    }

    void rename()
    {
        auto rename = [this](const QString &name) {
            emit tabs()->customContextMenuRequested(tabs()->tabRect(0).center());
            for (QMenu *menu : mTab->findChildren<QMenu *>()) {
                for (QAction *action : menu->actions()) {
                    if (menu->isVisible() && action->text() == "Rename"_L1) {
                        menu->close(); // As with a click
                        action->trigger();
                    }
                }
            }
            auto *editor = mTab->window()->findChild<QLineEdit *>(u"tabName"_s);
            QVERIFY(editor && editor->isVisible());
            editor->setText(name);
            QTest::keyClick(editor, Qt::Key_Return);
        };
        rename(u"My name"_s);
        QTRY_COMPARE(namesHere()[0], u"My name"_s);
        QTRY_COMPARE(names(tabs())[0], u"My name"_s);
        QTRY_VERIFY(!mTab->window()->findChild<QLineEdit *>(u"tabName"_s));
        rename(QString());
        QTRY_COMPARE(names(tabs())[0], QFileInfo(mFirst->path).fileName());
    }

    void close()
    {
        tabs()->setCurrentIndex(1);
        QTRY_VERIFY(there());
        Workspace *work = mMain->workspaces()[1];
        work->terminals()->sharedFor(mSecond->path, {});
        emit there()->terminalWanted(mSecond->path);
        QTRY_VERIFY(mTab->current() && mTab->current()->text().contains(u'$'));
        emit mTab->current()->typed("sleep 100\r");
        QTRY_VERIFY(!work->endQuestion().isEmpty());

        QString asked;
        auto answer = [&](QMessageBox::StandardButton button) {
            QTRY_VERIFY(qobject_cast<QMessageBox *>(QApplication::activeModalWidget()));
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            asked = box->text();
            box->button(button)->click();
        };
        // What happens there goes on to come while it is asked
        QTimer::singleShot(100, this, [&]() {
            QTRY_VERIFY(QApplication::activeModalWidget());
            mMain->workspaces()[0]->rename(u"Meanwhile"_s);
            QTRY_COMPARE(names(tabs())[0], u"Meanwhile"_s);
            answer(QMessageBox::No);
        });
        emit tabs()->tabCloseRequested(1);
        QTRY_VERIFY(asked.contains(u"sleep"_s));
        QTest::qWait(400);
        QCOMPARE(tabs()->count(), 3);
        QTimer::singleShot(100, this, [&]() { answer(QMessageBox::Yes); });
        emit tabs()->tabCloseRequested(1);
        QTRY_COMPARE(tabs()->count(), 2);
        QCOMPARE(mMain->workspaces().size(), 1);

        // Without anything that runs it is just closed, also the last one
        emit tabs()->tabCloseRequested(1);
        QTRY_COMPARE(tabs()->count(), 1);
        emit tabs()->tabCloseRequested(0);
        QTRY_COMPARE(tabs()->count(), 0);
        QVERIFY(!mTab->front());
        BrowseDialog *dialog = addNew();
        QVERIFY(dialog);
        dialog->go(mFirst->path);
        QTRY_COMPARE(dialog->path(), mFirst->path);
        press(dialog, u"Add"_s);
        QTRY_VERIFY(there() && there()->model()->repos().size() == 1);
    }
};

QTEST_MAIN(TestRemoteTabs)
#include "test_remotetabs.moc"
