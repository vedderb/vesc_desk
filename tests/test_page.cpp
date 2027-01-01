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

#include "textchanges.h"
#include "../spelling/spellcheck.h"
#include "config.h"
#include "mainwindow.h"
#include "markdownedit.h"
#include "pagetab.h"
#include "pageview.h"
#include "reposet.h"
#include "placelabel.h"
#include "temprepo.h"
#include "theme.h"
#include "workspace.h"
#include <QAbstractTextDocumentLayout>
#include <QElapsedTimer>
#include <QDir>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QSaveFile>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTest>
#include <QTextBlock>
#include <QTextTable>
#include <QTreeView>

using namespace Qt::StringLiterals;

class TestPage : public QObject
{
    Q_OBJECT

    static void write(const QString &path, const QByteArray &data)
    {
        QDir().mkpath(QFileInfo(path).path());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
    }

    static QByteArray read(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    static QPushButton *button(const QWidget *parent, const QString &text)
    {
        const auto all = parent->findChildren<QPushButton *>();
        for (QPushButton *one : all) {
            if (one->text() == text && !one->isHidden()) {
                return one;
            }
        }
        return nullptr;
    }

    static void answer(QMessageBox::StandardButton button)
    {
        QTimer::singleShot(100, qApp, [button]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(button)->click();
        });
    }

private slots:
    void initTestCase()
    {
        applyTheme(false);
        QApplication::setWindowIcon(QIcon(u":/vesc_desk.png"_s));
    }

    void render()
    {
        MarkdownLook look;
        look.colorCode = [](const QString &code, const QString &language) { return u"{%1|%2}"_s.arg(language, code.toHtmlEscaped()); };
        const MarkdownPage page = renderMarkdown(
            u"---\ntitle: Kettle\nkeywords: tea, heat\n---\n\n# Heat & time\n\nText with `a<b`, **bold** and [a link](other.md#x).\n\n"
            "| A | B |\n|:-:|--:|\n| 1 | 2 |\n\n- [ ] Open\n- [x] Done\n\n```clj\n(print \"<1>\")\n```\n\n## Heat & time\n\n"
            "> [!WARNING]\n> It is hot\n\n> Only said\n\n![Drawing](img/a.svg) ![Badge](https://example.com/b.svg)\n\n"
            "<img src=./b.png width=40>\n\n<script>alert(1)</script>\n\n<table><tr><td>\n\n**In HTML**\n\n</td></tr></table>\n"_s, look);
        QVERIFY(!page.html.contains("keywords"_L1));
        QCOMPARE(page.headings.size(), 2);
        QCOMPARE(page.headings[0].text, u"Heat & time"_s);
        QCOMPARE(page.headings[0].anchor, u"heat--time"_s);
        QCOMPARE(page.headings[0].line, 6);
        QCOMPARE(page.headings[1].anchor, u"heat--time-1"_s);
        QCOMPARE(page.headings[1].line, 21);
        for (const QLatin1StringView html :
             {"<code>a&lt;b</code>"_L1, "<b>bold</b>"_L1, "<a href=\"other.md#x\">a link</a>"_L1, "<th align=\"center\">"_L1,
              "<td align=\"right\">"_L1, "<li class=\"unchecked\">"_L1, "<li class=\"checked\">"_L1, "{clj|(print &quot;&lt;1&gt;&quot;)}"_L1,
              "<td class=\"quote warning\">"_L1, "<b class=\"warning\">Warning</b></p><p>It is hot"_L1, "<td class=\"quote\"><p>"_L1,
              "<a href=\"https://example.com/b.svg\">Badge</a>"_L1, "In HTML</b>"_L1}) {
            QVERIFY2(page.html.contains(html), html.data());
        }
        QVERIFY(!page.html.contains("alert"_L1));
        QCOMPARE(page.pictures.size(), 2);
        QCOMPARE(page.pictures[0].address, u"img/a.svg"_s);
        QCOMPARE(page.pictures[1].address, u"./b.png"_s);
        QCOMPARE(page.pictures[1].width, 40);
        // What is not a title stays
        QVERIFY(renderMarkdown(u"---\nIt is a line.\n---\n"_s, look).html.contains("It is a line."_L1));
        renderMarkdown(QString(), look);
    }

