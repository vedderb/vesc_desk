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

#include "repo.h"
#include "repomodel.h"
#include "keptterminals.h"
#include "shell.h"
#include "tabbar.h"
#include "temprepo.h"
#include "terminal.h"
#include "terminalhelp.h"
#include "pageview.h"
#include "terminalpanel.h"
#include "agentclient.h"
#include "tools.h"
#include <QPlainTextEdit>
#include <QClipboard>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QSplitter>
#include <QStackedWidget>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>
#include <csignal>

using namespace Qt::StringLiterals;

class TestTerminal : public QObject
{
    Q_OBJECT

private:
    // Without a program: the bytes are given, and what it would get is collected
    struct Screen {
        Terminal terminal;
        QByteArray typed;

        Screen()
        {
            QObject::connect(&terminal, &Terminal::typed, [this](const QByteArray &bytes) { typed += bytes; });
            terminal.resize(600, 300);
            terminal.show();
            terminal.setFocus();
        }
        void receive(const QByteArray &bytes)
        {
            QTRY_VERIFY(terminal.isUpToDate()); // It has its size
            terminal.receive(bytes);
            QTRY_VERIFY(terminal.isUpToDate());
        }
        QStringList lines() const
        {
            QStringList lines = terminal.text().split(u'\n');
            while (!lines.isEmpty() && lines.last().isEmpty()) {
                lines.removeLast();
            }
            return lines;
        }
        QByteArray press(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
        {
            typed.clear();
            QTest::keyClick(&terminal, Qt::Key(key), modifiers);
            return typed;
        }
        QPoint place(int column, int row) const // In the middle of a cell
        {
            const QSize size = terminal.viewport()->size();
            const QFontMetrics metrics(terminal.font());
            Q_UNUSED(size)
            return {3 + column * metrics.horizontalAdvance(u'M') + 2, 3 + row * int(metrics.height()) + metrics.height() / 2};
        }
    };

private slots:
    void text()
    {
        Screen screen;
        screen.receive("one\r\n\x1b[31mred\x1b[0m \xc3\xa5\xc3\xa4\xc3\xb6 \xe6\x97\xa5\xe6\x9c\xac e\xcc\x81|\r\n");
        QCOMPARE(screen.lines(), QStringList({u"one"_s, u"red åäö 日本 e\u0301|"_s}));
        screen.receive("\x1b[2J\x1b[Hnew");
        QCOMPARE(screen.lines(), QStringList(u"new"_s));
    }

