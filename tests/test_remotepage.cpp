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
#include "config.h"
#include "mainwindow.h"
#include "markdownedit.h"
#include "pagetab.h"
#include "pageview.h"
#include "remotetab.h"
#include "repomodel.h"
#include "reviewpanel.h"
#include "tabbar.h"
#include "temprepo.h"
#include "twowindows.h"
#include "viewer.h"
#include "workspace.h"
#include <QImage>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>

using namespace Qt::StringLiterals;

// The pages in the window on another computer
class TestRemotePage : public QObject, private TwoWindows
{
    Q_OBJECT

    std::unique_ptr<TempRepo> mRepo;

    PageTab *pageHere(int index = 0) const
    {
        QList<PageTab *> pages;
        for (Tab *tab : mMain->tabs()) {
            if (auto *page = qobject_cast<PageTab *>(tab)) {
                pages.append(page);
            }
        }
        return pages.value(index);
    }
    PageTab *pageThere() const { return mTab->page(); }
    TabBar *tabs() const { return mTab->findChild<TabBar *>(); }
    QByteArray file(const QString &name = u"doc/page.md"_s) const
    {
        QFile file(mRepo->path + u'/' + name);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static QString bar(const PageTab *page) // What it says above the page
    {
        const auto *bar = page->findChild<QWidget *>(u"asked"_s);
        return bar->isHidden() ? QString() : bar->findChild<QLabel *>()->text();
    }
    static QPushButton *button(const QWidget *parent, const QString &text)
    {
        for (QPushButton *one : parent->findChildren<QPushButton *>()) {
            if (one->text() == text && !one->isHidden()) {
                return one;
            }
        }
        return nullptr;
    }
    static void type(PageTab *page, const QString &text)
    {
        QTextCursor cursor = page->edit()->textCursor();
        cursor.movePosition(QTextCursor::Start);
        page->edit()->setTextCursor(cursor);
        QTest::keyClicks(page->edit(), text);
    }
    static void answer(QMessageBox::StandardButton button)
    {
        QTimer::singleShot(200, qApp, [button]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(button)->click();
        });
    }

private slots:
    void initTestCase()
    {
        QVERIFY(prepare());
        mRepo = std::make_unique<TempRepo>(u"first"_s);
        QByteArray page = "# Page\n\n![A picture](blue.png)\n\n[Other](other.md#end) [Program](run.sh) [Gone](gone.md)\n\n";
        for (int i = 1; i <= 200; i++) {
            page += "Paragraph " + QByteArray::number(i) + "\n\n";
        }
        mRepo->write(u"doc/page.md"_s, page);
        QByteArray other = "# Other\n\n";
        for (int i = 1; i <= 200; i++) {
            other += "Other paragraph " + QByteArray::number(i) + "\n\n";
        }
        mRepo->write(u"doc/other.md"_s, other + "## End\n\nLast\n");
        mRepo->write(u"doc/run.sh"_s, "#!/bin/sh\n");
        QImage picture(60, 30, QImage::Format_RGB32);
        picture.fill(Qt::blue);
        QVERIFY(picture.save(mRepo->path + u"/doc/blue.png"_s));
        mRepo->commit("Start");
        openHere({mRepo->path});
        openThere();
        QTRY_VERIFY(there() && there()->model()->repos().size() == 1 && there()->model()->repos()[0]->hasState());
    }
    void cleanupTestCase()
    {
        closeBoth();
    }

    // From a file in the other window. It is a tab in both of them, but only comes to the front where the user asked for it.
    void open()
    {
        act(there());
        there()->viewer()->open({there()->model()->repos()[0], u"doc/page.md"_s, true}, Viewer::Keep);
        QPushButton *open = nullptr;
        for (auto *one : there()->viewer()->findChildren<QAbstractButton *>()) {
            if (one->text() == "Page"_L1 || one->toolTip().contains(u"page"_s, Qt::CaseInsensitive)) {
                open = qobject_cast<QPushButton *>(one) && !one->isHidden() ? qobject_cast<QPushButton *>(one) : open;
            }
        }
        QTRY_VERIFY(open && open->isVisible());
        open->click();
        QTRY_VERIFY(pageThere() && pageThere()->isVisible());
        QVERIFY(pageHere());
        QCOMPARE(mMain->currentTab(), here());
        QCOMPARE(pageThere()->path(), mRepo->path + u"/doc/page.md"_s);
        QCOMPARE(pageThere()->edit()->text().toUtf8(), file());
        QVERIFY(pageThere()->view()->toPlainText().contains(u"Paragraph 200"_s));
        QCOMPARE(tabs()->count(), 2);
        QCOMPARE(tabs()->tabText(1), u"page.md"_s);
    }