    // Pages can be from anybody
    void strangePages()
    {
        TempHome home;
        const QTemporaryDir dir;
        QImage image(4, 4, QImage::Format_RGB32);
        image.fill(Qt::red);
        const QString red = dir.path() + u"/red.png"_s;
        QVERIFY(image.save(red));
        QImage tall(1, 3000, QImage::Format_ARGB32);
        tall.fill(Qt::red);
        QVERIFY(tall.save(dir.path() + u"/tall.png"_s));
        PageView view;
        view.resize(900, 300);
        view.show();
        QElapsedTimer timer;
        timer.start();
        view.setPage(QString(40, u'>') + u" Deep\n\n"_s, dir.path()); // Each one is a table in the one before
        QVERIFY(view.toPlainText().contains("Deep"_L1));
        view.setPage(u"<table><tr><td>"_s.repeated(40) + u"Deep\n\nText\n"_s, dir.path());
        QVERIFY(view.toPlainText().contains("Deep"_L1));
        QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));

        // Pictures that are not there, and nothing else that HTML asks for
        view.setPage(u"<table background=\"picture:-1\"><tr><td>One</td></tr></table>\n\n<div><img src=\"picture:-1\"\n\nTwo ![](red.png)\n"_s, dir.path());
        view.setPage(u"<table background=\"picture:7\"><tr><td>One</td></tr></table>\n"_s, dir.path());
        view.setPage(u"<table width=\"300\"><tr><td background=\"%1\">One<br>Two</td></tr></table>\n"_s.arg(red), dir.path());
        const QImage shown = view.grab().toImage();
        for (int y = 0; y < shown.height(); y++) {
            for (int x = 0; x < shown.width(); x++) {
                QVERIFY(shown.pixelColor(x, y) != QColor(Qt::red));
            }
        }
        view.setPage(u"<img src=\"tall.png\" width=\"800\">\n"_s, dir.path());
        QVERIFY(view.document()->size().height() < 11000);
        for (const QString &path : {u"//host/share/a.png"_s, u"\\\\host\\a"_s, u"file://host/a"_s}) {
            QVERIFY2(isNetworkPath(path), qPrintable(path));
        }
        QVERIFY(!isNetworkPath(u"file:///home/a"_s) && !isNetworkPath(u"/home/a"_s) && !isNetworkPath(u"a//b"_s));
    }

    void view()
    {
        TempHome home;
        const QTemporaryDir dir;
        QImage image(3000, 1000, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(dir.path() + u"/red.png"_s));
        QString text = u"# First\n\n![](red.png)\n\n"_s;
        for (int i = 0; i < 60; i++) {
            text += u"Paragraph %1.\n\n"_s.arg(i);
        }
        text += u"## Last\n\n```c\nint a;\nint b;\n```\n\n![Not there](none.png)\n"_s;
        PageView view;
        view.resize(500, 300);
        view.show();
        view.setPage(text, dir.path());
        QVERIFY(view.toPlainText().contains("[Not there]"_L1));
        QCOMPARE(view.horizontalScrollBar()->maximum(), 0);
        for (const int line : {1, 40, 80}) {
            view.showLine(line);
            QVERIFY2(qAbs(view.topLine() - line) < 1.5, qPrintable(QString::number(view.topLine())));
        }
        QVERIFY(view.showAnchor(u"last"_s));
        const double before = view.topLine();
        view.resize(700, 300);
        QVERIFY(qAbs(view.topLine() - before) < 2);
        QCOMPARE(view.horizontalScrollBar()->maximum(), 0);
        QVERIFY(!view.showAnchor(u"nowhere"_s));
    }

    // The places of the lines stay right in long pages, also where blocks have no text, and making them does not get slower and slower
    void longPage()
    {
        TempHome home;
        QString text;
        QList<int> lines;
        for (int i = 0; i < 1500; i++) {
            text += u"-\n\n| | |\n|---|---|\n| | |\n\n![](none.png)\n\n"_s;
            lines.append(int(text.count(u'\n')) + 1);
            text += u"Paragraph %1 with **some** `code`.\n\n"_s.arg(i);
        }
        PageView view;
        view.resize(500, 300);
        view.show();
        view.setPage(text, QString());
        const QList<QTextFormat> all = view.document()->allFormats();
        const auto formats = std::count_if(all.cbegin(), all.cend(), [](const QTextFormat &one) { return one.hasProperty(QTextFormat::AnchorName); });
        // Qt compares each new one with all of these
        QVERIFY2(formats < 1000, qPrintable(QString::number(formats)));
        for (const int i : {0, 1, 63, 64, 65, 700, 1499}) {
            const QTextCursor found = view.document()->find(u"Paragraph %1 "_s.arg(i));
            const double top = view.document()->documentLayout()->blockBoundingRect(found.block()).top();
            QVERIFY2(qAbs(view.yAt(lines[i]) - top) < 1, qPrintable(u"%1: %2 and %3"_s.arg(i).arg(view.yAt(lines[i])).arg(top)));
        }
    }

    // Pictures beside each other in a table share the width of the page
    void picturesInTables()
    {
        TempHome home;
        const QTemporaryDir dir;
        for (const int width : {40, 600, 1200}) {
            QImage image(width, width / 2, QImage::Format_RGB32);
            image.fill(Qt::red);
            QVERIFY(image.save(dir.path() + u"/%1.png"_s.arg(width)));
        }
        PageView view;
        view.resize(700, 400);
        view.show();
        const auto widths = [&view]() {
            QList<int> list;
            for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next()) {
                for (auto it = block.begin(); !it.atEnd(); ++it) {
                    if (it.fragment().charFormat().isImageFormat()) {
                        list.append(qRound(it.fragment().charFormat().toImageFormat().width()));
                    }
                }
            }
            return list;
        };
        const QString two = u"| ![](1200.png) | ![](600.png) |\n|---|---|\n| One | Two |\n"_s;
        view.setPage(two, dir.path());
        QCOMPARE(view.horizontalScrollBar()->maximum(), 0);
        const QList<int> before = widths();
        QVERIFY(before[0] > 280 && before[1] > 280);
        view.resize(400, 400);
        QCOMPARE(view.horizontalScrollBar()->maximum(), 0);
        QVERIFY(widths()[0] < 200);
        view.resize(700, 400);
        QCOMPARE(widths(), before);

        view.setPage(u"| Name | Picture |\n|---|---|\n| Some text about it | ![](600.png) |\n\n> ![](1200.png)\n"_s, dir.path());
        QCOMPARE(view.horizontalScrollBar()->maximum(), 0);
        QVERIFY2(widths()[0] > 450 && widths()[1] > 600, qPrintable(u"%1 %2"_s.arg(widths()[0]).arg(widths()[1])));
        view.setPage(u"| ![](40.png) | ![](40.png) |\n|---|---|\n| One | Two |\n"_s, dir.path());
        QCOMPARE(widths(), QList<int>({40, 40}));
    }

    void opens()
    {
        TempHome home;
        const QTemporaryDir dir;
        TempRepo repo;
        const QString page = dir.path() + u"/doc/page.md"_s, set = dir.path() + u"/set.md"_s;
        write(page, "# Page\n\n[Next](sub/next%20one.md#second) and [back up](#page) and [none](gone.md)\n");
        write(dir.path() + u"/doc/sub/next one.md"_s, "# Next\n\ntext\n\n## Second\n\ntext\n");
        write(set, "# Set\n\n- [one](" + repo.path.toUtf8() + "): It\n");
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        window.open({page});
        auto *tab = qobject_cast<PageTab *>(window.currentTab());
        QVERIFY(tab);
        QVERIFY(!window.current());
        QCOMPARE(tab->title(), u"page.md"_s);
        QCOMPARE(tab->mode(), PageTab::Read);
        window.open({page});
        QCOMPARE(window.currentTab(), tab);
        const auto *place = tab->findChild<PlaceLabel *>();
        QCOMPARE(place->place().path, page);
        QCOMPARE(place->folderToOpen(), dir.path() + u"/doc"_s);

        // Links stay in the tab, and there is a way back
        emit tab->view()->linkClicked(QUrl(u"sub/next%20one.md#second"_s), false);
        QCOMPARE(window.currentTab(), tab);
        QCOMPARE(tab->title(), u"next one.md"_s);
        QTest::keyClick(tab, Qt::Key_Left, Qt::AltModifier);
        QCOMPARE(tab->title(), u"page.md"_s);
        QTest::keyClick(tab, Qt::Key_Right, Qt::AltModifier);
        QCOMPARE(tab->title(), u"next one.md"_s);
        QTest::keyClick(tab, Qt::Key_Left, Qt::AltModifier);
        emit tab->view()->linkClicked(QUrl(u"gone.md"_s), false);
        QCOMPARE(tab->title(), u"page.md"_s);
        emit tab->view()->linkClicked(QUrl(u"sub/next%20one.md"_s), true);
        QVERIFY(window.currentTab() != tab);
        QCOMPARE(window.currentTab()->title(), u"next one.md"_s);
        // It is open already, so there is no second one
        window.setCurrent(tab);
        emit tab->view()->linkClicked(QUrl(u"sub/next%20one.md"_s), false);
        QVERIFY(window.currentTab() != tab);
        QCOMPARE(tab->title(), u"page.md"_s);

        // A set is opened as repositories, and is also a page
        window.open({set});
        QVERIFY(window.current());
        const PageTab *setPage = window.openPage(set);
        QVERIFY(setPage);
        QPushButton *repositories = button(setPage, u"Open Repositories"_s);
        QVERIFY(repositories);
        repositories->click();
        QVERIFY(window.current());
        QCOMPARE(window.workspaces().size(), 1);
    }

    void saves()
    {
        TempHome home;
        const QTemporaryDir dir;
        const QString path = dir.path() + u"/page.md"_s;
        const QByteArray before = "\xef\xbb\xbf# Page\r\n\r\nA\xc2\xa0" "b \xc3\xa5\r\n";
        write(path, before);
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        PageTab *tab = window.openPage(path);
        QCOMPARE(tab->edit()->text(), u"# Page\n\nA\u00a0b å\n"_s);
        tab->setMode(PageTab::Both);
        QVERIFY(!tab->isChanged());
        QVERIFY(tab->save());
        QCOMPARE(read(path), before);
        tab->edit()->moveCursor(QTextCursor::End);
        QTest::keyClicks(tab->edit(), u"More"_s);
        QVERIFY(tab->isChanged());
        QCOMPARE(tab->title(), u"page.md *"_s);
        QCOMPARE(read(path), before);
        QTRY_VERIFY(tab->view()->toPlainText().contains("More"_L1));
        QTest::keyClick(tab->edit(), Qt::Key_S, Qt::ControlModifier);
        QVERIFY(!tab->isChanged());
        QCOMPARE(read(path), before + "More");
        QTest::qWait(400);
        QVERIFY(!button(tab, u"Keep Mine"_s));

        // Closing asks when something would be lost
        QTest::keyClicks(tab->edit(), u"!"_s);
        answer(QMessageBox::Cancel);
        window.closeTab(1);
        QCOMPARE(window.currentTab(), tab);
        answer(QMessageBox::Discard);
        const QString state = tab->file();
        window.closeTab(1);
        QVERIFY(!window.currentTab());
        QCOMPARE(read(path), before + "More");
        QVERIFY(!QFile::exists(state));

        // Nothing is changed in what it can not write as it was
        for (const QByteArray &data : {QByteArray("caf\xe9\n"), QByteArray("a\r\nb\n"), QByteArray("a\nb\r\n"), QByteArray("a\rb\n")}) {
            const QString other = dir.path() + u"/other.md"_s;
            write(other, data);
            PageTab *page = window.openPage(other);
            page->setMode(PageTab::Edit);
            QVERIFY(page->edit()->isReadOnly());
            QVERIFY(page->save());
            QCOMPARE(read(other), data);
            window.closeTab(1);
        }
    }

    void changedByOthers()
    {
        TempHome home;
        const QTemporaryDir dir;
        const QString path = dir.path() + u"/page.md"_s;
        write(path, "One\n\nTwo\n");
        MainWindow window;
        window.show();
        PageTab *tab = window.openPage(path);
        write(path, "One\n\nTwo\n\nThree\n");
        QTRY_VERIFY(tab->view()->toPlainText().contains("Three"_L1));
        QVERIFY(!tab->isChanged());

        // With changes on both sides the user chooses
        tab->setMode(PageTab::Both);
        QTest::keyClicks(tab->edit(), u"Mine "_s);
        write(path, "Theirs\n");
        QTRY_VERIFY(button(tab, u"Keep Mine"_s));
        QVERIFY(!tab->save());
        QCOMPARE(read(path), "Theirs\n");
        button(tab, u"Keep Mine"_s)->click();
        QVERIFY(tab->save());
        QCOMPARE(read(path), "Mine One\n\nTwo\n\nThree\n");
        QTest::keyClicks(tab->edit(), u"More "_s);
        write(path, "Theirs\n");
        QTRY_VERIFY(button(tab, u"Load the File"_s));
        button(tab, u"Load the File"_s)->click();
        QCOMPARE(tab->edit()->text(), u"Theirs\n"_s);
        QVERIFY(!tab->isChanged());

        QFile::remove(path);
        QTRY_VERIFY(!tab->findChild<QWidget *>(u"asked"_s)->isHidden());
        QVERIFY(tab->save());
        QCOMPARE(read(path), "Theirs\n");

#ifndef Q_OS_WIN // A file that is open can not be replaced there
        QFile old(path);
        QVERIFY(old.open(QIODevice::ReadOnly));
        QSaveFile replaced(path);
        QVERIFY(replaced.open(QIODevice::WriteOnly) && replaced.write("Replaced\n") > 0 && replaced.commit());
        QTRY_COMPARE(tab->edit()->text(), u"Replaced\n"_s);
        write(path, "Written\n");
        QTRY_COMPARE(tab->edit()->text(), u"Written\n"_s);
#endif
    }

    void remembers()
    {
        TempHome home;
        const QTemporaryDir dir;
        const QString path = dir.path() + u"/page.md"_s;
        write(path, "# One\n\nText\n");
        {
            MainWindow window;
            window.show();
            PageTab *tab = window.openPage(path);
            tab->setMode(PageTab::Edit);
            QTest::keyClicks(tab->edit(), u"New "_s);
            window.close();
        }
        QCOMPARE(read(path), "# One\n\nText\n");
        {
            MainWindow window;
            window.show();
            auto *tab = qobject_cast<PageTab *>(window.currentTab());
            QVERIFY(tab);
            QCOMPARE(tab->mode(), PageTab::Edit);
            QCOMPARE(tab->edit()->text(), u"New # One\n\nText\n"_s);
            QVERIFY(tab->isChanged());
            window.close();
        }
        // The file was changed while the window was closed
        write(path, "# Other\n");
        MainWindow window;
        window.show();
        auto *tab = qobject_cast<PageTab *>(window.currentTab());
        QCOMPARE(tab->edit()->text(), u"New # One\n\nText\n"_s);
        QVERIFY(button(tab, u"Keep Mine"_s));
        QCOMPARE(read(path), "# Other\n");
    }

    // The text here can be the only copy of it
    void fileIsGone()
    {
        TempHome home;
        const QString path = home.dir.path() + u"/page.md"_s;
        write(path, "One\n");
        const QString state = PageTab::newState(path);
        {
            PageTab page(state);
            page.setMode(PageTab::Both);
            QFile::remove(path);
            QTRY_VERIFY(page.isChanged());
            write(path, "One\n"); // As when another branch is checked out and this one again
            QTRY_VERIFY(!page.isChanged());
            QFile::remove(path);
            QTRY_VERIFY(page.isChanged());
            write(path, "Two\n");
            QTRY_COMPARE(page.edit()->text(), u"Two\n"_s);
            QVERIFY(!page.isChanged());
            page.edit()->moveCursor(QTextCursor::Start);
            QTest::keyClicks(page.edit(), u"New "_s);
            page.saveAll();
        }
        QFile::remove(path);
        for (int i = 0; i < 2; i++) {
            PageTab page(state);
            page.show();
            QCOMPARE(page.edit()->text(), u"New Two\n"_s);
            QVERIFY(page.isChanged() && !page.edit()->isReadOnly());
            page.saveAll();
        }
        PageTab page(state);
        QVERIFY(page.save());
        QCOMPARE(read(path), "New Two\n");
    }

    // What can only be shown and not written back stays so when it was gone
    void onlyToReadIsGone()
    {
        TempHome home;
        const QString path = home.dir.path() + u"/page.md"_s;
        const QByteArray latin("K\xe4rnan\n");
        write(path, latin);
        const QString state = PageTab::newState(path);
        {
            PageTab page(state);
            page.show();
            QVERIFY(page.edit()->isReadOnly());
            QFile::remove(path);
            QTest::qWait(500);
            QVERIFY(!page.isChanged());
            page.saveAll();
        }
        write(path, latin);
        PageTab page(state);
        QVERIFY(page.edit()->isReadOnly());
        QVERIFY(!page.isChanged());
        page.save();
        QCOMPARE(read(path), latin);
    }

