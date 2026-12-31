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

#include "config.h"
#include "mainwindow.h"
#include "workspace.h"
#include "reposet.h"
#include "temprepo.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QListWidget>
#include <QSettings>
#include <QTest>
#include <algorithm>

using namespace Qt::StringLiterals;

class TestRepoSet : public QObject
{
    Q_OBJECT

    static QString readFile(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    }
    static void writeFile(const QString &path, const QString &text)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text.toUtf8());
    }

private slots:
    void read()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath(u"docs"_s);
        QDir(dir.path()).mkpath(u"with space (1)"_s);
        const QString file = dir.filePath(u"docs/set.md"_s);
        writeFile(file, u"Text\n# The *project*\n\nSee [this](../firmware) and `../other`.\n\n"
                        "- [firmware](../firmware): Runs on the board\n  and talks to the program\n\n"
                        "* [tool](<../with space (1)>) – The program\n"
                        "- `../docs` These pages\n- `make all`\n- [page](https://example.com/a)\n- [this file](set.md)\n"
                        "- [part](#the-project)\n```\n- [example](../example)\n```\n1. [no](../no)\n+ [a](/abs/a%20b)\n"_s);
        const RepoSet set = readRepoSet(file);
        QCOMPARE(set.title, u"The *project*"_s);
        QCOMPARE(set.repos.size(), 4);
        QCOMPARE(set.repos[0].path, dir.filePath(u"firmware"_s));
        QCOMPARE(set.repos[0].about, u"Runs on the board and talks to the program"_s);
        QCOMPARE(set.repos[1].path, dir.filePath(u"with space (1)"_s));
        QCOMPARE(set.repos[1].about, u"The program"_s);
        QCOMPARE(set.repos[2].about, u"These pages"_s);
        QCOMPARE(set.repos[3].path, QDir(dir.path()).absoluteFilePath(u"/abs/a b"_s)); // With the drive on Windows
        QVERIFY(readRepoSet(dir.filePath(u"none.md"_s)).repos.isEmpty());
    }

    void write()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath(u"my set.md"_s);
        const QList<RepoSet::Entry> repos{{dir.filePath(u"a"_s), u"The first"_s}, {dir.filePath(u"b (2) 100%"_s), QString()}};
        QString error;
        QVERIFY(addToRepoSet(file, repos, &error));
        RepoSet set = readRepoSet(file);
        QCOMPARE(set.title, u"my set"_s);
        QCOMPARE(set.repos.size(), 2);
        QCOMPARE(set.repos[0].about, u"The first"_s);
        QCOMPARE(set.repos[1].path, repos[1].path);

        // What is there stays, and nothing is added twice
        const QString before = readFile(file);
        QVERIFY(addToRepoSet(file, repos + QList<RepoSet::Entry>{{dir.filePath(u"c"_s), QString()}}, &error));
        QCOMPARE(readFile(file), before + u"- [c](c)\n"_s);
        QVERIFY(!addToRepoSet(dir.filePath(u"none/set.md"_s), repos, &error));
        QVERIFY(!error.isEmpty());
    }

    void find()
    {
        TempHome home;
        TempRepo a(u"a"_s);
        QTemporaryDir dir;
        auto make = [&](const QString &name, qint64 age, const QString &target) {
            QDir().mkpath(QFileInfo(dir.filePath(name)).path());
            writeFile(dir.filePath(name), u"# %1\n- [a](%2)\n"_s.arg(QFileInfo(name).completeBaseName(), target));
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-age), QFileDevice::FileModificationTime));
        };
        make(u"above.md"_s, 300, a.path);
        make(u"here/one/two/three/deep.md"_s, 200, a.path);
        make(u"here/one/two/three/four/tooDeep.md"_s, 1, a.path);
        make(u"here/other.md"_s, 100, a.path);
        make(u"here/pages.md"_s, 1, u"one"_s); // A folder, but not a repository
        make(u"far/opened.md"_s, 50, a.path);
        make(u"far/never.md"_s, 1, a.path);
        QSettings(stateFileFor(dir.filePath(u"far/opened.md"_s)), QSettings::IniFormat)
            .setValue(u"set"_s, dir.filePath(u"far/opened.md"_s));
        QStringList titles;
        const QList<RepoSetFile> sets = findRepoSets(dir.filePath(u"here"_s), {});
        for (const RepoSetFile &set : sets) {
            titles.append(set.title);
        }
        QCOMPARE(titles, QStringList({u"opened"_s, u"other"_s, u"deep"_s, u"above"_s}));
        QCOMPARE(sets[0].repos, 1);

        // On the page that is there until something is open
        QDir::setCurrent(dir.filePath(u"here"_s));
        MainWindow window;
        window.show();
        auto *list = window.findChild<QListWidget *>(u"sets"_s);
        QVERIFY(list->isVisible());
        QTRY_COMPARE(list->count(), 4);
        emit list->itemClicked(list->item(1));
        QVERIFY(!list->isVisible());
        QCOMPARE(window.current()->title(), u"other"_s);
        QCOMPARE(window.current()->model()->repos().size(), 1);
        QDir::setCurrent(QDir::rootPath());
    }

    void window()
    {
        TempRepo a(u"a"_s), b(u"b"_s), c(u"c"_s);
        QTemporaryDir dir;
        const QString file = dir.filePath(u"set.md"_s);
        const QString settings = dir.filePath(u"set.vesc_desk"_s);
        const QString text = u"# Both\n- [a](%1): The first one\n- [b](%2)\n"_s;
        writeFile(file, text.arg(a.path, b.path));
        QSettings(settings, QSettings::IniFormat).setValue(u"set"_s, file);
        auto paths = [](const Workspace &window) {
            QStringList list;
            for (const Repo *repo : window.model()->repos()) {
                list.append(repo->path());
            }
            return list;
        };
        {
            Workspace window(settings);
            QVERIFY(window.title() == u"Both"_s);
            QCOMPARE(paths(window), QStringList({a.path, b.path}));
            QCOMPARE(window.model()->repos()[0]->about(), u"The first one"_s);
            window.addRepo(c.path);
            window.close();
        }
        // Another one in the file, and one is gone. What the user added stays.
        TempRepo d(u"d"_s);
        writeFile(file, text.arg(a.path, d.path));
        {
            Workspace window(settings);
            QCOMPARE(paths(window), QStringList({a.path, c.path, d.path}));
            window.close();
        }
        // Without the file it goes on with what was there
        QFile::remove(file);
        Workspace window(settings);
        QCOMPARE(paths(window), QStringList({a.path, c.path, d.path}));
    }
};

QTEST_MAIN(TestRepoSet)
#include "test_reposet.moc"