    void picture()
    {
        const auto isBlue = [this]() {
            const QImage shown = pageThere()->view()->viewport()->grab().toImage();
            for (int y = 0; y < shown.height(); y++) {
                for (int x = 0; x < shown.width(); x += 4) {
                    if (shown.pixelColor(x, y) == Qt::blue) {
                        return true;
                    }
                }
            }
            return false;
        };
        QTRY_VERIFY(isBlue());
    }

    void write()
    {
        pageThere()->setMode(PageTab::Both);
        QCOMPARE(pageHere()->mode(), PageTab::Read); // Each has its own
        type(pageThere(), u"Hello "_s);
        QTRY_VERIFY(pageHere()->edit()->text().startsWith(u"Hello # Page"_s));
        QVERIFY(pageHere()->isChanged());
        QVERIFY(!file().startsWith("Hello"));
        QTRY_COMPARE(tabs()->tabText(1), u"page.md *"_s);

        // And on in the other one
        mMain->setCurrent(pageHere());
        pageHere()->setMode(PageTab::Edit);
        QTest::qWait(300);
        type(pageHere(), u"More "_s);
        QTRY_VERIFY(pageThere()->edit()->text().startsWith(u"More Hello # Page"_s));

        QTest::mouseClick(button(pageThere(), u"Save"_s), Qt::LeftButton);
        QTRY_VERIFY(file().startsWith("More Hello # Page"));
        QTRY_VERIFY(!pageThere()->isChanged() && !pageHere()->isChanged());
        QTRY_COMPARE(tabs()->tabText(1), u"page.md"_s);

        // What was written just before it is saved too
        type(pageThere(), u"X"_s);
        pageThere()->save();
        QTRY_VERIFY(file().startsWith("XMore Hello # Page"));
        QTRY_VERIFY(!pageThere()->isChanged());
        QVERIFY(bar(pageThere()).isEmpty());
    }

    // The user goes on typing while the other one answers with something else that changed
    void typedMeanwhile()
    {
        const QString before = pageThere()->edit()->text();
        QString typed;
        QTextCursor start = pageThere()->edit()->textCursor();
        start.movePosition(QTextCursor::Start);
        pageThere()->edit()->setTextCursor(start);
        for (int i = 0; i < 60; i++) {
            typed += QChar(u'a' + i % 26);
            QTest::keyClicks(pageThere()->edit(), typed.right(1));
            if (i % 2) {
                pageHere()->showLine(10 + i); // Which it only says together with something else
                pageHere()->saveAll();
            }
            QTest::qWait(17 + i % 7 * 15);
        }
        QTRY_VERIFY(pageHere()->edit()->text() == typed + before);
        QCOMPARE(pageThere()->edit()->text().left(70), (typed + before).left(70));
        for (int i = 0; i < 60; i++) {
            QTest::keyClick(pageThere()->edit(), Qt::Key_Backspace);
        }
        QTRY_VERIFY(pageHere()->edit()->text() == before);
        pageThere()->save();
        QTRY_VERIFY(!pageHere()->isChanged() && !pageThere()->isChanged());
    }

    // It got there, but the answer did not come back before the connection was lost
    void lostAnswer()
    {
        auto state = [](const QString &text) { return QVariantMap{{u"page/path"_s, u"/a.md"_s}, {u"page/disk"_s, "a"_ba}, {u"page/text"_s, text}, {u"drafts/1"_s, text}}; };
        SharedPeer peer;
        peer.pack(u"tab"_s, state(u"one"_s));
        peer.wasTaken(1);
        peer.pack(u"tab"_s, state(u"one two"_s));
        peer.startAgain();
        QCOMPARE(peer.merge(1, state(u"one two"_s), state(u"one two three"_s)), state(u"one two three"_s));
        QCOMPARE(peer.merge(2, state(u"other"_s), state(u"one two three"_s)), state(u"other"_s));
    }

    // It opens where it was, also when it is not in front at once
    void placeAfterRestart()
    {
        const QString file = PageTab::newState(mRepo->path + u"/doc/page.md"_s);
        double line = 0;
        {
            PageTab page(file);
            page.resize(700, 400);
            page.show();
            QTest::qWait(100);
            page.showLine(50);
            QTest::qWait(50);
            line = page.line();
            QVERIFY(line > 30);
            page.saveAll();
        }
        for (int i = 0; i < 2; i++) {
            PageTab page(file);
            page.resize(700, 400);
            QTest::qWait(50);
            page.show();
            QTest::qWait(100);
            QVERIFY2(qAbs(page.line() - line) < 2, qPrintable(QString::number(page.line())));
            page.saveAll();
        }
        QFile::remove(file);
        mTab->activateWindow();
        QTRY_VERIFY(mTab->isActiveWindow());
    }