#ifdef Q_OS_LINUX
    // The entry in the menu makes it the program for Markdown, all in a folder that is not the one of the user
    void joinsDesktop()
    {
        TempHome home;
        const QTemporaryDir data;
        const QByteArray before = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", data.path().toUtf8());
        MainWindow window;
        window.show();
        const auto actions = window.findChildren<QAction *>();
        const auto action = std::find_if(actions.cbegin(), actions.cend(), [](const QAction *one) {
            return one->text().startsWith("Add to the Application Menu"_L1);
        });
        QVERIFY(action != actions.cend());
        answer(QMessageBox::Yes);
        const bool hasMime = !QStandardPaths::findExecutable(u"xdg-mime"_s).isEmpty();
        if (!hasMime) {
            QTimer::singleShot(1000, qApp, []() { QApplication::activeModalWidget()->close(); });
        }
        (*action)->trigger();
        const QByteArray entry = read(data.path() + u"/applications/vesc_desk.desktop"_s);
        QVERIFY(entry.contains("MimeType=text/markdown;"));
        QVERIFY(entry.contains(QCoreApplication::applicationFilePath().toUtf8()));
        QVERIFY(QFile::exists(data.path() + u"/icons/hicolor/256x256/apps/vesc_desk.png"_s));
        if (hasMime) {
            QProcess mime;
            mime.start(u"xdg-mime"_s, {u"query"_s, u"default"_s, u"text/markdown"_s});
            QVERIFY(mime.waitForFinished());
            QCOMPARE(mime.readAllStandardOutput().trimmed(), "vesc_desk.desktop");
        }

        // And it can be taken out again, with nothing else changed
        QCOMPARE((*action)->text(), u"Remove from the Application Menu"_s);
        const QString defaults = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/mimeapps.list"_s;
        write(defaults, "[Default Applications]\ntext/html=vesc_desk.desktop\ntext/markdown=vesc_desk.desktop\n"
                        "[Added Associations]\ntext/markdown=vesc_desk.desktop;other.desktop;\n");
        answer(QMessageBox::Ok);
        (*action)->trigger();
        QVERIFY(!QFile::exists(data.path() + u"/applications/vesc_desk.desktop"_s));
        QVERIFY(!QFile::exists(data.path() + u"/icons/hicolor/256x256/apps/vesc_desk.png"_s));
        QCOMPARE(read(defaults), "[Default Applications]\ntext/html=vesc_desk.desktop\n[Added Associations]\ntext/markdown=other.desktop;\n");
        QVERIFY((*action)->text().startsWith(u"Add to"_s));
        qputenv("XDG_DATA_HOME", before);
    }
