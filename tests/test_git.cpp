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

#include "diff.h"
#include "search.h"
#include "temprepo.h"
#include <QDirIterator>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

class TestGit : public QObject
{
    Q_OBJECT

private:
    static RepoState read(const TempRepo &repo, bool wholeBranch = false, const QString &base = QString())
    {
        RepoState state;
        StateReader().read(repo.path, {wholeBranch, base}, state);
        return state;
    }
    static FileChange file(const RepoState &state, const QString &path)
    {
        for (const FileChange &file : state.files) {
            if (file.path == path) {
                return file;
            }
        }
        FileChange none;
        none.status = '-';
        return none;
    }
    static QStringList text(const Diff &diff)
    {
        QStringList list;
        for (const DiffLine &line : diff.lines) {
            list.append(QString(QLatin1Char(" +-@#i"[line.kind])) + line.text);
        }
        return list;
    }
    static Diff diff(const TempRepo &repo, const RepoState &state, const QString &path)
    {
        return readDiff({repo.path, state.against, {file(state, path)}, false});
    }

private slots:
    void noCommits()
    {
        TempRepo repo;
        QCOMPARE(read(repo).fileCount, 0);
        repo.write(u"a.txt"_s, "one\ntwo\n");
        repo.write(u"b.txt"_s, "one\n");
        repo.git({"add", "b.txt"});
        for (bool wholeBranch : {false, true}) {
            RepoState state = read(repo, wholeBranch);
            QCOMPARE(state.error, QString());
            QCOMPARE(state.branch, u"main"_s);
            QCOMPARE(state.operation, u"no commits yet"_s);
            QCOMPARE(state.fileCount, 2);
            QCOMPARE(file(state, u"a.txt"_s).status, '?');
            QCOMPARE(file(state, u"a.txt"_s).added, 2);
            QCOMPARE(file(state, u"b.txt"_s).status, 'A');
            QCOMPARE(text(diff(repo, state, u"b.txt"_s)), QStringList({u"@@@ -0,0 +1 @@"_s, u"+one"_s}));
        }
    }

    void uncommitted()
    {
        TempRepo repo;
        repo.write(u".gitignore"_s, "*.o\nbuild/\n");
        repo.write(u"changed.txt"_s, numbered(1, 20));
        repo.write(u"removed.txt"_s, "gone\n");
        repo.write(u"old name.txt"_s, numbered(1, 50));
        repo.write(u"staged.txt"_s, "a\n");
        repo.write(u"same.txt"_s, "a\n");
        repo.commit();
        repo.write(u"changed.txt"_s, numbered(1, 9) + "line ten\n" + numbered(11, 20) + "more\n");
        QFile::remove(repo.path + u"/removed.txt"_s);
        repo.git({"mv", "old name.txt", "new name.txt"});
        repo.write(u"staged.txt"_s, "b\n");
        repo.git({"add", "staged.txt"});
        repo.write(u"folder/new file å.txt"_s, "no line end");
        repo.write(u"a.o"_s, "ignored");
        repo.write(u"build/x"_s, "ignored");
        repo.write(u"binary.bin"_s, QByteArray("a\0b", 3));

        RepoState state = read(repo);
        QCOMPARE(state.error, QString());
        QCOMPARE(state.fileCount, 6);
        FileChange changed = file(state, u"changed.txt"_s);
        QCOMPARE(changed.status, 'M');
        QCOMPARE(changed.added, 2);
        QCOMPARE(changed.removed, 1);
        QCOMPARE(file(state, u"removed.txt"_s).status, 'D');
        QCOMPARE(file(state, u"new name.txt"_s).status, 'R');
        QCOMPARE(file(state, u"new name.txt"_s).oldPath, u"old name.txt"_s);
        QCOMPARE(file(state, u"staged.txt"_s).status, 'M');
        QCOMPARE(file(state, u"folder/new file å.txt"_s).added, 1);
        QVERIFY(file(state, u"binary.bin"_s).binary);

        Diff d = diff(repo, state, u"changed.txt"_s);
        QCOMPARE(text(d).mid(0, 6), QStringList({u"@@@ -7,7 +7,7 @@ line 6"_s, u" line 7"_s, u" line 8"_s,
                                                 u" line 9"_s, u"-line 10"_s, u"+line ten"_s}));
        QCOMPARE(d.lines[4].oldNumber, 10);
        QCOMPARE(d.lines[4].newNumber, 0);
        QCOMPARE(d.lines[5].newNumber, 10);
        QCOMPARE(d.lines[5].markStart, 5);
        QCOMPARE(d.lines[5].markLength, 3);
        QCOMPARE(d.lines.last().newNumber, 21);
        QCOMPARE(text(diff(repo, state, u"removed.txt"_s)), QStringList({u"@@@ -1 +0,0 @@"_s, u"-gone"_s}));
        QCOMPARE(text(diff(repo, state, u"new name.txt"_s)), QStringList({u"iRenamed from old name.txt"_s}));
        QCOMPARE(text(diff(repo, state, u"folder/new file å.txt"_s)), QStringList({u"+no line end"_s}));
        QCOMPARE(text(diff(repo, state, u"binary.bin"_s)).size(), 1);

        Diff all = readDiff({repo.path, state.against, state.files, true});
        QStringList headers = text(all).filter(QRegularExpression(u"^#"_s));
        QCOMPARE(headers, QStringList({u"#binary.bin"_s, u"#changed.txt"_s, u"#folder/new file å.txt"_s,
                                       u"#new name.txt"_s, u"#removed.txt"_s, u"#staged.txt"_s}));
        QVERIFY(text(all).contains(u"+line ten"_s));
        QVERIFY(text(all).contains(u"+no line end"_s));
    }