    void quiet()
    {
        QTest::qWait(400);
        QSignalSpy hereSpy(pageHere(), &Tab::stateChanged), thereSpy(pageThere(), &Tab::stateChanged);
        QTest::qWait(1000);
        QCOMPARE(hereSpy.count(), 0);
        QCOMPARE(thereSpy.count(), 0);
        QCOMPARE(pageHere()->alwaysTold(pageHere()->shared()), pageThere()->alwaysTold(pageThere()->shared()));
    }

    void scroll()
    {
        QTest::mouseClick(pageThere()->view()->viewport(), Qt::LeftButton);
        pageThere()->view()->verticalScrollBar()->setValue(900);
        QVERIFY(pageThere()->line() > 20);
        QTRY_VERIFY(qAbs(pageHere()->line() - pageThere()->line()) < 2);
        QTest::qWait(300);
        QTest::mouseClick(pageHere()->edit()->viewport(), Qt::LeftButton);
        pageHere()->showLine(100);
        emit pageHere()->stateChanged();
        QTRY_VERIFY(qAbs(pageThere()->line() - 100) < 2);
    }

    // An agent writes the file
    void changedThere()
    {
        QByteArray text = file();
        mRepo->write(u"doc/page.md"_s, text.replace("Paragraph 60\n", "Paragraph sixty\n"));
        QTRY_VERIFY(pageThere()->edit()->text().contains(u"Paragraph sixty"_s));
        QTRY_VERIFY(!pageThere()->view()->extraSelections().isEmpty()); // It is pointed out
        QVERIFY(!pageThere()->findChild<QWidget *>(u"changedPlaces"_s)->isHidden());
        QVERIFY(!pageHere()->findChild<QWidget *>(u"changedPlaces"_s)->isHidden());
        QVERIFY(qAbs(pageThere()->line() - 100) < 2);

        // While something is not saved
        type(pageThere(), u"Mine "_s);
        QTRY_VERIFY(pageHere()->edit()->text().startsWith(u"Mine "_s));
        mRepo->write(u"doc/page.md"_s, "Theirs\n" + file());
        QTRY_VERIFY(bar(pageThere()).startsWith("Another program changed"_L1));
        QVERIFY(pageThere()->edit()->text().startsWith(u"Mine "_s));
        pageThere()->save();
        QTest::qWait(400);
        QVERIFY(file().startsWith("Theirs"));
        QTest::mouseClick(button(pageThere(), u"Keep Mine"_s), Qt::LeftButton);
        QTRY_VERIFY(bar(pageThere()).isEmpty());
        QVERIFY(bar(pageHere()).isEmpty());
        pageThere()->save();
        QTRY_VERIFY(file().startsWith("Mine "));

        type(pageThere(), u"Not this "_s);
        QTRY_VERIFY(pageHere()->isChanged());
        mRepo->write(u"doc/page.md"_s, "New " + file());
        QTRY_VERIFY(button(pageThere(), u"Load the File"_s));
        QTest::mouseClick(button(pageThere(), u"Load the File"_s), Qt::LeftButton);
        QTRY_VERIFY(pageThere()->edit()->text().startsWith(u"New Mine "_s));
        QVERIFY(!pageThere()->isChanged());

        // At the same time, before the window here knows what was typed
        const QByteArray before = file();
        type(pageThere(), u"Fast "_s);
        QFile now(mRepo->path + u"/doc/page.md"_s);
        QVERIFY(now.open(QIODevice::WriteOnly) && now.write("Agent " + before) > 0);
        now.close();
        pageHere()->refresh();
        QTRY_VERIFY(bar(pageThere()).startsWith("Another program changed"_L1));
        QVERIFY(pageThere()->edit()->text().startsWith(u"Fast New "_s));
        QVERIFY(file().startsWith("Agent "));
        QTest::mouseClick(button(pageThere(), u"Load the File"_s), Qt::LeftButton);
        QTRY_VERIFY(pageThere()->edit()->text().startsWith(u"Agent "_s) && !pageThere()->isChanged());
    }