#endif

    // The text is not wider than what is easy to read, and beside it there is nothing but room
    void wheelBesideText()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.md"_s, QByteArray("Some text\n\n").repeated(300));
        PageTab page(PageTab::newState(repo.path + u"/a.md"_s));
        page.resize(3000, 600);
        page.show();
        auto scrolls = [](QAbstractScrollArea *area) {
            const QRect text = area->viewport()->geometry();
            bool isRight = text.left() > 100 && text.right() < area->width() - 100;
            for (const int x : {text.left() / 2, text.center().x(), text.right() + 50}) {
                const QPoint pos(x, 300);
                const int before = area->verticalScrollBar()->value();
                QTest::wheelEvent(area->window()->windowHandle(), area->mapTo(area->window(), pos), QPoint(0, -120));
                isRight = isRight && area->verticalScrollBar()->value() > before;
            }
            return isRight;
        };
        QVERIFY(scrolls(page.view()));
        page.setMode(PageTab::Edit);
        QTRY_VERIFY(scrolls(page.edit())); // It gets its size later
    }

    // All text gets another size at once, also where fonts of their own are set
    void zoom()
    {
        TempHome home;
        TempRepo repo;
        repo.write(u"a.md"_s, "# A\n\nSome text\n");
        repo.write(u"b.md"_s, "# B\n\nSome text\n");
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        window.openFolders({repo.path}, false);
        PageTab *hidden = window.openPage(repo.path + u"/a.md"_s);
        PageTab *page = window.openPage(repo.path + u"/b.md"_s);
        applyZoom(1.1); // While the text to edit is hidden, which still has to get half of the width then
        QCoreApplication::processEvents();
        applyZoom(1);
        page->setMode(PageTab::Both);
        QTRY_VERIFY(qAbs(page->edit()->width() - page->view()->width()) < 20);
        auto sizes = [&window]() {
            QMap<QWidget *, double> all;
            for (QWidget *widget : window.findChildren<QWidget *>()) {
                all.insert(widget, widget->font().pointSizeF());
            }
            return all;
        };
        auto pageSize = [](PageTab *tab) {
            return QTextCursor(tab->view()->document()->lastBlock()).charFormat().fontPointSize();
        };
        auto scroll = [](QWidget *widget, int delta) {
            QWheelEvent wheel(QPointF(5, 5), widget->mapToGlobal(QPointF(5, 5)), QPoint(), QPoint(0, delta), Qt::NoButton,
                              Qt::ControlModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(widget, &wheel);
        };
        const QMap<QWidget *, double> before = sizes();
        const double textBefore = pageSize(page);
        QVERIFY(textBefore > 0);
        scroll(page->view()->viewport(), 120);
        scroll(page->edit()->viewport(), 120);
        QTRY_COMPARE(textZoom(), 1.2);
        const QMap<QWidget *, double> after = sizes();
        int wrong = 0;
        for (auto it = before.cbegin(); it != before.cend(); ++it) {
            if (after.contains(it.key()) && qAbs(after[it.key()] - it.value() * 1.2) > 0.02) {
                qWarning() << it.key() << it.value() << after[it.key()] << it.key()->isVisible(); wrong++;
            }
        }
        QCOMPARE(wrong, 0);
        QCOMPARE(pageSize(page), textBefore * 1.2);
        QCOMPARE(pageSize(hidden), textBefore);
        window.setCurrent(hidden);
        QCOMPARE(pageSize(hidden), textBefore * 1.2);

        // A touchpad sends small parts of a step
        for (int i = 0; i < 4; i++) {
            scroll(&window, -30);
        }
        QTRY_COMPARE(textZoom(), 1.1);
        QTest::keyClick(&window, Qt::Key_Plus, Qt::ControlModifier);
        QTRY_COMPARE(textZoom(), 1.2);
        QTest::keyClick(&window, Qt::Key_Equal, Qt::ControlModifier);
        QTRY_COMPARE(textZoom(), 1.3);
        QTest::keyClick(&window, Qt::Key_Plus, Qt::ControlModifier | Qt::KeypadModifier);
        QTRY_COMPARE(textZoom(), 1.4);
        QTest::keyClick(&window, Qt::Key_Minus, Qt::ControlModifier);
        QTRY_COMPARE(textZoom(), 1.3);

        // The list gets wider, but not too much, and it is as before when the text is
        auto *list = window.workspaces().constFirst()->findChild<QTreeView *>();
        window.setCurrent(window.workspaces().constFirst());
        applyZoom(1);
        QCoreApplication::processEvents();
        const int listWidth = list->width();
        applyZoom(1.2);
        QTRY_COMPARE(list->width(), qRound(listWidth * 1.2));
        applyZoom(largestZoom);
        QTRY_VERIFY(list->width() <= window.width() / 2);
        applyZoom(1);
        QTRY_COMPARE(list->width(), listWidth);

        window.close();
        QCOMPARE(zoomWanted(), 1.3);
        QTest::keyClick(&window, Qt::Key_0, Qt::ControlModifier);
        applyZoom(1);
    }

    void edits()
    {
        MarkdownEdit edit;
        edit.show();
        edit.start();
        edit.setPlainText(u"1. One"_s);
        edit.moveCursor(QTextCursor::End);
        QTest::keyClick(&edit, Qt::Key_Return);
        QTest::keyClicks(&edit, u"Two"_s);
        QCOMPARE(edit.text(), u"1. One\n2. Two"_s);
        QTest::keyClick(&edit, Qt::Key_Return);
        QTest::keyClick(&edit, Qt::Key_Return);
        QCOMPARE(edit.text(), u"1. One\n2. Two\n"_s);
        edit.setPlainText(u"- [x] Done"_s);
        edit.moveCursor(QTextCursor::End);
        QTest::keyClick(&edit, Qt::Key_Return);
        QCOMPARE(edit.text(), u"- [x] Done\n- [ ] "_s);
        QTest::keyClick(&edit, Qt::Key_Tab);
        QCOMPARE(edit.text(), u"- [x] Done\n  - [ ] "_s);
        QTest::keyClick(&edit, Qt::Key_Backtab);
        QCOMPARE(edit.text(), u"- [x] Done\n- [ ] "_s);

        edit.setPlainText(u"a word here"_s);
        QTextCursor cursor = edit.textCursor();
        cursor.setPosition(4);
        edit.setTextCursor(cursor);
        edit.mark(u"**"_s);
        QCOMPARE(edit.text(), u"a **word** here"_s);
        edit.mark(u"**"_s);
        QCOMPARE(edit.text(), u"a word here"_s);
        edit.makeLink();
        QCOMPARE(edit.text(), u"a [word]() here"_s);

        edit.setPlainText(u"One"_s);
        edit.moveCursor(QTextCursor::End);
        QTest::keyClick(&edit, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(edit.text(), u"One\n"_s); // And not the character that only looks like it

        // Only what is different is changed
        edit.setPlainText(u"one\ntwo\nthree"_s);
        cursor.setPosition(9);
        edit.setTextCursor(cursor);
        edit.changeText(u"one\n2\nthree"_s);
        QCOMPARE(edit.text(), u"one\n2\nthree"_s);
        QCOMPARE(edit.textCursor().position(), 7);
        edit.undo();
        QCOMPARE(edit.text(), u"one\ntwo\nthree"_s);

        // LispBM code has its colors
        edit.setPlainText(u"text define\n```clj\n(define a 1)\n```\ndefine"_s);
        auto isColored = [&](int line, const QString &word) {
            const QTextBlock block = edit.document()->findBlockByNumber(line);
            const auto formats = block.layout()->formats();
            return std::any_of(formats.cbegin(), formats.cend(), [&](const QTextLayout::FormatRange &range) {
                return block.text().mid(range.start, range.length) == word;
            });
        };
        QTRY_VERIFY(isColored(2, u"define"_s));
        QVERIFY(!isColored(0, u"define"_s));
        QVERIFY(!isColored(4, u"define"_s));
        edit.setPlainText(u"````clj\n```\n(define a 1)\n````\n```a``` text\n(define a 1)"_s);
        QTRY_VERIFY(isColored(2, u"define"_s));
        QVERIFY(!isColored(5, u"define"_s));
    }

    void spelling()
    {
        TempHome home; // The words that are added are the user's
        MarkdownEdit edit;
        edit.show();
        edit.setPlainText(u"The batery is conected here.\n\n    vesion\n\nThe `vesion` and the vesion of it are here."_s);
        edit.start();
        edit.spelling()->startSilent();
        QCOMPARE(edit.spelling()->markers().size(), 2);
        QCOMPARE(edit.extraSelections().size(), 2);
        QCOMPARE(edit.extraSelections()[0].cursor.selectedText(), u"batery"_s);
        QMenu menu;
        edit.spelling()->addToMenu(&menu, edit.cursorRect(edit.extraSelections()[0].cursor).center() - QPoint(8, 0));
        const auto actions = menu.actions();
        const auto action = [&](const QString &text) {
            const auto found = std::find_if(actions.cbegin(), actions.cend(), [&](const QAction *one) { return one->text() == text; });
            return found == actions.cend() ? nullptr : *found;
        };
        QVERIFY(action(u"Add \"batery\" to the Dictionary"_s));
        QVERIFY(action(u"Replace with \"battery\""_s));
        action(u"Replace with \"battery\""_s)->trigger();
        QVERIFY(edit.text().startsWith("The battery is"_L1));
        QCOMPARE(edit.spelling()->markers().size(), 1);

        const std::pair<QString, QStringList> texts[] = {
            {u"Important text that goes on in the next line,  \nwhere more of it is found.   "_s, {}},
            {u"The code of [`conected`](x.md) and [a batery](x.md) and [this one][vesion] is there."_s, {u"batery"_s}},
            {u"````\n```\nThe code of the batery is here.\n```\nThe code of the batery is here.\n````\nThe text of the vesion is here."_s, {u"vesion"_s}},
            {u"```a``` is how the code of it is written.\nThe text of the vesion is here."_s, {u"vesion"_s}},
            {u"Text of the page.\n\n\tThe code of the batery is here."_s, {}}};
        for (const auto &[text, wrong] : texts) {
            edit.setPlainText(text);
            edit.spelling()->startSilent();
            QStringList found;
            for (const auto &marker : edit.spelling()->markers()) {
                found.append(marker.cursor.selectedText());
            }
            QCOMPARE(found, wrong);
        }
    }

    void changedWords()
    {
        const QString before = u"One\n\nThe kettle is hot.\n\nEnd\n"_s;
        QCOMPARE(newParts(before, before), {});
        const QString text = u"One\n\nA new line\n\nThe kettle is cold.\n\nEnd\n"_s;
        QStringList words;
        for (const TextPart &part : newParts(before, text)) {
            words.append(text.mid(part.start, part.length).trimmed());
        }
        QVERIFY2(words.contains(u"cold"_s) || words.contains(u"cold."_s), qPrintable(words.join(u'|')));
        QVERIFY(!words.join(u'|').contains(u"kettle"_s));
        QCOMPARE(lineNow(before, text, 0), 0);
        QCOMPARE(lineNow(before, text, 4), 6);
        QCOMPARE(newParts(QString(), u"All"_s).size(), 1);
        QCOMPARE(newParts(before, QString()), {});

        QCOMPARE(changedPlaces(before, before), {});
        QCOMPARE(changedPlaces(before, text), (QList<ChangedPlace>{{2, {}}})); // Next to each other
        QCOMPARE(changedPlaces(before, u"One\n\nEnd\n"_s), (QList<ChangedPlace>{{2, u"The kettle is hot."_s}}));
        QCOMPARE(changedPlaces(before, u"The kettle is.\n\nEnd\n"_s).first().line, 0);
        QCOMPARE(changedPlaces(before, u"One\n\nThe kettle.\n\nEnd\n"_s), (QList<ChangedPlace>{{2, u"is hot"_s}}));
        QCOMPARE(changedPlaces(before, u"One\n\nThe kettle is hot.\n\n"_s), (QList<ChangedPlace>{{4, u"End"_s}}));
        QCOMPARE(changedPlaces(before, u"One\n\nThe  kettle is hot.\n\n\nEnd\n"_s), {}); // Only spaces
    }

    // An agent writes the file: the same place is shown, and what is new is marked until the user edits
    void changedByAgent()
    {
        TempHome home;
        QByteArray text;
        for (int i = 0; i < 200; i++) {
            text += "Paragraph " + QByteArray::number(i) + " is here.\n\n";
        }
        const QString path = home.dir.path() + u"/page.md"_s;
        {
            write(path, "One\n");
            PageTab page(PageTab::newState(path));
            page.show();
            write(path, "One\n\nTwo\n");
            QTRY_COMPARE(page.edit()->extraSelections().size(), 1);
            page.setMode(PageTab::Both); // Only gives it colors
            QTest::qWait(300);
            QCOMPARE(page.edit()->extraSelections().size(), 1);
        }
        write(path, text);
        PageTab page(PageTab::newState(path));
        page.resize(900, 500);
        page.show();
        page.setMode(PageTab::Both);
        QTest::qWait(300);
        page.showLine(201);
        QTest::qWait(300);
        const double before = page.line();
        QVERIFY(before > 150);

        QByteArray changed = "First\n\nSecond\n\n" + text;
        changed.replace("Paragraph 100 is here", "Paragraph 100 is there");
        write(path, changed);
        QTRY_COMPARE(page.edit()->text(), QString::fromUtf8(changed));
        QTest::qWait(300);
        QVERIFY2(qAbs(page.line() - before - 4) < 1.5, qPrintable(u"%1 was %2"_s.arg(page.line()).arg(before)));
        auto marked = [&]() {
            QStringList words;
            for (const auto &selection : page.edit()->extraSelections()) {
                words.append(selection.cursor.selectedText().trimmed());
            }
            return words.join(u'|');
        };
        QVERIFY2(marked().contains(u"First"_s) && marked().contains(u"there"_s), qPrintable(marked()));

        // It says so, as it is not in view
        const auto *bar = page.findChild<QWidget *>(u"changedPlaces"_s);
        const auto *said = bar->findChild<QLabel *>();
        QVERIFY(bar->isVisible());
        QCOMPARE(said->text(), u"Changed on disk: 2 places"_s);
        button(&page, u"Next"_s)->click();
        QVERIFY2(page.line() < 2, qPrintable(QString::number(page.line())));
        button(&page, u"Next"_s)->click();
        QCOMPARE(said->text(), u"Place 2 of 2"_s);
        QVERIFY2(qAbs(page.line() - 203) < 1.5, qPrintable(QString::number(page.line())));
        button(&page, u"Done"_s)->click();
        QVERIFY(!bar->isVisible());
        QCOMPARE(marked(), QString());
        changed.replace("Paragraph 50 is here.\n\n", "");
        write(path, changed);
        QTRY_VERIFY(bar->isVisible());
        QCOMPARE(said->text(), u"Changed on disk: 1 place"_s);
        button(&page, u"Next"_s)->click();
        QCOMPARE(said->text(), u"Place 1 of 1. Removed: Paragraph 50 is here."_s);
        button(&page, u"Done"_s)->click();

        changed.replace("First", "Firstly");
        write(path, changed);
        QTRY_VERIFY(marked().contains(u"First"_s));
        write(path, changed + "More\n"); // Again, and all of it is new for the user
        QTRY_VERIFY(marked().contains(u"More"_s));
        QVERIFY(marked().contains(u"First"_s));
        QTest::keyClick(page.edit(), Qt::Key_X);
        QVERIFY2(!marked().contains(u"First"_s), qPrintable(marked()));
        QVERIFY(!bar->isVisible());
    }
};

QTEST_MAIN(TestPage)
#include "test_page.moc"