    void wholeBranch()
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        repo.commit();
        repo.git({"checkout", "-q", "-b", "work"});
        repo.write(u"committed.txt"_s, "1\n");
        repo.commit();
        repo.write(u"a.txt"_s, "b\n");
        repo.write(u"new.txt"_s, "1\n");

        QCOMPARE(read(repo).fileCount, 2);
        RepoState state = read(repo, true);
        QCOMPARE(state.base, u"main"_s);
        QCOMPARE(state.branch, u"work"_s);
        QCOMPARE(state.fileCount, 3);
        QCOMPARE(file(state, u"committed.txt"_s).status, 'A');

        // What is new on the base is not a change of the branch
        repo.git({"stash", "-q", "-u"});
        repo.git({"checkout", "-q", "main"});
        repo.write(u"on main.txt"_s, "other\n");
        repo.commit();
        repo.git({"checkout", "-q", "work"});
        QCOMPARE(read(repo, true).fileCount, 1);

        state = read(repo, true, u"HEAD~1"_s);
        QCOMPARE(state.base, u"HEAD~1"_s);
        QCOMPARE(state.fileCount, 1);
        // With what is new on the other branch it is removed here, and nothing in the repository changed for that
        const auto direct = [&repo](const QString &base) {
            RepoState state;
            StateReader().read(repo.path, {true, base, true}, state);
            return state;
        };
        for (const QString &base : {QString(), u"main"_s}) {
            state = direct(base);
            QCOMPARE(state.base, u"main"_s);
            QCOMPARE(state.fileCount, 2);
            QCOMPARE(file(state, u"on main.txt"_s).status, 'D');
            QCOMPARE(file(state, u"committed.txt"_s).status, 'A');
        }
        state = read(repo, true, u"not there"_s);
        QCOMPARE(state.error, u"not there was not found"_s);
        QCOMPARE(state.fileCount, 0);
    }

    void untracked()
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        repo.commit();
        repo.write(u"a.txt"_s, "b\n");
        repo.write(u"new.txt"_s, "1\n");
        repo.write(u"added.txt"_s, "1\n");
        repo.git({"add", "added.txt"});
        StateReader reader;
        RepoState state;
        QVERIFY(reader.read(repo.path, {}, state));
        QCOMPARE(state.fileCount, 3);
        Compare compare;
        compare.untracked = false;
        state = RepoState();
        QVERIFY(reader.read(repo.path, compare, state));
        QCOMPARE(state.fileCount, 2);
        QCOMPARE(file(state, u"added.txt"_s).status, 'A');
        QCOMPARE(file(state, u"new.txt"_s).status, '-');
    }

    // Only what is in one folder. The rest is known, as it can be open.
    void oneFolder()
    {
        TempRepo repo;
        repo.write(u"app/a.txt"_s, "a\n");
        repo.write(u"app two/b.txt"_s, "b\n");
        repo.write(u"moved.txt"_s, "1\n2\n3\n4\n5\n");
        repo.commit();
        repo.git({"checkout", "-q", "-b", "work"});
        repo.write(u"app/a.txt"_s, "a\na\n");
        repo.write(u"app two/b.txt"_s, "b\nb\n");
        repo.commit("Both");
        repo.write(u"app two/b.txt"_s, "b\nb\nb\n");
        repo.commit("Only two");
        repo.git({"mv", "moved.txt", "app/moved.txt"});
        repo.write(u"app/new.txt"_s, "1\n");
        repo.write(u"new.txt"_s, "1\n");
        Compare compare;
        compare.folder = u"app"_s;
        StateReader reader;
        RepoState state;
        QVERIFY(reader.read(repo.path, compare, state));
        QStringList names;
        for (const FileChange &one : std::as_const(state.files)) {
            names.append(one.path);
        }
        names.sort();
        QCOMPARE(names, QStringList({u"app/a.txt"_s, u"app/moved.txt"_s, u"app/new.txt"_s}));
        QCOMPARE(state.fileCount, 3);
        QCOMPARE(state.others.size(), 2);

        // A change outside of it is still noticed
        repo.write(u"new.txt"_s, "1\n2\n");
        QVERIFY(reader.read(repo.path, compare, state));

        QList<Commit> commits = listCommits(repo.path, state.against, 10, u"app"_s);
        QCOMPARE(commits.size(), 1);
        QCOMPARE(commits[0].subject, u"Both"_s);
        QCOMPARE(commits[0].files.size(), 1);
        QCOMPARE(commits[0].files[0].path, u"app/a.txt"_s);
        commits = listCommits(repo.path, state.against, 10);
        QCOMPARE(commits.size(), 2);

        DiffRequest request;
        request.path = repo.path;
        request.commit = commits[1].hash;
        request.folder = u"app"_s;
        QString text;
        Diff diff = readDiff(request);
        for (const DiffLine &line : std::as_const(diff.lines)) {
            text += line.text + u'\n';
        }
        QVERIFY(text.contains(u"Both"_s) && text.contains(u"app/a.txt"_s));
        QVERIFY(!text.contains(u"b.txt"_s));
        request.commit = commits[0].hash;
        QVERIFY(readDiff(request).error.contains(u"changes nothing in app"_s));

        compare.folder.clear();
        QVERIFY(reader.read(repo.path, compare, state));
        QCOMPARE(state.fileCount, 5);
        QVERIFY(state.others.isEmpty());
    }

    // The local main can be older than the one on the remote that the branch was made from
    void closestBase()
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        repo.commit();
        repo.git({"checkout", "-q", "-b", "work"});
        repo.write(u"from others.txt"_s, "1\n");
        repo.commit();
        repo.git({"update-ref", "refs/remotes/origin/main", "HEAD"});
        repo.write(u"mine.txt"_s, "1\n");
        repo.commit();
        RepoState state = read(repo, true);
        QCOMPARE(state.base, u"origin/main"_s);
        QCOMPARE(state.fileCount, 1);
        QCOMPARE(state.files[0].path, u"mine.txt"_s);

        // On main itself it is what was not pushed
        repo.git({"checkout", "-q", "-B", "main"});
        state = read(repo, true);
        QCOMPARE(state.base, u"origin/main"_s);
        QCOMPARE(state.fileCount, 1);
    }

    void detachedAndMerge()
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        repo.commit();
        repo.git({"checkout", "-q", "-b", "work"});
        repo.write(u"a.txt"_s, "work\n");
        repo.commit();
        repo.git({"checkout", "-q", "main"});
        repo.write(u"a.txt"_s, "main\n");
        repo.commit();

        repo.git({"checkout", "-q", "--detach"});
        QVERIFY(read(repo).branch.startsWith(u"detached at "_s));

        repo.git({"checkout", "-q", "main"});
        repo.git({"merge", "-q", "work"});
        RepoState state = read(repo);
        QCOMPARE(state.operation, u"merging"_s);
        QCOMPARE(state.fileCount, 1);
        QCOMPARE(state.files[0].status, 'U');
        QStringList lines = text(diff(repo, state, u"a.txt"_s));
        QVERIFY(lines.contains(u"+<<<<<<< HEAD"_s));
        QVERIFY(lines.contains(u"+work"_s));
        repo.git({"merge", "--abort"});

        repo.git({"checkout", "-q", "work"});
        repo.git({"rebase", "-q", "main"});
        state = read(repo);
        QCOMPARE(state.operation, u"rebasing"_s);
        QCOMPARE(state.branch, u"work"_s);
        QCOMPARE(state.files[0].status, 'U');
    }

    void modeLinkAndEmpty()
    {
        TempRepo repo;
        repo.write(u"run.sh"_s, "a\n");
        repo.commit();
        QFile::setPermissions(repo.path + u"/run.sh"_s, QFile::Permissions(0x7755));
        QFile::link(u"run.sh"_s, repo.path + u"/link"_s);
        repo.write(u"empty"_s, "");
        repo.write(u"empty staged"_s, "");
        repo.git({"add", "empty staged"});
        RepoState state = read(repo);
        QCOMPARE(state.fileCount, 4);
        QCOMPARE(text(diff(repo, state, u"run.sh"_s)), QStringList({u"iMode changed from 100644 to 100755"_s}));
        QCOMPARE(text(diff(repo, state, u"link"_s)).last(), u"+run.sh"_s);
        QCOMPARE(text(diff(repo, state, u"empty"_s)), QStringList({u"iEmpty file"_s}));
        QCOMPARE(text(diff(repo, state, u"empty staged"_s)), QStringList({u"iEmpty file"_s}));
    }

    // One line of the diff must be one line of the text, whatever is in it
    void strangeLines()
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, "-- a\n++ b\n");
        repo.write(u"crlf.txt"_s, "a\r\nb\r\n");
        repo.write(u"name\twith \"tab\".txt"_s, "a\n");
        repo.write(u"å.txt"_s, "a\n");
        repo.write(u"\"å\".txt"_s, numbered(1, 50));
        repo.commit();
        repo.write(u"å.txt"_s, "b\n");
        repo.git({"mv", "\"å\".txt", "\"ö\\.txt"});
        repo.write(u"a.txt"_s, "a\rb\fc\xe2\x80\xa8" "d\xff\n@@ -1 +1 @@\ndiff --git a/x b/x\n");
        repo.write(u"crlf.txt"_s, "a\r\nc\r\n");
        repo.write(u"name\twith \"tab\".txt"_s, "b\n");
        RepoState state = read(repo);
        QStringList lines = text(diff(repo, state, u"a.txt"_s));
        QCOMPARE(lines.size(), 6);
        QCOMPARE(lines[1], u"--- a"_s);
        QCOMPARE(lines[2], u"-++ b"_s);
        QCOMPARE(lines[3], u"+a␍b␌c\ufffdd\ufffd"_s);
        QCOMPARE(lines[5], u"+diff --git a/x b/x"_s);
        QCOMPARE(text(diff(repo, state, u"crlf.txt"_s)).mid(1), QStringList({u" a"_s, u"-b"_s, u"+c"_s}));
        QCOMPARE(text(diff(repo, state, u"name\twith \"tab\".txt"_s)).mid(1), QStringList({u"-a"_s, u"+b"_s}));

        QCOMPARE(text(diff(repo, state, u"å.txt"_s)).mid(1), QStringList({u"-a"_s, u"+b"_s}));
        QCOMPARE(text(diff(repo, state, u"\"ö\\.txt"_s)), QStringList({u"iRenamed from \"å\".txt"_s}));

        repo.write(u"crlf.txt"_s, "a\nb\r\n");
        QCOMPARE(text(diff(repo, read(repo), u"crlf.txt"_s)).mid(1), QStringList({u"-a␍"_s, u"+a"_s, u" b"_s}));
    }

    void largeDiffs()
    {
        TempRepo repo;
        repo.write(u"generated.txt"_s, "a\n");
        repo.write(u"z.txt"_s, "a\n");
        repo.commit();
        repo.write(u"generated.txt"_s, numbered(1, 200000));
        repo.write(u"long line.txt"_s, QByteArray(3000000, 'x'));
        repo.write(u"z.txt"_s, "b\n");
        RepoState state = read(repo);
        QCOMPARE(file(state, u"generated.txt"_s).added, 200000);

        Diff one = diff(repo, state, u"generated.txt"_s);
        QCOMPARE(one.lines.size(), 50001);
        QCOMPARE(one.lines.last().kind, DiffLine::Info);
        QVERIFY(diff(repo, state, u"long line.txt"_s).lines[0].text.size() < 3000);

        Diff all = readDiff({repo.path, state.against, state.files, true});
        QVERIFY(all.lines.size() < 20);
        QVERIFY(text(all).contains(u"+b"_s)); // The small one is still there
    }

    void manyFiles()
    {
        TempRepo repo;
        for (int i = 0; i < 2500; i++) {
            repo.write(u"%1.txt"_s.arg(i), "a\n");
        }
        RepoState state = read(repo);
        QCOMPARE(state.fileCount, 2500);
        QCOMPARE(state.files.size(), RepoState::maxFiles);
    }

    void nestedRepositories()
    {
        TempRepo repo;
        repo.write(u"src/a.txt"_s, "a\n");
        repo.write(u".gitignore"_s, "build\n");
        repo.commit();
        repo.write(u"build/deep/x"_s, "a\n");
        QDir().mkpath(repo.path + u"/empty"_s);
        repo.git({"worktree", "add", "-q", "-b", "work", "trees/work"});
        QCOMPARE(read(repo).fileCount, 0);

        bool complete = false;
        QStringList folders = listFolders(repo.path, complete);
        folders.sort();
        QVERIFY(complete);
        QCOMPARE(folders, QStringList({repo.path, repo.path + u"/empty"_s, repo.path + u"/src"_s,
                                       repo.path + u"/trees"_s}));

        QList<Worktree> trees = listWorktrees(repo.path + u"/trees/work/src"_s);
        QCOMPARE(trees.size(), 2);
        QCOMPARE(trees[1].path, repo.path + u"/trees/work"_s);
        QCOMPARE(trees[1].branch, u"work"_s);
        QCOMPARE(findRepository(repo.path + u"/trees/work/src"_s), repo.path + u"/trees/work"_s);
        const QList<Branch> branches = listBranches(repo.path);
        QCOMPARE(branches.size(), 2);
        QVERIFY(qAbs(branches[0].changed - QDateTime::currentMSecsSinceEpoch()) < 60000);

        RepoState state;
        StateReader().read(trees[1].path, {}, state);
        QCOMPARE(state.project, u"repo"_s);
        QCOMPARE(state.base, u"main"_s);
    }

    void onlyNewStates()
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        repo.write(u"b.txt"_s, "a\n");
        repo.commit();
        StateReader reader;
        RepoState state;
        QVERIFY(reader.read(repo.path, Compare{false}, state));
        QVERIFY(!reader.read(repo.path, Compare{false}, state));
        repo.write(u"a.txt"_s, "b\n");
        QVERIFY(reader.read(repo.path, Compare{false}, state));
        QVERIFY(!reader.read(repo.path, Compare{false}, state));
        QTest::qWait(20);
        repo.write(u"a.txt"_s, "c\n"); // The same size and as many lines
        QVERIFY(reader.read(repo.path, Compare{false}, state));

        // The one that is removed now is the last change
        QTest::qWait(20);
        QFile::remove(repo.path + u"/b.txt"_s);
        QVERIFY(reader.read(repo.path, Compare{false}, state));
        QCOMPARE(state.files[0].path, u"b.txt"_s);
        QVERIFY(state.files[0].changed > state.files[1].changed);

        QVERIFY(QDir(repo.path).removeRecursively());
        QVERIFY(reader.read(repo.path, Compare{false}, state));
        QVERIFY(state.missing);
        QVERIFY(!reader.read(repo.path, Compare{false}, state));
    }

    // Nothing in the repository may be written, not even the index to refresh it
    void onlyReads()
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        repo.write(u"å.bin"_s, QByteArray("a\0b", 3));
        repo.commit();
        QTest::qWait(1100); // Now git status would normally write the index
        repo.write(u"a.txt"_s, "a\n");
        repo.write(u"å.bin"_s, QByteArray("a\0b", 3));
        repo.write(u"b.txt"_s, "a\n");
        auto snapshot = [&]() {
            QStringList list;
            QDirIterator it(repo.path, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                QFileInfo info = it.nextFileInfo();
                list.append(info.filePath() + u' ' + QString::number(info.lastModified().toMSecsSinceEpoch()) + u' '
                            + QString::number(info.metadataChangeTime().toMSecsSinceEpoch()));
            }
            list.sort();
            return list;
        };
        const QStringList before = snapshot();
        for (bool wholeBranch : {false, true}) {
            RepoState state = read(repo, wholeBranch);
            QCOMPARE(state.fileCount, 1);
            readDiff({repo.path, state.against, state.files, true});
        }
        bool complete;
        listFolders(repo.path, complete);
        listWorktrees(repo.path);
        listBranches(repo.path);
        listCommits(repo.path);
        searchLines(repo.path, parseQuery(u"text"_s), true, {});
        QCOMPARE(snapshot(), before);
    }
};

QTEST_GUILESS_MAIN(TestGit)
#include "test_git.moc"