    void links()
    {
        emit pageThere()->view()->linkClicked(QUrl(u"other.md#end"_s), false);
        QTRY_VERIFY(pageThere()->path().endsWith("/doc/other.md"_L1));
        QVERIFY(pageHere()->path().endsWith("/doc/other.md"_L1));
        QTRY_VERIFY(pageThere()->line() > 300); // At its end
        QCOMPARE(tabs()->count(), 2);
        QTRY_COMPARE(tabs()->tabText(1), u"other.md"_s);
        QTest::keyClick(pageThere(), Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(pageThere()->path().endsWith("/doc/page.md"_L1));
        QTRY_VERIFY(qAbs(pageThere()->line() - pageHere()->line()) < 2);

        // Nothing else is opened, which would be on the screen of the work computer
        emit pageThere()->view()->linkClicked(QUrl(u"run.sh"_s), false);
        const auto says = [this](const QString &text) {
            const auto labels = mTab->findChildren<QLabel *>(u"hint"_s);
            return std::any_of(labels.cbegin(), labels.cend(), [&](const QLabel *label) { return label->text().contains(text); });
        };
        QTRY_VERIFY(says(u"can not be opened from another computer"_s));
        emit pageThere()->view()->linkClicked(QUrl(u"gone.md"_s), false);
        QTRY_VERIFY(says(u"There is no "_s));

        // In a tab of its own
        emit pageThere()->view()->linkClicked(QUrl(u"other.md"_s), true);
        QTRY_VERIFY(pageThere() && pageThere()->path().endsWith("/doc/other.md"_L1));
        QCOMPARE(tabs()->count(), 3);
        QCOMPARE(pageHere(1)->path(), pageThere()->path());
        QCOMPARE(mMain->currentTab(), pageHere());
    }

    void close()
    {
        type(pageThere(), u"Not saved "_s);
        answer(QMessageBox::Cancel);
        emit tabs()->tabCloseRequested(2);
        QTest::qWait(300);
        QCOMPARE(tabs()->count(), 3);
        answer(QMessageBox::Discard);
        emit tabs()->tabCloseRequested(2);
        QTRY_COMPARE(tabs()->count(), 2);
        QVERIFY(!pageHere(1));
        QVERIFY(!file(u"doc/other.md"_s).contains("Not saved"));
        QTRY_VERIFY(pageThere() && pageThere()->path().endsWith("/doc/page.md"_L1)); // The one beside it

        emit pageThere()->view()->linkClicked(QUrl(u"other.md"_s), true);
        QTRY_VERIFY(pageHere(1) && pageThere() && pageThere()->path() == pageHere(1)->path());
        pageThere()->setMode(PageTab::Edit);
        type(pageThere(), u"Saved "_s);
        mTab->activateWindow();
        QTRY_VERIFY(mTab->isActiveWindow());
        answer(QMessageBox::Save);
        emit tabs()->tabCloseRequested(2);
        QTRY_COMPARE(tabs()->count(), 2);
        QVERIFY(file(u"doc/other.md"_s).startsWith("Saved "));
    }

    // What was written just before the connection was lost comes when it is back
    void lost()
    {
        QTest::qWait(300);
        freeze();
        type(pageThere(), u"Later "_s);
        QTest::qWait(300);
        QVERIFY(!pageHere()->edit()->text().startsWith(u"Later "_s));
        cutFrozen();
        QTRY_VERIFY(!pageThere()->isEnabled());
        QTRY_VERIFY(pageThere()->isEnabled());
        QTRY_VERIFY(pageHere()->edit()->text().startsWith(u"Later "_s));
        QVERIFY(pageThere()->edit()->text().startsWith(u"Later "_s));
        pageThere()->save();
        QTRY_VERIFY(file().startsWith("Later "));
    }

    void ask()
    {
        emit pageThere()->askWanted();
        QTRY_VERIFY(pageThere()->findChild<AskDialog *>());
        const auto *dialog = pageThere()->findChild<AskDialog *>();
        QVERIFY(dialog->text().contains(mRepo->path + u"/doc/page.md"_s));
        delete dialog;
    }

    // The window is opened again with a page in front, and the tab with the agents was not looked at yet
    void again()
    {
        mTab->saveAll();
        const QString state = mTab->file();
        mTab = std::make_unique<RemoteTab>(state);
        mTab->resize(1000, 600);
        mTab->show();
        QTRY_VERIFY(pageThere());
        QCOMPARE(pageThere()->edit()->text(), pageHere()->edit()->text());
        QCOMPARE(tabs()->count(), 2);
        emit pageThere()->askWanted();
        QTRY_VERIFY(pageThere() && pageThere()->findChild<AskDialog *>());
        delete pageThere()->findChild<AskDialog *>();
        tabs()->setCurrentIndex(0);
        QTRY_VERIFY(there() && there()->isVisible());
    }

    // It is a tab of its own in both windows, and saved by itself
    void description()
    {
        tabs()->setCurrentIndex(0);
        QTRY_VERIFY(there() && there()->isVisible());
        there()->showList(Workspace::Review);
        auto *tree = there()->findChild<ReviewPanel *>()->findChild<RepoTree *>();
        QTRY_VERIFY(tree->model()->rowCount() > 1);
        const QModelIndex row = tree->model()->index(0, 0);
        QCOMPARE(row.data().toString(), u"Description"_s);
        QVERIFY(!tree->isRowHidden(0, QModelIndex()));
        tree->setCurrentIndex(row); // As with the arrow keys
        QTest::qWait(300);
        QCOMPARE(tabs()->count(), 2);
        const Tab *before = mMain->currentTab();
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualRect(row).center());
        QTRY_VERIFY(pageThere() && pageThere()->isDescription());
        QCOMPARE(tabs()->count(), 3);
        QCOMPARE(mMain->currentTab(), before);
        const QString path = pageThere()->path();
        QVERIFY(path.startsWith(mDir.path()) && path.contains("/descriptions/"_L1));
        QVERIFY(tabs()->tabText(2).startsWith(u"Description of "_s));
        QVERIFY(pageHere(1)->isDescription() && pageHere(1)->path() == path);
        QCOMPARE(pageThere()->repo(), mRepo->path);
        QVERIFY(button(pageThere(), u"Copy"_s) && !button(pageThere(), u"Save"_s));

        const auto saved = [&]() {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        type(pageThere(), u"What it is for. "_s);
        QTRY_COMPARE(saved(), "What it is for. ");
        QTRY_VERIFY(!pageThere()->isChanged() && !pageHere(1)->isChanged());
        type(pageHere(1), u"Here. "_s);
        QTRY_VERIFY(saved().contains("Here. ") && pageThere()->edit()->text().toUtf8() == saved());

        // An agent writes it
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("By an agent\n") > 0);
        file.close();
        QTRY_COMPARE(pageThere()->edit()->text(), u"By an agent\n"_s);

        emit pageThere()->askWanted();
        QTRY_VERIFY(pageThere() && pageThere()->findChild<AskDialog *>());
        const QString text = pageThere()->findChild<AskDialog *>()->text();
        QVERIFY2(text.contains(path) && text.contains(u"description of the pull request"_s) && text.contains(mRepo->path), qPrintable(text));
        delete pageThere()->findChild<AskDialog *>();

        // Once more is the same tab, and what was written just before closing is kept
        tabs()->setCurrentIndex(0);
        QTRY_VERIFY(there() && there()->isVisible());
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, tree->visualRect(row).center());
        QTRY_VERIFY(pageThere() && pageThere()->path() == path);
        QCOMPARE(tabs()->count(), 3);
        type(pageThere(), u"Last. "_s);
        emit tabs()->tabCloseRequested(2);
        QTRY_COMPARE(tabs()->count(), 2);
        QVERIFY(saved().startsWith("Last. "));

        // It is still one after a restart
        const QString state = PageTab::newState(path);
        PageTab(state).setDescription(mRepo->path, u"some"_s);
        const PageTab again(state);
        QVERIFY(again.isDescription());
        QCOMPARE(again.title(), u"Description of some"_s);
    }

    // The file is removed, or can not be written
    void cannotSave()
    {
        tabs()->setCurrentIndex(1);
        QTRY_VERIFY(pageThere());
        QFile::remove(mRepo->path + u"/doc/page.md"_s);
        QTRY_VERIFY(bar(pageThere()).contains(u"not there any more"_s));
        QDir().rename(mRepo->path + u"/doc"_s, mRepo->path + u"/away"_s);
        pageThere()->save();
        QTRY_VERIFY(bar(pageThere()).contains(u"could not be saved"_s));
        QVERIFY(!QApplication::activeModalWidget());
        QDir().rename(mRepo->path + u"/away"_s, mRepo->path + u"/doc"_s);
        pageThere()->save();
        QTRY_VERIFY(file().startsWith("Later "));
        QTRY_VERIFY(bar(pageThere()).isEmpty());
    }
};

QTEST_MAIN(TestRemotePage)
#include "test_remotepage.moc"