    // Programs can print anything, such as when a binary file is shown
    void strangeBytes_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QString>("shown");
        QByteArray numbers = "1";
        for (int i = 2; i < 200; i++) {
            numbers += (i % 3 ? ';' : ':') + QByteArray::number(i);
        }
        QTest::newRow("many numbers") << "\x1b[" + numbers + "mok" << u"ok"_s;
        QTest::newRow("control character in UTF-8") << "ab\r\xc2\x85\x1b[K"_ba << u"\ufffd"_s;
        QTest::newRow("no such character") << "\xf4\x90\x80\x80\r\xf7\xbf\xbf\xbf\x1b[K"_ba << u"\ufffd"_s;
        QTest::newRow("only a mark repeated") << "\x1b[H\xcc\x81\x1b[bok"_ba << QString();
        QTest::newRow("wide one repeated") << "\r\xe6\x97\xa5\x1b[2b|"_ba << u"日日|"_s;
        QTest::newRow("wide one often") << "\r\xe6\x97\xa5\x1b[999b\x1b[2J\x1b[Hok"_ba << u"ok"_s;
        QTest::newRow("many that are cut") << QByteArray(20000, '\xe6') + "x\x1b[2J\x1b[3J\x1b[Hok" << u"ok"_s;
    }
    void strangeBytes()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QString, shown);
        for (int width : {600, 607, 614}) { // Also an odd number of columns
            Screen screen;
            screen.terminal.resize(width, 300);
            screen.receive(bytes);
            if (!shown.isEmpty()) {
                QVERIFY2(screen.lines() == QStringList(shown), qPrintable(screen.lines().join(u'|')));
            }
            Terminal other;
            other.resize(width, 300);
            QVERIFY(other.restore(screen.terminal.save()));
        }
    }

    // Output comes in pieces of any size
    void cutCharacters()
    {
        Screen screen;
        const QByteArray text = "abc\xe6\x97\xa5 x\xc3\xa5y\xf0\x9f\x98\x80.";
        for (const char byte : text) {
            screen.terminal.receive(QByteArray(1, byte));
        }
        screen.receive("\r\nd\xe6");
        screen.receive("\x97\xa5");
        QCOMPARE(screen.lines(), QStringList({QString::fromUtf8(text), u"d日"_s}));
    }

    // The command reset is what is typed when a program left everything in a strange state
    void reset()
    {
        Screen screen;
        screen.receive("before\x1b[?1049h\x1b[?1000h\x1b[?1006h\x1b[?5h\x1b[>1uinside");
        QVERIFY(screen.press(Qt::Key_C, Qt::ControlModifier) != "\x03");
        screen.receive("\x1b" "cafter");
        QCOMPARE(screen.lines(), QStringList(u"after"_s));
        QCOMPARE(screen.press(Qt::Key_C, Qt::ControlModifier), "\x03");
        screen.typed.clear();
        QTest::mouseClick(screen.terminal.viewport(), Qt::LeftButton, {}, screen.place(1, 0));
        QCOMPARE(screen.typed, QByteArray());
        screen.receive("\x1b" "c\x1b[>1u"); // Set after it
        QVERIFY(screen.press(Qt::Key_C, Qt::ControlModifier) != "\x03");
    }

    void links()
    {
        Screen screen;
        QSignalSpy clicked(&screen.terminal, &Terminal::linkClicked);
        const int columns = screen.terminal.cells().width();
        const QByteArray link = "https://example.com/" + QByteArray(columns, 'a') + "/日本/end";
        screen.receive("see " + link + " or src/日本.txt:12:\r\n");
        QTest::mouseClick(screen.terminal.viewport(), Qt::LeftButton, Qt::ControlModifier, screen.place(columns - 2, 0));
        QTest::mouseClick(screen.terminal.viewport(), Qt::LeftButton, Qt::ControlModifier, screen.place(2, 1));
        QCOMPARE(clicked.size(), 2);
        QCOMPARE(clicked[0][0].toString(), QString::fromUtf8(link));
        QCOMPARE(clicked[1][0].toString(), QString::fromUtf8(link));
        screen.receive("\x1b[2J\x1b[Hsrc/日本.txt:12:");
        QTest::mouseClick(screen.terminal.viewport(), Qt::LeftButton, Qt::ControlModifier, screen.place(5, 0));
        QCOMPARE(clicked.size(), 3);
        QCOMPARE(clicked[2][0].toString(), u"src/日本.txt:12"_s);
    }

    void history()
    {
        Screen screen;
        const QSize cells = screen.terminal.cells();
        const int rows = cells.height();
        QByteArray bytes;
        for (int i = 0; i < 200; i++) {
            bytes += "line " + QByteArray::number(i) + "\r\n";
        }
        screen.receive(bytes);
        QCOMPARE(screen.terminal.cells(), cells); // The scroll bar has its space already
        QStringList lines = screen.lines();
        QCOMPARE(lines.size(), 200);
        QCOMPARE(lines.first(), u"line 0"_s);
        QScrollBar *bar = screen.terminal.verticalScrollBar();
        QCOMPARE(bar->maximum(), 201 - rows);
        QCOMPARE(bar->value(), bar->maximum());

        // What the user reads stays there while more comes, and typing goes to the end
        bar->setValue(10);
        screen.receive("more\r\n");
        QCOMPARE(bar->value(), 10);
        screen.press(Qt::Key_A);
        QCOMPARE(bar->value(), bar->maximum());

        // A program that uses the whole screen leaves everything as it was
        screen.receive("\x1b[?1049h\x1b[2J\x1b[Hall of it");
        QCOMPARE(bar->maximum(), 0);
        screen.receive("\x1b[?1049l");
        QCOMPARE(screen.lines().size(), 201);

        screen.receive("\x1b[3J\x1b[2J\x1b[H");
        QCOMPARE(screen.lines(), QStringList());
    }

    // Other sizes neither lose nor repeat text
    void sizes()
    {
        Screen screen;
        QByteArray bytes;
        for (int i = 0; i < 100; i++) {
            bytes += "<" + QByteArray::number(i) + ">" + QByteArray(i % 9 * 20, 'x') + "\r\n";
        }
        screen.receive(bytes + "$ ");
        QRandomGenerator random(1);
        for (int i = 0; i < 30; i++) {
            const QSize before = screen.terminal.cells();
            screen.terminal.resize(random.bounded(150, 1200), random.bounded(60, 700));
            QTRY_VERIFY(screen.terminal.cells() != before);
            const QString text = screen.terminal.text();
            QCOMPARE(text.count(u'x'), 11 * 20 * 36); // Those that have 0 to 8 times 20 of them, and the last one has none
            for (int j = 0; j < 100; j++) {
                QVERIFY2(text.count(u"<%1>"_s.arg(j)) == 1, qPrintable(u"line %1 after size %2"_s.arg(j).arg(i)));
            }
        }
    }

    // The same with a line that starts above the screen, and numbers that are too large
    // Another window decides it
    void fixedSize()
    {
        Screen screen;
        const QSize fitting = screen.terminal.fittingCells();
        QCOMPARE(screen.terminal.cells(), fitting);
        const QSize larger = fitting + QSize(10, 10);
        screen.terminal.setFixedCells(larger);
        QCOMPARE(screen.terminal.cells(), larger);
        QCOMPARE(screen.terminal.fittingCells(), fitting);
        const QImage empty = screen.terminal.grab().toImage();
        screen.receive("\x1b[" + QByteArray::number(larger.height()) + ";1Hlast"); // The line with the cursor can be seen
        QVERIFY(screen.terminal.grab().toImage() != empty);
        const QPoint last = screen.place(1, fitting.height() - 1);
        QTest::mouseDClick(screen.terminal.viewport(), Qt::LeftButton, {}, last);
        QCOMPARE(screen.terminal.selectedText(), u"last"_s);
        // Every line can be scrolled to
        screen.receive("\x1b[2J\x1b[H\x1b[1;1Hfirst\x1b[" + QByteArray::number(larger.height()) + ";1H");
        QCOMPARE(screen.terminal.verticalScrollBar()->maximum(), larger.height() - fitting.height());
        QCOMPARE(screen.terminal.verticalScrollBar()->value(), screen.terminal.verticalScrollBar()->maximum());
        screen.terminal.verticalScrollBar()->setValue(0);
        QTest::mouseDClick(screen.terminal.viewport(), Qt::LeftButton, {}, screen.place(1, 0));
        QCOMPARE(screen.terminal.selectedText(), u"first"_s);
        screen.receive("\x1b[?1049h\x1b[" + QByteArray::number(larger.height()) + ";1H"); // Also in a program that uses all of it
        screen.typed.clear();
        const QPointF middle(50, 50);
        QWheelEvent wheel(middle, screen.terminal.viewport()->mapToGlobal(middle), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(screen.terminal.viewport(), &wheel);
        QVERIFY(screen.terminal.verticalScrollBar()->value() < screen.terminal.verticalScrollBar()->maximum() && screen.typed.isEmpty());
        screen.receive("\x1b[?1049l");
        screen.receive("\x1b[H"); // The cursor is at the top now
        QCOMPARE(screen.terminal.verticalScrollBar()->maximum(), 0);
        screen.terminal.resize(400, 200);
        QTest::qWait(100);
        QCOMPARE(screen.terminal.cells(), larger);
        screen.terminal.setFixedCells({});
        QCOMPARE(screen.terminal.cells(), screen.terminal.fittingCells());
        QVERIFY(screen.terminal.cells().width() < fitting.width());
    }

    // The program gets the answers from the one in the other window, and a copy can start again at any time
    void copy()
    {
        Screen screen, other;
        other.terminal.setIsCopy();
        other.terminal.resize(300, 200);
        QByteArray all;
        for (int i = 0; i < 100; i++) {
            all += "line " + QByteArray::number(i) + "\r\n";
        }
        const QByteArray questions = "\x1b[6n\x1b[c\x1b]11;?\x07\x1b[?u";
        screen.receive(all + questions);
        QVERIFY(!screen.typed.isEmpty());
        for (int i = 0; i < 2; i++) {
            other.typed.clear();
            QVERIFY(other.terminal.restore(screen.terminal.save()));
            QCOMPARE(other.terminal.cells(), screen.terminal.cells());
            QCOMPARE(other.terminal.text(), screen.terminal.text());
            other.receive(questions);
            QVERIFY(other.typed.isEmpty());
            other.receive("\x1b[?1049h\x1b[?1000hsomething else");
        }
        QCOMPARE(other.press(Qt::Key_Up), "\x1b[A");
        other.typed.clear();
        QSignalSpy wanted(&other.terminal, &Terminal::resetWanted);
        other.terminal.reset();
        QCOMPARE(wanted.size(), 1);
        QVERIFY(other.typed.isEmpty());
    }

    void longLine()
    {
        Screen screen;
        screen.receive("\x1b[99999999999999999999;99999999999999999999H\x1b]99999999999999999999;x\x07\x1b[H" + QByteArray(6000, 'y'));
        for (const QSize size : {QSize(500, 200), QSize(900, 400), QSize(300, 150), QSize(1100, 100), QSize(600, 300)}) {
            const QSize before = screen.terminal.cells();
            screen.terminal.resize(size);
            QTRY_VERIFY(screen.terminal.cells() != before);
            QCOMPARE(screen.terminal.text().count(u'y'), 6000);
        }

        // The history is wrapped for the width that there is, and what the user reads stays there
        screen.receive("\r\n" + QByteArray("end\r\n").repeated(50));
        QCOMPARE(screen.terminal.text().split(u'\n')[0].size(), 6000); // One line, not one for each row
        Screen reader;
        const int columns = reader.terminal.cells().width();
        reader.receive(QByteArray(6000, 'y') + "\r\n" + QByteArray("end\r\n").repeated(50));
        QScrollBar *bar = reader.terminal.verticalScrollBar();
        QTRY_COMPARE(bar->maximum(), bar->value());
        const int wrapped = (6000 + columns - 1) / columns;
        bar->setValue(wrapped); // The first "end"
        reader.terminal.resize(300, 200);
        QTRY_VERIFY(reader.terminal.cells().width() < columns);
        const int narrow = reader.terminal.cells().width();
        QCOMPARE(bar->value(), (6000 + narrow - 1) / narrow);
        QCOMPARE(reader.terminal.text().count(u'y'), 6000);

        screen.terminal.resize(300, 200);
        QTest::qWait(100);

        // Also while a program uses the whole screen, which is not what goes to the history
        screen.receive("\x1b[?1049h\x1b[Hzzzz");
        for (const QSize size : {QSize(300, 100), QSize(900, 400), QSize(200, 80)}) {
            const QSize before = screen.terminal.cells();
            screen.terminal.resize(size);
            QTRY_VERIFY(screen.terminal.cells() != before);
        }
        screen.receive("\x1b[?1049l");
        QCOMPARE(screen.terminal.text().count(u'y'), 6000);
        QCOMPARE(screen.terminal.text().count(u'z'), 0);
    }

    // The cursor that a program saved and the lines that it scrolls can be outside of a smaller terminal
    void smaller()
    {
        for (const QByteArray &before : {QByteArray("\x1b[14;60H\x1b[?1049h"), QByteArray("\x1b[12;14r\x1b[?6h")}) {
            Screen screen;
            screen.receive(before);
            const QSize size = screen.terminal.cells();
            screen.terminal.resize(200, 60);
            QTRY_VERIFY(screen.terminal.cells() != size);
            screen.receive("\x1b[?1049l\x1b[Hhere");
            QVERIFY(screen.terminal.text().contains(u"here"_s));
        }
    }

    void keys()
    {
        Screen screen;
        bool isInShell = true;
        screen.terminal.setIsInShell([&]() { return isInShell; });
        QCOMPARE(screen.press(Qt::Key_Return), "\r");
        QCOMPARE(screen.press(Qt::Key_Return, Qt::ShiftModifier), "\r");
        isInShell = false; // A new line in Claude Code
        QCOMPARE(screen.press(Qt::Key_Return, Qt::ShiftModifier), "\x1b\r");
        QCOMPARE(screen.press(Qt::Key_Backspace), "\x7f");
        QCOMPARE(screen.press(Qt::Key_Tab), "\t");
        QCOMPARE(screen.press(Qt::Key_Backtab, Qt::ShiftModifier), "\x1b[Z");
        QCOMPARE(screen.press(Qt::Key_Escape), "\x1b");
        QCOMPARE(screen.press(Qt::Key_C, Qt::ControlModifier), "\x03");
        QCOMPARE(screen.press(Qt::Key_R, Qt::ControlModifier), "\x12"); // And not what it does in the window
        QCOMPARE(screen.press(Qt::Key_Up), "\x1b[A");
        QCOMPARE(screen.press(Qt::Key_Right, Qt::ControlModifier), "\x1b[1;5C");
        QCOMPARE(screen.press(Qt::Key_F5), "\x1b[15~");
        QCOMPARE(screen.press(Qt::Key_F12), ""); // Hides the terminal
        QCOMPARE(screen.press(Qt::Key_Plus, Qt::ControlModifier), "");
        screen.receive("\x1b[?1h");
        QCOMPARE(screen.press(Qt::Key_Up), "\x1bOA");
        screen.typed.clear();
        QTest::keyClicks(&screen.terminal, u"aÅ/~"_s);
        QCOMPARE(QString::fromUtf8(screen.typed), u"aÅ/~"_s);
    }

    // With the protocol of kitty, that programs ask for
    void unambiguousKeys()
    {
        Screen screen;
        screen.receive("\x1b[?u");
        QCOMPARE(screen.typed, "\x1b[?0u");
        screen.receive("\x1b[>1u");
        QCOMPARE(screen.press(Qt::Key_Return), "\r");
        QCOMPARE(screen.press(Qt::Key_Return, Qt::ShiftModifier), "\x1b[13;2u");
        QCOMPARE(screen.press(Qt::Key_Escape), "\x1b[27u");
        QCOMPARE(screen.press(Qt::Key_C, Qt::ControlModifier), "\x1b[99;5u");
        QCOMPARE(screen.press(Qt::Key_A), "a");
        QCOMPARE(screen.press(Qt::Key_Up), "\x1b[A");
        screen.receive("\x1b[?1049h"); // Has its own
        QCOMPARE(screen.press(Qt::Key_Escape), "\x1b");
        screen.receive("\x1b[?1049l\x1b[<5u");
        QCOMPARE(screen.press(Qt::Key_Escape), "\x1b");
    }

    void questions()
    {
        Screen screen;
        screen.receive("\x1b[6n");
        QCOMPARE(screen.typed, "\x1b[1;1R");
        screen.typed.clear();
        screen.receive("\x1b]11;?\x1b\\");
        QVERIFY(screen.typed.startsWith("\x1b]11;rgb:"));
        screen.typed.clear();
        screen.receive("\x1b[?2026$p"); // Whether it can wait for all of a picture
        QCOMPARE(screen.typed, "\x1b[?2026;2$y");
    }

    // Text from somewhere else can not press keys
    void pastes()
    {
        Screen screen;
        screen.terminal.paste(u"one\ntwo\x1b[201~\x03"_s);
        QCOMPARE(screen.typed, "one\rtwo[201~");
        screen.typed.clear();
        screen.receive("\x1b[?2004h");
        screen.terminal.paste(u"rm\x1b[201~\n"_s);
        QCOMPARE(screen.typed, "\x1b[200~rm[201~\r\x1b[201~");
    }

    void selection()
    {
        Screen screen;
        const int columns = screen.terminal.cells().width();
        const QByteArray longLine = QByteArray(columns, 'a') + "bbb";
        screen.receive("see src/main.cpp:12 now\r\n" + longLine + "\r\nlast");
        QWidget *view = screen.terminal.viewport();
        QTest::mouseDClick(view, Qt::LeftButton, {}, screen.place(6, 0));
        QCOMPARE(screen.terminal.selectedText(), u"src/main.cpp:12"_s);

        // A line that was too long is one line
        QTest::mousePress(view, Qt::LeftButton, {}, screen.place(0, 1) - QPoint(2, 0));
        QTest::mouseMove(view, screen.place(4, 3));
        QTest::mouseRelease(view, Qt::LeftButton, {}, screen.place(4, 3));
        QCOMPARE(screen.terminal.selectedText(), QString::fromLatin1(longLine) + u"\nlast"_s);

        QSignalSpy links(&screen.terminal, &Terminal::linkClicked);
        QTest::mouseClick(view, Qt::LeftButton, Qt::ControlModifier, screen.place(6, 0));
        QCOMPARE(links.size(), 1);
        QCOMPARE(links[0][0].toString(), u"src/main.cpp:12"_s);

        // Programs that use the mouse get it, unless Shift is held
        screen.receive("\x1b[?1000h\x1b[?1006h");
        screen.typed.clear();
        QTest::mouseClick(view, Qt::LeftButton, {}, screen.place(1, 0));
        QCOMPARE(screen.typed, "\x1b[<0;2;1M\x1b[<0;2;1m");
    }

    // Another terminal goes on where the first one was
    // Text that is selected can be copied while a program goes on
    void selectionWhileItScrolls()
    {
        Screen screen;
        const int rows = screen.terminal.cells().height();
        for (int i = 0; i < rows - 1; i++) {
            screen.terminal.receive("line " + QByteArray::number(i) + "\r\n");
        }
        QTest::qWait(100);
        QTest::mouseDClick(screen.terminal.viewport(), Qt::LeftButton, {}, screen.place(0, 3));
        QTest::mouseRelease(screen.terminal.viewport(), Qt::LeftButton, {}, screen.place(0, 3));
        const QString selected = screen.terminal.selectedText();
        QCOMPARE(selected, u"line"_s);
        screen.receive("more\r\nand more\r\n");
        QTest::qWait(100);
        QCOMPARE(screen.terminal.selectedText(), selected);
        screen.receive("\x1b[2HINE"); // Now it is something else
        QTest::qWait(100);
        QCOMPARE(screen.terminal.selectedText(), QString());
        QCOMPARE(screen.terminal.selectedText(), QString());
    }

    void twoButtons()
    {
        Screen screen;
        screen.receive("\x1b[?1000h\x1b[?1006h");
        const QPoint pos = screen.place(0, 0);
        QTest::mousePress(screen.terminal.viewport(), Qt::LeftButton, {}, pos);
        QTest::mousePress(screen.terminal.viewport(), Qt::RightButton, {}, pos);
        QTest::mouseRelease(screen.terminal.viewport(), Qt::LeftButton, {}, pos);
        QTest::mouseRelease(screen.terminal.viewport(), Qt::RightButton, {}, pos);
        QCOMPARE(screen.typed, "\x1b[<0;1;1M\x1b[<2;1;1M\x1b[<0;1;1m\x1b[<2;1;1m");
    }

    void saved()
    {
        auto same = [](Screen &one) {
            Screen other;
            const QByteArray saved = one.terminal.save();
            if (!other.terminal.restore(saved)) {
                return u"not restored"_s;
            }
            if (!QTest::qWaitFor([&]() { return other.terminal.isUpToDate(); })) {
                return u"not drawn"_s;
            }
            auto picture = [](Screen &screen) {
                screen.terminal.activateWindow(); // The cursor looks different without the keyboard
                screen.terminal.setFocus();
                QTest::qWait(20);
                return screen.terminal.grab().toImage();
            };
            const QImage before = picture(one), after = picture(other);
            if (one.terminal.text() != other.terminal.text()) {
                return u"text: "_s + other.terminal.text();
            }
            // Both do the same with what comes next, and when the size changes
            for (Screen *screen : {&one, &other}) {
                screen->receive("next\x1b[5n\r\n");
                screen->terminal.resize(440, 260);
                if (!QTest::qWaitFor([&]() { return screen->terminal.isUpToDate(); })) {
                    return u"not drawn"_s;
                }
            }
            return before != after ? u"looks different"_s : one.terminal.text() != other.terminal.text() ? u"then: "_s + other.terminal.text()
                 : one.press(Qt::Key_Up) != other.press(Qt::Key_Up) ? u"keys"_s : QString();
        };
        {
            Screen screen;
            QCOMPARE(same(screen), QString());
        }
        {
            Screen screen;
            QByteArray bytes;
            for (int i = 0; i < 60; i++) {
                bytes += "\x1b[3" + QByteArray::number(i % 8) + "mline \x1b[1;4m" + QByteArray::number(i) + "\x1b[0m " + QByteArray(3 * i, 'x') + "\r\n";
            }
            bytes += "\x1b[38;2;10;200;30;48;5;17m \xc3\xa5 \xe6\x97\xa5\xe6\x9c\xac e\xcc\x81 \x1b[0;7;3;9mback\x1b[0m\x1b[3;5H";
            screen.receive(bytes);
            QCOMPARE(same(screen), QString());
        }
        {
            Screen screen; // Halves of wide characters
            screen.receive("\xe6\x97\xa5\xe6\x9c\xac end\x1b[1;2Hx");
            QCOMPARE(same(screen), QString());
        }
        {
            Screen screen; // Wrapped rows that are empty at the end, or altogether
            screen.receive(QByteArray(200, 'w') + "\x1b[1;20H\x1b[30X\x1b[1;50H\x1b[100X\x1b[2;1H\x1b[200X\x1b[5;1Hend");
            QCOMPARE(same(screen), QString());
        }
        {
            Screen screen; // A program with the whole screen, a region, other keys and a hidden cursor
            screen.receive("$ edit\r\nabove\x1b[?1049h\x1b[2J\x1b[H\x1b(0lqqk\x1b(B\x1b[2;8r\x1b[?1h\x1b[?25l\x1b[?1000h\x1b[?1006h\x1b[4;3Hin it");
            QCOMPARE(same(screen), QString());
            Screen other;
            QVERIFY(other.terminal.restore(screen.terminal.save()));
            other.receive("\x1b[?1049l");
            QCOMPARE(other.lines(), QStringList({u"$ edit"_s, u"above"_s}));
        }
        Screen screen;
        screen.receive("a\x1b[3");
        QVERIFY(!screen.terminal.isComplete());
        screen.receive("1m\xc3");
        QVERIFY(!screen.terminal.isComplete());
        screen.receive("\xa5");
        QVERIFY(screen.terminal.isComplete());
        const QByteArray saved = screen.terminal.save();
        QVERIFY(!Screen().terminal.restore(QByteArray()));
        QVERIFY(!Screen().terminal.restore(saved.left(saved.size() / 2)));
    }

    void takenOver()
    {
        QTemporaryDir dir;
        QByteArray received;
        KeptTerminal kept;
        {
            Shell shell;
            connect(&shell, &Shell::received, this, [&](const QByteArray &bytes) { received += bytes; });
            QVERIFY(shell.start(dir.path(), {77, 11}, {u"/bin/sh"_s}));
            shell.write("a=still; sleep 0.3; echo $a here\r");
            QTest::qWait(50);
            kept = shell.release();
            QVERIFY(kept.file >= 0 && kept.process > 0);
        }
        Shell shell;
        connect(&shell, &Shell::received, this, [&](const QByteArray &bytes) { received += bytes; });
        QSignalSpy ended(&shell, &Shell::ended);
        shell.takeOver(kept);
        QVERIFY(shell.isStarted());
        QTRY_VERIFY(received.contains("still here"));
        shell.write("sleep 30\r");
        QTRY_COMPARE(shell.running(), u"sleep"_s);
        shell.write("\x03");
        QTRY_VERIFY(shell.isInFront());
        shell.write("exit\r");
        QTRY_COMPARE(ended.size(), 1);

        // It ends with the one that has it now
        qint64 process = 0;
        {
            Shell first;
            QVERIFY(first.start(dir.path(), {77, 11}, {u"/bin/sh"_s}));
            kept = first.release();
            process = kept.process;
            QCOMPARE(kill(pid_t(process), 0), 0);
            Shell second;
            second.takeOver(kept);
        }
        QVERIFY(kill(pid_t(process), 0) != 0); // It is gone
    }

    void shell()
    {
        QTemporaryDir dir;
        Shell shell;
        QByteArray received;
        connect(&shell, &Shell::received, this, [&](const QByteArray &bytes) { received += bytes; });
        QSignalSpy ended(&shell, &Shell::ended);
        QVERIFY(shell.start(dir.path(), {77, 11}, {u"/bin/sh"_s}));
        shell.write("stty size; echo $TERM\r");
        QTRY_VERIFY2(received.contains("11 77") && received.contains("xterm-256color\r\n"), received.constData());
        QTRY_VERIFY(shell.isInFront());
        QCOMPARE(shell.running(), QString());
        QCOMPARE(QFileInfo(shell.folder()).canonicalFilePath(), QFileInfo(dir.path()).canonicalFilePath());
        shell.setSize({50, 20});
        shell.write("sleep 30\r");
        QTRY_COMPARE(shell.running(), u"sleep"_s);
        shell.write("\x03"); // Ctrl+C ends it
        QTRY_VERIFY(shell.isInFront() && shell.isIdle());
        shell.write("sleep 1\r");
        QTRY_COMPARE(shell.running(), u"sleep"_s);
        shell.write("echo typed ahead"); // Which is at the prompt after that
        QTRY_VERIFY(shell.isInFront());
        QVERIFY(!shell.isIdle());
        shell.write("\r");
        QVERIFY(shell.isIdle());
        received.clear();
        shell.write("stty size\r");
        QTRY_VERIFY(received.contains("20 50"));
        shell.write("exit\r");
        QTRY_COMPARE(ended.size(), 1);
    }

    void commands()
    {
        const QString id = u"0b1c2d3e-0000-4111-8222-abcdefabcdef"_s;
        QCOMPARE(resumeCommand({u"claude"_s, id}), u"claude --resume "_s + id);
        QCOMPARE(resumeCommand({u"claude"_s, QString()}), u"claude --continue"_s);
        QCOMPARE(resumeCommand({u"codex"_s, id}), u"codex resume "_s + id);
        QCOMPARE(resumeCommand({u"claude"_s, id + u"; ls"_s}), u"claude --continue"_s); // Nothing else is ever run
        QCOMPARE(resumeCommand({u"claude"_s, id + u'\n'}), u"claude --continue"_s);
        QCOMPARE(resumeCommand({u"ls"_s, id}), QString());
    }

    // Started by the user, it knows how to use the window that it is in
    void startAgent()
    {
        QTemporaryDir dir;
        QFile script(dir.filePath(u"claude"_s));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\nprintf '%s|' \"$VESC_DESK_TAB\" \"$PWD\" \"$@\" > \"$(dirname \"$0\")/started\"\nread line\n");
        script.close();
        script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("SHELL", "/bin/sh");
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", dir.path().toUtf8() + ':' + path);
        TempRepo one;
        QThreadPool pool;
        Repo repo(one.path, {}, &pool);
        RepoModel model;
        model.addRepo(&repo);
        {
            QSplitter splitter(Qt::Vertical);
            splitter.addWidget(new QWidget);
            auto *panel = new TerminalPanel(&model);
            panel->setTab(u"abc123"_s);
            panel->setSplitter(&splitter);
            splitter.addWidget(panel);
            splitter.resize(800, 600);
            splitter.show();
            QSettings settings(dir.filePath(u"state"_s), QSettings::IniFormat);
            panel->load(settings);
            const QSignalSpy started(panel, &TerminalPanel::agentStarted);
            panel->startTask(u"claude"_s, one.path, one.path);
            QCOMPARE(started.count(), 1);
            QVERIFY(panel->isOpen());
            const QString file = dir.filePath(u"started"_s);
            QTRY_VERIFY(QFileInfo(file).size() > 0);
            QFile result(file);
            QVERIFY(result.open(QIODevice::ReadOnly));
            QVERIFY(result.readAll().startsWith("abc123|" + QFileInfo(one.path).canonicalFilePath().toUtf8() + "|--append-system-prompt|"));
            QTRY_COMPARE(panel->programs().size(), 1);
            QCOMPARE(panel->findChild<TabBar *>()->count(), 1);
            panel->startTask(u"claude"_s, one.path, one.path); // Another one beside it
            QCOMPARE(panel->findChild<TabBar *>()->count(), 2);
        }
        qputenv("PATH", path);
        model.removeRepo(&repo);
    }

    // What installs something waits at the prompt, and the chats try again when it or a login ended
    void installAndLogIn()
    {
        QTemporaryDir dir;
        const auto write = [&](const QString &name, const QByteArray &text) {
            QFile script(dir.filePath(name));
            QVERIFY(script.open(QIODevice::WriteOnly) && script.write(text) > 0);
            script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        };
        const QByteArray path = qgetenv("PATH"), home = qgetenv("HOME"), data = qgetenv("XDG_DATA_HOME");
        qputenv("SHELL", "/bin/sh");
        qputenv("PATH", dir.path().toUtf8() + ":/usr/bin:/bin");
        qputenv("HOME", dir.path().toUtf8());
        qputenv("XDG_DATA_HOME", dir.path().toUtf8());
        QVERIFY(!tools::task(u"claude"_s).isStart);
        QVERIFY(tools::task(u"claude"_s).command.contains(u"claude.ai/install.sh"_s));
        QVERIFY(tools::task(u"rm -rf"_s).command.isEmpty() && tools::task(QString()).command.isEmpty() && tools::task(u"install/99"_s).command.isEmpty());
        // An alias in the settings of the shell has no file, and a shell that is not known does not say whether it is there
        write(u"alias"_s, "alias claude='true'\n");
        qputenv("ENV", dir.filePath(u"alias"_s).toUtf8());
        QCOMPARE(tools::tool(tools::Claude).file, u"claude"_s);
        QVERIFY(tools::task(u"claude"_s).isStart && tools::isClaudeLoggedIn(tools::Claude, u"claude"_s));
        write(u"alias"_s, "alias claude='false'\n");
        QVERIFY(!tools::isClaudeLoggedIn(tools::Claude, u"claude"_s));
        qunsetenv("ENV");
        write(u"csh"_s, "#!/bin/sh\nexit 1\n");
        qputenv("SHELL", dir.filePath(u"csh"_s).toUtf8());
        QVERIFY(tools::task(u"claude"_s).isStart);
        qputenv("SHELL", "/bin/sh");
        write(u".npmrc"_s, "prefix = ~/npm\n");
        QVERIFY(QDir(dir.path()).mkpath(u"npm/bin"_s));
        write(u"npm/bin/codex-acp"_s, "#!/bin/sh\n");
        QCOMPARE(tools::adapterFile(tools::agent(u"codex"_s)), dir.filePath(u"npm/bin/codex-acp"_s));

        // One that is still being unpacked is not there yet
        QVERIFY(QDir(dir.path()).mkpath(u"vesc_desk/agents/.new"_s));
        write(u"vesc_desk/agents/.new/claude-agent-acp"_s, "#!/bin/sh\n");
        QCOMPARE(tools::adapterFile(tools::agent(u"claude"_s)), QString());
        QVERIFY(QDir(dir.path()).mkpath(u"vesc_desk/agents/new"_s));
        write(u"vesc_desk/agents/new/claude-agent-acp"_s, "#!/bin/sh\n"); // It has a Claude Code that can log in
        QCOMPARE(tools::task(u"claude/login"_s).command, shellQuoted(dir.filePath(u"vesc_desk/agents/new/claude-agent-acp"_s)) + u" --cli auth login"_s);
        {
            RepoModel model;
            QSplitter splitter(Qt::Vertical);
            splitter.addWidget(new QWidget);
            auto *panel = new TerminalPanel(&model);
            panel->setSplitter(&splitter);
            splitter.addWidget(panel);
            splitter.resize(1200, 600);
            splitter.show();
            QSettings settings(dir.filePath(u"state"_s), QSettings::IniFormat);
            panel->load(settings);
            const QSignalSpy started(panel, &TerminalPanel::agentStarted), ended(panel, &TerminalPanel::taskEnded);
            QVERIFY(!panel->startTask(u"unknown"_s, QString(), dir.path()));
            const Terminal *terminal = panel->startTask(u"claude"_s, QString(), dir.path());
            QVERIFY(terminal);
            QTRY_COMPARE(panel->shared().last().writtenBy, u"VESC Desk"_s);
            QTRY_VERIFY(QString(terminal->text()).remove(u'\n').contains(u"claude.ai/install.sh | bash"_s));
            QVERIFY(terminal->text().startsWith(u"This command installs Claude Code"_s));
            QTest::qWait(300);
            QVERIFY(panel->shared().last().shell->isInFront() && panel->shared().last().program.isEmpty()); // Nothing ran it
            QCOMPARE(started.count(), 0);

            // It is not put behind what the user typed meanwhile
            Terminal *other = panel->startTask(tools::installTask(tools::Codex), QString(), dir.path());
            QVERIFY(other);
            panel->noticeUse(other);
            QTest::qWait(1500);
            QVERIFY(other->text().contains(u"installs Codex"_s) && !other->text().contains(u"install.sh"_s));

            // Now it is there, and not in the PATH of the shell
            QVERIFY(QDir(dir.path()).mkpath(u".local/bin"_s));
            write(u".local/bin/claude"_s, "#!/bin/sh\necho \"$@\" > $HOME/said\nsleep 1.5\n");
            const qsizetype before = panel->shared().size();
            panel->startTask(u"claude/login"_s, QString(), dir.path());
            QCOMPARE(panel->shared().size(), before + 1);
            QTRY_VERIFY(QFileInfo(dir.filePath(u"said"_s)).size() > 0);
            QCOMPARE(ended.count(), 0);
            QTRY_COMPARE(ended.count(), 1);
            QFile said(dir.filePath(u"said"_s));
            QVERIFY(said.open(QIODevice::ReadOnly));
            QCOMPARE(said.readAll(), "auth login\n");
        }
        qputenv("PATH", path);
        qputenv("HOME", home);
        data.isEmpty() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME", data);
    }

    // Agents write commands, and only the user runs them
    void writeCommand()
    {
        qputenv("SHELL", "/bin/sh");
        TempRepo one;
        QDir(one.path).mkdir(u"sub"_s);
        QThreadPool pool;
        Repo repo(one.path, {}, &pool);
        RepoModel model;
        model.addRepo(&repo);
        QWidget window;
        auto *splitter = new QSplitter(Qt::Vertical, &window);
        auto *edit = new QPlainTextEdit;
        splitter->addWidget(edit);
        auto *panel = new TerminalPanel(&model);
        panel->setSplitter(splitter);
        splitter->addWidget(panel);
        splitter->resize(800, 600);
        window.resize(800, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        edit->setFocus();
        QTemporaryDir dir;
        QSettings settings(dir.filePath(u"state"_s), QSettings::IniFormat);
        panel->load(settings);
        const auto *tabs = panel->findChild<TabBar *>();
        auto terminal = [&]() { return qobject_cast<Terminal *>(panel->findChild<QStackedWidget *>()->currentWidget()); };
        auto write = [&](const QString &command, const QString &folder) {
            QString result = u"waiting"_s;
            panel->writeCommand(command, folder, u"Tester"_s, [&result](const QString &error) { result = error; });
            [&]() { QTRY_VERIFY(result != "waiting"_L1); }();
            return result;
        };
        const QString file = one.path + u"/made"_s;

        // Nothing that could run by itself, or that is not what is seen
        for (const QString &wrong : {QString(), u"  "_s, u"touch made\n"_s, u"touch made\r"_s, u"a\tb"_s, u"\x1b[201~\r"_s, u"a\x03"_s, u"a\u0085"_s,
                                     u"a \u202e b"_s, u"a\u200bb"_s, u"a\u2028b"_s, u"a\u3164b"_s, u"a\u2800b"_s, u"a\u00a0b"_s, u"a\ufe0fb"_s, QString(1001, u'a')}) {
            QVERIFY2(!write(wrong, one.path).isEmpty(), qPrintable(wrong));
        }
        QVERIFY(!write(u"ls"_s, one.path + u"/nothing"_s).isEmpty());
        QVERIFY(!panel->isOpen());

        // It is there, and the user goes on where they were
        QCOMPARE(write(u"touch made; echo d\u00e5ne"_s, one.path), QString());
        QVERIFY(panel->isOpen());
        QCOMPARE(tabs->count(), 1);
        QCOMPARE(QApplication::focusWidget(), edit);
        QTRY_VERIFY(terminal()->text().contains(u"touch made; echo d\u00e5ne"_s));
        QVERIFY(tabs->tabText(0).contains(u"from Tester"_s));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        QTest::qWait(300);
        QVERIFY(!QFile::exists(file));

        // One at a time
        QVERIFY(write(u"ls"_s, one.path).contains(u"already"_s));
        terminal()->setFocus();
        QTest::keyClick(terminal(), Qt::Key_Return);
        QTRY_VERIFY(QFile::exists(file));
        QVERIFY(!tabs->tabText(0).contains(u"Tester"_s));

        // The user types in that one, so the next is in another that does not come in front of it
        Terminal *first = terminal();
        QTest::keyClicks(first, u"half"_s);
        QCOMPARE(write(u"echo two"_s, one.path), QString());
        QCOMPARE(tabs->count(), 2);
        QCOMPARE(terminal(), first);
        QCOMPARE(QApplication::focusWidget(), first);
        QVERIFY(!first->text().contains(u"two"_s));
        QVERIFY(tabs->tabText(1).contains(u"from Tester"_s));

        // When theirs ends the keyboard does not go to the one with the command
        QTest::keyClick(first, Qt::Key_U, Qt::ControlModifier);
        QTest::keyClicks(first, u"exit\r"_s);
        QTRY_COMPARE(tabs->count(), 1);
        QVERIFY(QApplication::focusWidget() != terminal());
        QTRY_VERIFY(terminal()->text().contains(u"echo two"_s));

        // In the folder that the agent is in, and not where the user is about to type
        terminal()->setFocus();
        QTest::keyClick(terminal(), Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(write(u"pwd > here"_s, one.path + u"/sub"_s), QString());
        QCOMPARE(tabs->count(), 2);
        panel->findChild<TabBar *>()->setCurrentIndex(1);
        QTest::keyClick(terminal(), Qt::Key_Return);
        QTRY_VERIFY(QFile::exists(one.path + u"/sub/here"_s));
        delete panel;
        model.removeRepo(&repo);
    }

    // Claude Code can move a conversation to a copy in the background, and only shows that then
    void moved()
    {
        const QTemporaryDir dir;
        const QByteArray configBefore = qgetenv("CLAUDE_CONFIG_DIR");
        qputenv("CLAUDE_CONFIG_DIR", dir.path().toUtf8());
        QDir(dir.path()).mkpath(u"sessions"_s);
        QDir(dir.path()).mkpath(u"projects/-some-folder"_s);
        auto write = [&](const QString &name, const QByteArray &text) {
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text);
        };
        write(u"claude"_s, "#!/bin/sh\nsleep 30\n");
        QFile::setPermissions(dir.filePath(u"claude"_s), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QProcess claude, shows, other;
        claude.start(dir.filePath(u"claude"_s), QStringList());
        shows.start(dir.filePath(u"claude"_s), {u"attach"_s, u"22222222"_s});
        other.start(u"sleep"_s, {u"30"_s});
        QVERIFY(claude.waitForStarted() && shows.waitForStarted() && other.waitForStarted());
        const QString first = u"11111111-0000-4111-8222-abcdefabcdef"_s, copy = u"22222222-0000-4111-8222-abcdefabcdef"_s;
        auto session = [&](const QProcess &process, const QString &id, const QByteArray &more) {
            write(u"sessions/%1.json"_s.arg(process.processId()), "{\"sessionId\":\"" + id.toUtf8() + "\"," + more + "}");
        };
        auto found = [&](const QString &before) { return findAgent(claude.processId(), {u"claude"_s, before}).id; };

        session(claude, first, "\"kind\":\"interactive\",\"promptedAt\":1000");
        QTRY_COMPARE(found(QString()), first);

        // Not one that has nothing to do with it
        session(other, copy, "\"kind\":\"bg\",\"startedAt\":2000");
        write(u"projects/-some-folder/%1.jsonl"_s.arg(copy), "{\"type\":\"mode\"}\n");
        QCOMPARE(found(QString()), first);
        write(u"projects/-some-folder/%1.jsonl"_s.arg(copy), "{\"type\":\"mode\"}\n{\"type\":\"derived-from\",\"sessions\":[{\"id\":\"" + first.toUtf8()
              + "\",\"via\":\"fork\"}]}\n");
        QCOMPARE(found(QString()), copy);
        QVERIFY(runsInBackground(copy) && !runsInBackground(first));

        // A copy that is not shown is another conversation, but the one that was shown goes on until something is written here
        session(other, copy, "\"kind\":\"bg\",\"startedAt\":2000,\"unwatched\":true");
        QCOMPARE(found(QString()), first);
        QCOMPARE(found(copy), copy);
        session(claude, first, "\"kind\":\"interactive\",\"promptedAt\":3000");
        QCOMPARE(found(copy), first);
        session(claude, first, "\"kind\":\"interactive\",\"promptedAt\":1000");

        // Claude ends those that nobody looks at after a while, and they can be started again
        QTRY_COMPARE(findAgent(shows.processId()).id, copy);
        other.kill();
        other.waitForFinished();
        QVERIFY(!runsInBackground(copy));
        QCOMPARE(found(copy), copy);
        for (QProcess *process : {&claude, &shows}) {
            process->kill();
            process->waitForFinished();
        }
        configBefore.isNull() ? qunsetenv("CLAUDE_CONFIG_DIR") : qputenv("CLAUDE_CONFIG_DIR", configBefore);
    }

    // An agent that ran when the program was closed goes on with its session
    void agent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath(u"config/sessions"_s);
        const QString id = u"0b1c2d3e-0000-4111-8222-abcdefabcdef"_s;
        QFile script(dir.filePath(u"claude"_s));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("#!/bin/sh\necho \"started $*\" >> \"$CLAUDE_CONFIG_DIR/log\"\n"
                     "echo \"{\\\"sessionId\\\":\\\"" + id.toLatin1() + "\\\"}\" > \"$CLAUDE_CONFIG_DIR/sessions/$$.json\"\n"
                     "echo ready\nread line\n");
        script.close();
        script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("SHELL", "/bin/sh");
        qputenv("CLAUDE_CONFIG_DIR", dir.filePath(u"config"_s).toUtf8());
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", dir.path().toUtf8() + ':' + path);
        auto log = [&]() {
            QFile file(dir.filePath(u"config/log"_s));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        TempRepo one;
        QThreadPool pool;
        Repo repo(one.path, {}, &pool);
        RepoModel model;
        model.addRepo(&repo);
        QSettings settings(dir.filePath(u"state"_s), QSettings::IniFormat);
        auto run = [&](auto check) {
            QSplitter splitter(Qt::Vertical);
            splitter.addWidget(new QWidget);
            auto *panel = new TerminalPanel(&model);
            panel->setSplitter(&splitter);
            splitter.addWidget(panel);
            splitter.resize(800, 600);
            splitter.show();
            panel->load(settings);
            check(panel);
            panel->save(settings);
        };
        auto terminal = [](TerminalPanel *panel) { return qobject_cast<Terminal *>(panel->findChild<QStackedWidget *>()->currentWidget()); };
        auto session = [&]() { return settings.value("terminals/1/session"_L1).toString(); };
        run([&](TerminalPanel *panel) {
            panel->setOpen(true);
            QTest::qWait(200);
            QTest::keyClicks(terminal(panel), u"claude\r"_s);
            QTRY_COMPARE(panel->programs().size(), 1);
            QTRY_VERIFY(panel->findChild<TabBar *>()->tabText(0).contains(u"claude"_s));
        });
        QCOMPARE(log(), "started \n");
        QCOMPARE(session(), id);
        run([&](TerminalPanel *panel) {
            QTRY_COMPARE(log(), "started \nstarted --resume " + id.toLatin1() + '\n');
            QTRY_COMPARE(panel->programs().size(), 1);
            QVERIFY(panel->programs()[0].isAgent);
            panel->setOpen(false);
        });

        // Not before the terminal is seen
        run([&](TerminalPanel *panel) {
            QTest::qWait(300);
            QCOMPARE(log().count("started"), 2);
            QVERIFY(panel->findChild<TabBar *>()->tabText(0).contains(u"claude"_s));
        });
        QCOMPARE(session(), id);

        // And not when the user ended it
        run([&](TerminalPanel *panel) {
            panel->setOpen(true);
            QTRY_COMPARE(log().count("started"), 3);
            QTRY_COMPARE(panel->programs().size(), 1);
            QTest::qWait(1500); // Until it was seen, or it would still count as starting
            QTest::keyClicks(terminal(panel), u"\r"_s);
            QTRY_VERIFY(panel->programs().isEmpty());
            QTRY_VERIFY_WITH_TIMEOUT((panel->save(settings), session().isEmpty()), 9000);
        });
        run([&](TerminalPanel *) { QTest::qWait(300); });
        QCOMPARE(log().count("started"), 3);
        qputenv("PATH", path);
        model.removeRepo(&repo);
    }

    void panel()
    {
        qputenv("SHELL", "/bin/sh");
        TempRepo one, two;
        QThreadPool pool;
        Repo first(one.path, {}, &pool), second(two.path, {}, &pool);
        RepoModel model;
        model.addRepo(&first);
        model.addRepo(&second);
        QTemporaryDir dir;
        QSettings settings(dir.filePath(u"state"_s), QSettings::IniFormat);
        int height = 0;
        auto make = [&](QSplitter &splitter) {
            splitter.setOrientation(Qt::Vertical);
            splitter.addWidget(new QWidget);
            auto *panel = new TerminalPanel(&model);
            panel->setSplitter(&splitter);
            splitter.addWidget(panel);
            splitter.setStretchFactor(0, 1);
            splitter.resize(800, 600);
            splitter.show();
            panel->load(settings);
            return panel;
        };
        {
            QSplitter splitter;
            TerminalPanel *panel = make(splitter);
            auto *tabs = panel->findChild<TabBar *>();
            QCOMPARE(tabs->count(), 2); // One for each repository
            QVERIFY(!panel->isOpen());
            QTRY_VERIFY(panel->height() < 60);

            auto *button = panel->findChild<QToolButton *>(u"terminalButton"_s);
            QTest::mouseClick(button, Qt::LeftButton);
            QVERIFY(panel->isOpen());
            QTRY_VERIFY(panel->height() > 200);
            QTRY_VERIFY(panel->programs().isEmpty());
            QTest::qWait(200);
            splitter.setSizes({300, 300});

            auto *terminal = qobject_cast<Terminal *>(panel->findChild<QStackedWidget *>()->currentWidget());
            QTest::keyClicks(terminal, u"echo ab$((1+1))\r"_s);
            QTRY_VERIFY2(terminal->text().contains(u"ab2"_s), qPrintable(terminal->text()));

            // The tab has the name of the folder where it is
            QCOMPARE(tabs->tabText(0), first.name());
            const auto color = [tabs]() { return tabs->tabIcon(0).pixmap(10).toImage(); };
            const QImage before = color();
            QTest::keyClicks(terminal, u"mkdir -p sub/deep && cd sub/deep\r"_s);
            QTRY_COMPARE(tabs->tabText(0), first.name() + u"/deep"_s);
            QCOMPARE(color(), before);
            QTest::keyClicks(terminal, u"cd %1\r"_s.arg(two.path));
            QTRY_COMPARE(tabs->tabText(0), second.name());
            QCOMPARE(color(), tabs->tabIcon(1).pixmap(10).toImage());
            QTest::keyClicks(terminal, u"cd /usr/share\r"_s);
            QTRY_COMPARE(tabs->tabText(0), u"share"_s);
            QVERIFY(tabs->tabIcon(0).isNull());
            QTest::keyClicks(terminal, u"cd /\r"_s);
            QTRY_COMPARE(tabs->tabText(0), u"/"_s);
            QVERIFY(panel->isOnePerRepo()); // It still belongs to the repository that it was opened for
            QTest::keyClicks(terminal, u"cd %1\r"_s.arg(one.path));
            QTRY_COMPARE(tabs->tabText(0), first.name());

            QTest::keyClick(terminal, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
            QCOMPARE(tabs->count(), 3);
            QCOMPARE(tabs->currentIndex(), 1); // Beside the one that it comes from
            panel->save(settings);
            height = panel->height();
        }
        {
            QSplitter splitter;
            TerminalPanel *panel = make(splitter);
            auto *tabs = panel->findChild<TabBar *>();
            QCOMPARE(tabs->count(), 3);
            QCOMPARE(tabs->currentIndex(), 1);
            QVERIFY(panel->isOpen());
            QTRY_COMPARE(panel->height(), height);
            panel->reset();
            QCOMPARE(tabs->count(), 2);

            QToolButton *help = nullptr;
            for (QToolButton *button : panel->findChildren<QToolButton *>()) {
                help = button->text() == "?"_L1 ? button : help;
            }
            QVERIFY(help && help->isVisible());
            help->click();
            help->click(); // It is there already
            QCOMPARE(panel->findChildren<TerminalHelp *>().size(), 1);
            QVERIFY(panel->findChild<PageView *>()->toPlainText().contains(u"Ctrl+Shift+C"_s));
            panel->findChild<TerminalHelp *>()->close();
            panel->setOpen(false);
            QVERIFY(!help->isVisible());
            QTRY_VERIFY(panel->height() < 60);
            panel->removeRepo(&second);
            model.removeRepo(&second);
            model.removeRepo(&first);
        }
    }
};

QTEST_MAIN(TestTerminal)
#include "test_terminal.moc"
