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

#include "repo.h"
#include "temprepo.h"
#include <QSignalSpy>

using namespace Qt::StringLiterals;

// That changes are noticed by themselves. The slow check is once a minute, so it does not help here.
class TestLive : public QObject
{
    Q_OBJECT

private:
    QThreadPool mPool;

    static void waitUntilWatched(Repo &repo)
    {
        QTRY_VERIFY(repo.watchedFolders() > 1);
        QTest::qWait(500);
    }

private slots:
    void files()
    {
        TempRepo temp;
        temp.write(u"src/a.txt"_s, "a\n");
        temp.write(u".gitignore"_s, "build\n*.log\n");
        temp.commit();
        Repo repo(temp.path, false, QString(), &mPool);
        QString newest;
        connect(&repo, &Repo::updated, this, [&](Repo *, const QSet<QString> &, const QString &file) { newest = file; });
        waitUntilWatched(repo);
        QVERIFY(repo.watchesAll());
        QCOMPARE(repo.state().fileCount, 0);

        temp.write(u"src/a.txt"_s, "b\n"); // Written in place
        QTRY_COMPARE_WITH_TIMEOUT(newest, u"src/a.txt"_s, 1500);

        temp.write(u"src/deep/er/new.txt"_s, "b\n"); // In folders that were just made
        QTRY_COMPARE_WITH_TIMEOUT(newest, u"src/deep/er/new.txt"_s, 1500);
        QTest::qWait(500);
        temp.write(u"src/deep/er/new.txt"_s, "c\nd\n");
        QTRY_COMPARE_WITH_TIMEOUT(repo.file(u"src/deep/er/new.txt"_s)->added, 2, 1500);

        QFile::remove(temp.path + u"/src/a.txt"_s);
        QTRY_COMPARE_WITH_TIMEOUT(repo.file(u"src/a.txt"_s)->status, 'D', 1500);
        QCOMPARE(newest, u"src/a.txt"_s);

        QVERIFY(QDir().rename(temp.path + u"/src/deep"_s, temp.path + u"/moved"_s));
        QTRY_VERIFY_WITH_TIMEOUT(repo.file(u"moved/er/new.txt"_s), 1500);
        QVERIFY(!repo.file(u"src/deep/er/new.txt"_s));
        QTest::qWait(500);
        temp.write(u"moved/er/new.txt"_s, "1\n2\n3\n");
        QTRY_COMPARE_WITH_TIMEOUT(repo.file(u"moved/er/new.txt"_s)->added, 3, 1500);

        temp.commit(); // Also by a commit
        QTRY_COMPARE_WITH_TIMEOUT(repo.state().fileCount, 0, 1500);
        temp.git({"checkout", "-q", "-b", "other"});
        QTRY_COMPARE_WITH_TIMEOUT(repo.state().branch, u"other"_s, 1500);

        // What is ignored is not watched
        const int count = repo.watchedFolders();
        temp.write(u"build/x/y"_s, "a");
        QTest::qWait(500);
        QCOMPARE(repo.watchedFolders(), count);
        QCOMPARE(repo.state().fileCount, 0);
    }

    // Changes that come all the time have to be shown while they come, and in few updates
    void manyChanges()
    {
        TempRepo temp;
        temp.write(u"src/a.txt"_s, "a\n");
        temp.commit();
        Repo repo(temp.path, false, QString(), &mPool);
        waitUntilWatched(repo);
        QSignalSpy spy(&repo, &Repo::updated);
        for (int i = 0; i < 200; i++) {
            temp.write(u"src/%1.txt"_s.arg(i), "a\n");
            QTest::qWait(5);
        }
        QVERIFY2(spy.size() >= 2 && spy.size() < 12, qPrintable(QString::number(spy.size())));
        QTRY_COMPARE_WITH_TIMEOUT(repo.state().fileCount, 200, 1500);
    }

    void committedInSteps()
    {
        TempRepo temp;
        temp.write(u"a.txt"_s, "a\n");
        temp.commit();
        temp.git({"checkout", "-q", "-b", "work"});
        Repo repo(temp.path, true, QString(), &mPool);
        QTRY_VERIFY(repo.watchedFolders() > 1);
        QTest::qWait(300);
        temp.write(u"b.txt"_s, "a\n");
        QTRY_COMPARE_WITH_TIMEOUT(repo.state().fileCount, 1, 1500);
        temp.commit();
        QTRY_COMPARE_WITH_TIMEOUT(repo.file(u"b.txt"_s)->status, 'A', 1500);
        repo.setCompare(false, QString());
        QTRY_COMPARE_WITH_TIMEOUT(repo.state().fileCount, 0, 1500);
    }

    void removedWorktree()
    {
        TempRepo temp;
        temp.write(u"a.txt"_s, "a\n");
        temp.commit();
        temp.git({"worktree", "add", "-q", "-b", "work", "../tree"});
        const QString path = QDir::cleanPath(temp.path + u"/../tree"_s);
        Repo repo(path, true, QString(), &mPool);
        waitUntilWatched(repo);
        temp.git({"worktree", "remove", "--force", "../tree"});
        QTRY_VERIFY_WITH_TIMEOUT(repo.state().missing, 2500);
        QCOMPARE(repo.state().fileCount, 0);

        temp.git({"worktree", "add", "-q", "../tree", "work"});
        QTRY_VERIFY_WITH_TIMEOUT(!repo.state().missing, 5000);
        waitUntilWatched(repo);
        QFile file(path + u"/a.txt"_s);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("b\n");
        file.close();
        QTRY_COMPARE_WITH_TIMEOUT(repo.state().fileCount, 1, 1500);
    }

    void paused()
    {
        TempRepo temp;
        temp.write(u"a.txt"_s, "a\n");
        temp.commit();
        Repo repo(temp.path, false, QString(), &mPool);
        waitUntilWatched(repo);
        repo.setPaused(true);
        temp.write(u"a.txt"_s, "b\n");
        QTest::qWait(600);
        QCOMPARE(repo.state().fileCount, 0);
        repo.setPaused(false);
        QTRY_COMPARE_WITH_TIMEOUT(repo.state().fileCount, 1, 1500);
    }

    void goneBeforeItIsDone()
    {
        TempRepo temp;
        temp.write(u"a.txt"_s, "a\n");
        for (int i = 0; i < 20; i++) {
            Repo repo(temp.path, true, QString(), &mPool);
            QTest::qWait(i);
        }
        mPool.waitForDone();
        QTest::qWait(10);
    }
};

QTEST_GUILESS_MAIN(TestLive)
#include "test_live.moc"
