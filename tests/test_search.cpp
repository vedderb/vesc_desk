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

#include "actionlog.h"
#include "searchdialog.h"
#include "temprepo.h"
#include "workspace.h"
#include <QLineEdit>
#include <QListWidget>
#include <QTabBar>
#include <QTest>

using namespace Qt::StringLiterals;

class TestSearch : public QObject
{
    Q_OBJECT

    static int score(const char *text, const char *word)
    {
        return fuzzyMatch(QString::fromUtf8(text), QString::fromUtf8(word)).score;
    }

private slots:
    void match()
    {
        QCOMPARE(fuzzyMatch(u"getHeatRate"_s, u"heatrate"_s).positions, QList<int>({3, 4, 5, 6, 7, 8, 9, 10}));
        QCOMPARE(fuzzyMatch(u"set_heat_rate"_s, u"hr"_s).positions, QList<int>({4, 9}));
        QCOMPARE(fuzzyMatch(u"other here"_s, u"here"_s).positions, QList<int>({6, 7, 8, 9}));
        QCOMPARE(score("abc", "acb"), -1);
        QCOMPARE(score("a", "ab"), -1);
        QCOMPARE(score("abc", ""), -1);
        QCOMPARE(score("a long line where nothing really fits together", "agnfr"), -1);
        // A whole word, the start of one, a part of one and letters with others between them
        QVERIFY(score("the heat is", "heat") > score("the heater is", "heat"));
        QVERIFY(score("the heater is", "heat") > score("the cheater is", "heat"));
        QVERIFY(score("the cheater is", "heat") > score("the h_e_a_t", "heat"));
        QVERIFY(score("Heat", "Heat") > score("heat", "Heat"));

        // One mistake
        for (const char *word : {"haet", "heta", "hheat", "hevat", "geat"}) {
            QCOMPARE(score("heat", word), -1);
            QVERIFY2(fuzzyMatch(u"heat"_s, QString::fromLatin1(word), true).score >= 0, word);
        }
        QCOMPARE(fuzzyMatch(u"heat"_s, u"cold"_s, true).score, -1);
    }

    void query()
    {
        SearchQuery query = parseQuery(u"heat .cpp  src/ rate:120"_s);
        QCOMPARE(query.words, QStringList({u"heat"_s, u"rate"_s}));
        QCOMPARE(query.line, 120);
        QVERIFY(query.fitsPath(u"a/src/heat.CPP"_s));
        QVERIFY(!query.fitsPath(u"a/src/heat.cpp.txt"_s));
        QVERIFY(!query.fitsPath(u"heat.cpp"_s));
        QCOMPARE(parseQuery(u"a::b"_s).words, QStringList({u"a::b"_s}));
        QVERIFY(parseQuery(u" "_s).isEmpty());

        auto score = [](const char *file, const char *text) {
            return matchFile(parseQuery(QString::fromUtf8(text)), QString::fromUtf8(file), 0).score;
        };
        QVERIFY(score("src/heat.cpp", "heat") > score("heat/src/other.cpp", "heat"));
        QVERIFY(score("src/mainwindow.cpp", "mwin") > 0);
        QCOMPARE(score("src/mainwindow.cpp", "mwin .h"), -1);
    }

