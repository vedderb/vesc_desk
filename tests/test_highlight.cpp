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

#include "highlight.h"
#include <QTest>

using namespace Qt::StringLiterals;

class TestHighlight : public QObject
{
    Q_OBJECT

private:
    // The text with [style letter: ...] around each part
    static QString highlight(const QString &name, const QStringList &lines)
    {
        QStringList out;
        quint8 state = 0;
        for (const QString &line : lines) {
            QList<StyledPart> parts;
            state = highlightLine(languageOf(name), line, state, &parts);
            QString text;
            int pos = 0;
            for (const StyledPart &part : parts) {
                text += line.mid(pos, part.start - pos) + u'[' + QLatin1Char("csnktfpKh"[int(part.style)]) + u':'
                        + line.mid(part.start, part.length) + u']';
                pos = part.start + part.length;
            }
            out.append(text + line.mid(pos));
        }
        return out.join(u'\n');
    }

private slots:
    void languages_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QStringList>("lines");
        QTest::addColumn<QString>("expected");
        QTest::newRow("cpp") << u"a.cpp"_s
            << QStringList{u"#include <a> // x"_s, u"int a = 0x1'0f; /* b"_s, u"c */ QString s(\"x\\\"y\"); // d"_s, u"foo('a');"_s}
            << u"[p:#include][s: <a> // x]\n[k:int] a = [n:0x1'0f]; [c:/* b]\n[c:c */] [t:QString] s([s:\"x\\\"y\"]); [c:// d]\n"
               "[f:foo]([s:'a']);"_s.replace(u" s("_s, u" [f:s]("_s);
        QTest::newRow("long comment") << u"a.cpp"_s << QStringList{u"/*"_s, u"This is 1"_s, QString(), u"This for 2"_s, u"*/ int"_s}
            << u"[c:/*]\n[c:This is 1]\n\n[c:This for 2]\n[c:*/] [k:int]"_s;
        QTest::newRow("long string") << u"a.py"_s << QStringList{u"\"\"\"a"_s, QString(), u"for 1"_s, u"\"\"\" 1"_s}
            << u"[s:\"\"\"a]\n\n[s:for 1]\n[s:\"\"\"] [n:1]"_s;
        QTest::newRow("indented define") << u"a.h"_s << QStringList{u"  #define X 1"_s} << u"  [p:#define] [t:X] [n:1]"_s;
        QTest::newRow("qml") << u"A.qml"_s << QStringList{u"Item { width: 3; property int a: `x"_s, u"y` }"_s}
            << u"[t:Item] { [K:width]: [n:3]; [k:property] [k:int] [K:a]: [s:`x]\n[s:y`] }"_s;
        QTest::newRow("python") << u"a.py"_s << QStringList{u"def f(x): # c"_s, u"    \"\"\"doc"_s, u"  more\"\"\""_s, u"@b"_s}
            << u"[k:def] [f:f](x): [c:# c]\n    [s:\"\"\"doc]\n[s:  more\"\"\"]\n[p:@b]"_s;
        QTest::newRow("shell") << u"a.sh"_s << QStringList{u"if [ \"$a\" ]; then echo ${b#x} $# # c"_s}
            << u"[k:if] [ [s:\"$a\"] ]; [k:then] [k:echo] [t:${b#x}] [t:$#] [c:# c]"_s;
        QTest::newRow("json") << u"a.json"_s << QStringList{u"{\"a\": [\"b\", -1.5e3, true]}"_s}
            << u"{[K:\"a\"]: [[s:\"b\"], [n:-1.5e3], [k:true]]}"_s;
        QTest::newRow("lisp") << u"a.lisp"_s << QStringList{u"(defun f-1 (x) (str-merge \"a"_s, u"b\" \\#\" -1)) ; c"_s}
            << u"([k:defun] f-1 ([f:x]) ([f:str-merge] [s:\"a]\n[s:b\"] [s:\\#\"] [n:-1])) [c:; c]"_s;
        QTest::newRow("markdown") << u"README.md"_s << QStringList{u"# T"_s, u"- a `b`"_s, u"```"_s, u"# x"_s, u"```"_s}
            << u"[h:# T]\n[k:-] a [s:`b`]\n[p:```]\n[s:# x]\n[p:```]"_s;
        QTest::newRow("xml") << u"a.xml"_s << QStringList{u"<a b=\"c\">d</a> <!-- e"_s, u"f --> g"_s}
            << u"[k:<a] [K:b]=[s:\"c\"][k:>]d[k:</a][k:>] [c:<!-- e]\n[c:f -->] g"_s;
        QTest::newRow("config") << u"CMakeLists.txt"_s << QStringList{u"set(A \"b\") # c"_s} << u"[f:set](A [s:\"b\"]) [c:# c]"_s;
    }
    void languages()
    {
        QFETCH(QString, name);
        QFETCH(QStringList, lines);
        QFETCH(QString, expected);
        QCOMPARE(highlight(name, lines), expected);
    }

    void middleOfAFile()
    {
        QCOMPARE(guessState(Language::Cpp, {u" * text", u" */", u"int a;"}), highlightLine(Language::Cpp, u"/*", 0));
        QCOMPARE(guessState(Language::Cpp, {u"int a; /* b */"}), 0);
    }

    // Whatever is in the line, the parts are in it, in order and do not overlap
    void anyText()
    {
        const QString pieces = u"\"'`\\#/*<!-->=${}() ab_1-9.\t;:å[]"_s;
        const QStringList names{u"a.cpp"_s, u"a.qml"_s, u"a.py"_s, u"a.sh"_s, u"a.pro"_s, u"a.json"_s, u"a.lisp"_s, u"a.md"_s, u"a.xml"_s};
        quint32 random = 1;
        for (const QString &name : names) {
            const Language language = languageOf(name);
            QVERIFY(language != Language::None);
            quint8 state = 0;
            for (int i = 0; i < 20000; i++) {
                QString line;
                for (int j = i % 30; j > 0; j--) {
                    random = random * 1664525 + 1013904223;
                    line += pieces[int((random >> 16) % uint(pieces.size()))];
                }
                QList<StyledPart> parts;
                state = highlightLine(language, line, state, &parts);
                int pos = 0;
                for (const StyledPart &part : std::as_const(parts)) {
                    QVERIFY2(part.start >= pos && part.length > 0 && part.start + part.length <= line.size(), qPrintable(line));
                    pos = part.start + part.length;
                }
            }
        }
    }
};

QTEST_GUILESS_MAIN(TestHighlight)
#include "test_highlight.moc"