    void lines()
    {
        TempRepo repo;
        repo.write(u"src/å heat.cpp"_s, "#include <a>\n\nfloat Kettle::heatRate(int liters)\n{\n    return heatRate(2) / 2;\n}\n\n"
                                        "void other()\n{\n    int x = heatRate(1);\n    // heat and\n    // rate\n}\n");
        repo.write(u"b.txt"_s, "The rate of heat\nheat_rate.\n" + QByteArray(1000, 'x') + "heat rate\n");
        repo.write(u".gitignore"_s, "ignored*\n");
        repo.write(u"ignored.txt"_s, "heatRate\n");
        repo.write(u"binary"_s, QByteArray("heatRate\0", 9));
        repo.commit("Know the heat rate");
        repo.write(u"new.py"_s, "def heat_rate(): pass\n");

        QList<SearchHit> hits = searchLines(repo.path, parseQuery(u"heatrate"_s), false, {});
        QCOMPARE(hits[0].file, u"src/å heat.cpp"_s); // Where it is defined comes first
        QCOMPARE(hits[0].line, 3);
        QCOMPARE(hits[0].text, u"float Kettle::heatRate(int liters)"_s);
        QStringList found;
        for (const SearchHit &hit : hits) {
            found.append(u"%1:%2"_s.arg(hit.file).arg(hit.line));
            if (hit.line == 5) {
                QCOMPARE(hit.function, u"float Kettle::heatRate(int liters)"_s);
                QCOMPARE(hit.text.mid(hit.positions[0], 8), u"heatRate"_s);
            } else if (hit.line == 10) {
                QCOMPARE(hit.function, u"void other()"_s);
            }
        }
        found.sort();
        // Also the other way to write it, and what is not committed
        QCOMPARE(found, QStringList({u"b.txt:2"_s, u"new.py:1"_s, u"src/å heat.cpp:10"_s, u"src/å heat.cpp:3"_s, u"src/å heat.cpp:5"_s}));

        QCOMPARE(searchLines(repo.path, parseQuery(u"rate heat"_s), false, {}).size(), 6);
        QCOMPARE(searchLines(repo.path, parseQuery(u"heatrate .py"_s), false, {}).size(), 1);
        QVERIFY(searchLines(repo.path, parseQuery(u"heatrtae"_s), false, {}).isEmpty());
        QVERIFY(searchLines(repo.path, parseQuery(u"heatrtae"_s), true, {}).size() >= 4);
        QCOMPARE(searchLines(repo.path, parseQuery(u"Kettle::heatRate(int"_s), false, {}).size(), 1);
        QVERIFY(searchLines(repo.path, parseQuery(u"-e"_s), false, {}).isEmpty());
        QVERIFY(searchLines(repo.path, parseQuery(u"[(*"_s), true, {}).isEmpty());
        QVERIFY(searchLines(repo.path, parseQuery(u"h"_s), false, {}).isEmpty());

        const QList<CommitInfo> commits = listSubjects(repo.path);
        QCOMPARE(commits.size(), 1);
        QVERIFY(matchCommit(parseQuery(u"heat know"_s), commits[0]).score > 0);
        QCOMPARE(matchCommit(parseQuery(commits[0].hash), commits[0]).score, 1000);
        QCOMPARE(matchCommit(parseQuery(u"cold"_s), commits[0]).score, -1);
    }

    void dialog()
    {
        TempRepo one(u"kettle"_s), two(u"toaster"_s);
        one.write(u"src/heat.cpp"_s, numbered(1, 100) + "void warmUp()\n{\n}\n" + numbered(101, 200));
        one.write(u"docs.md"_s, "warmUp\n");
        one.commit("Add warmUp");
        one.git({"worktree", "add", "-q", "-b", "work", "../kettle-work"});
        two.write(u"warm.cpp"_s, "int warmUp;\n");
        two.commit("Other");
        TempHome home;
        ActionLog::start();
        QTemporaryDir dir;
        Workspace window(dir.filePath(u"settings.ini"_s));
        window.show();
        window.addRepo(one.path);
        window.addRepo(QDir::cleanPath(one.path + u"/../kettle-work"_s));
        window.addRepo(two.path);
        window.setFollow(false);
        QTRY_VERIFY(std::all_of(window.model()->repos().cbegin(), window.model()->repos().cend(), [](const Repo *repo) {
            return repo->hasState();
        }));
        window.viewer()->open({window.model()->repos()[2], u"warm.cpp"_s, true});

        auto openSearch = [&]() {
            for (QAction *action : window.actions()) {
                if (action->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_P)) {
                    action->trigger();
                }
            }
            return window.findChild<SearchDialog *>();
        };
        QPointer<SearchDialog> dialog = openSearch();
        QVERIFY(dialog);
        auto *text = dialog->findChild<QLineEdit *>();
        auto *tabs = dialog->findChild<QTabBar *>();
        QTest::keyClicks(text, u"warmup"_s);
        // The definition is one row for both worktrees
        auto definition = [&]() {
            const auto &rows = dialog->rows();
            return std::find_if(rows.cbegin(), rows.cend(), [](const SearchDialog::Row &row) { return row.hit.line == 101; });
        };
        QTRY_VERIFY(definition() != dialog->rows().cend());
        QTRY_COMPARE(definition()->places.size(), 2);
        QTRY_VERIFY(tabs->tabText(3).startsWith(u"toaster  "_s));
        QCOMPARE(definition(), dialog->rows().cbegin());
        dialog->grab();

        // Its other place, which is in the worktree
        QTest::keyClick(text, Qt::Key_Right, Qt::AltModifier);
        QTest::keyClick(text, Qt::Key_Return);
        QTRY_VERIFY(!dialog);
        QCOMPARE(window.viewer()->current().repo->name(), u"kettle-work"_s);
        QCOMPARE(window.viewer()->current().path, u"src/heat.cpp"_s);
        QCOMPARE(window.viewer()->current().firstLine, 101);
        window.viewer()->goBack();
        QCOMPARE(window.viewer()->current().path, u"warm.cpp"_s);

        // The text is still there. Only one repository, and then as a list
        dialog = openSearch();
        text = dialog->findChild<QLineEdit *>();
        QCOMPARE(text->text(), u"warmup"_s);
        QTRY_VERIFY(definition() != dialog->rows().cend());
        QTest::keyClick(text, Qt::Key_Tab);
        QTRY_COMPARE(dialog->rows().size(), 3); // Two lines and the commit
        QTest::keyClick(text, Qt::Key_Return, Qt::ShiftModifier);
        QTRY_VERIFY(!dialog);
        QCOMPARE(window.findChild<QListWidget *>(u"places"_s)->count(), 3);

        // With a mistake
        dialog = openSearch();
        text = dialog->findChild<QLineEdit *>();
        text->setText(u"wramUp"_s);
        QTRY_VERIFY(definition() != dialog->rows().cend());
        text->setText(u"nothinglikethis"_s);
        QTRY_VERIFY(dialog->rows().isEmpty());
        QTest::keyClick(text, Qt::Key_Return);
        // The name of a repository says where to search, but not when it is the only word
        text->setText(u"toaster warmup"_s);
        QTRY_VERIFY(!dialog->rows().isEmpty());
        QTest::qWait(400);
        QCOMPARE(dialog->rows()[0].hit.file, u"warm.cpp"_s);
        text->setText(u"work"_s); // In the name of the branch
        QTest::qWait(400);
        QCOMPARE(dialog->rows().size(), 1);
        QCOMPARE(dialog->rows()[0].hit.kind, SearchHit::Repository);
        // Only a kind of file or a folder
        for (const QString &path : {u".cpp"_s, u"src/"_s}) {
            text->setText(path);
            QTRY_VERIFY(!dialog->rows().isEmpty());
            QVERIFY(dialog->rows()[0].hit.kind == SearchHit::File && dialog->rows()[0].hit.file.contains(path));
        }
        // The same text twice is two rows, with the one at the same place in the worktree
        one.write(u"src/twice.cpp"_s, "    return heat;\n}\n    return heat;\n");
        QFile::copy(one.path + u"/src/twice.cpp"_s, one.path + u"/../kettle-work/src/twice.cpp"_s);
        text->setText(u"return heat"_s);
        QTRY_COMPARE(dialog->rows().size(), 2);
        QTRY_COMPARE(dialog->rows()[1].places.size(), 2); // When the other repository has answered
        for (const SearchDialog::Row &row : dialog->rows()) {
            QCOMPARE(row.places.size(), 2);
            QCOMPARE(row.places[0].line, row.places[1].line);
        }
        delete dialog;
        QVERIFY(ActionLog::searchReport().contains(u"“warmup”: opened number 1"_s) || ActionLog::searchReport().contains(u"first hit was opened"_s));
    }
};

QTEST_MAIN(TestSearch)
#include "test_search.moc"
