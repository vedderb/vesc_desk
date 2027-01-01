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

#include "diff.h"
#include "search.h"
#include "temprepo.h"
#include <QElapsedTimer>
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

    void commitDate() // The one in the log, and not when it was written first
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, "1\n");
        repo.commit();
        repo.git({"commit", "-q", "--amend", "--no-edit", "--date=2020-02-03 12:00"});
        const QString date = QString::fromUtf8(repo.git({"log", "-1", "--format=%cd", "--date=format:%Y-%m-%d %H:%M"})).trimmed();
        for (const QString &name : {QString(), u"a.txt"_s}) {
            DiffRequest request;
            request.path = repo.path;
            request.commit = u"HEAD"_s;
            request.file = name;
            const QString shown = text(readDiff(request)).join(u'\n');
            QVERIFY(shown.contains(date) && !shown.contains("2020-02-03"_L1));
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
        QCOMPARE(d.lines[5].marks.size(), 1);
        QCOMPARE(d.lines[5].marks[0].start, 5);
        QCOMPARE(d.lines[5].marks[0].length, 3);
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
#ifdef Q_OS_WIN
        QSKIP("Files have no modes and links there");
#endif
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
#ifdef Q_OS_WIN // Which does not allow the others
        const QString tab = u"name with space.txt"_s, before = u"'å'.txt"_s, after = u"'ö'.txt"_s;
#else
        const QString tab = u"name\twith \"tab\".txt"_s, before = u"\"å\".txt"_s, after = u"\"ö\\.txt"_s;
#endif
        TempRepo repo;
        repo.write(u"a.txt"_s, "-- a\n++ b\n");
        repo.write(u"crlf.txt"_s, "a\r\nb\r\n");
        repo.write(tab, "a\n");
        repo.write(u"å.txt"_s, "a\n");
        repo.write(before, numbered(1, 50));
        repo.commit();
        repo.write(u"å.txt"_s, "b\n");
        repo.git({"mv", before.toUtf8(), after.toUtf8()});
        repo.write(u"a.txt"_s, "a\rb\fc\xe2\x80\xa8" "d\xff\n@@ -1 +1 @@\ndiff --git a/x b/x\n");
        repo.write(u"crlf.txt"_s, "a\r\nc\r\n");
        repo.write(tab, "b\n");
        RepoState state = read(repo);
        QStringList lines = text(diff(repo, state, u"a.txt"_s));
        QCOMPARE(lines.size(), 6);
        QCOMPARE(lines[1], u"--- a"_s);
        QCOMPARE(lines[2], u"-++ b"_s);
        QCOMPARE(lines[3], u"+a␍b␌c\ufffdd\ufffd"_s);
        QCOMPARE(lines[5], u"+diff --git a/x b/x"_s);
        QCOMPARE(text(diff(repo, state, u"crlf.txt"_s)).mid(1), QStringList({u" a"_s, u"-b"_s, u"+c"_s}));
        QCOMPARE(text(diff(repo, state, tab)).mid(1), QStringList({u"-a"_s, u"+b"_s}));

        QCOMPARE(text(diff(repo, state, u"å.txt"_s)).mid(1), QStringList({u"-a"_s, u"+b"_s}));
        QCOMPARE(text(diff(repo, state, after)), QStringList({u"iRenamed from "_s + before}));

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

        // Nothing says that more is hidden after a file that is cut
        repo.write(u"generated.txt"_s, numbered(1, 100000));
        repo.commit();
        repo.write(u"generated.txt"_s, "new\n" + numbered(2, 99999) + "new\n");
        state = read(repo, false);
        QVERIFY(diff(repo, state, u"generated.txt"_s).lines.last().kind != DiffLine::Info);
        repo.write(u"generated.txt"_s, numbered(100001, 160000) + numbered(1, 100000));
        state = read(repo, false);
        one = diff(repo, state, u"generated.txt"_s);
        QCOMPARE(one.lines.last().kind, DiffLine::Info);

        // Two long texts that have nothing in common are quick too
        QElapsedTimer timer;
        timer.start();
        one = diffOf(QString::fromUtf8(numbered(1, 20000)), QString::fromUtf8(numbered(20001, 40000)), u"a.txt"_s, 0);
        QCOMPARE(one.added + one.removed, 40000);
        QVERIFY2(timer.elapsed() < 3000, qPrintable(QString::number(timer.elapsed())));
    }

    // The name is one line in all of the lists
    void nameWithLines()
    {
#ifdef Q_OS_WIN
        QSKIP("No name can have that there");
#endif
        TempRepo repo;
        repo.commit("Start");
        const QString name = u"one\ntwo.txt"_s;
        repo.write(name, "a\n");
        const RepoState state = read(repo, false);
        const Diff all = readDiff({repo.path, state.against, state.files, true});
        QVERIFY(std::none_of(all.lines.cbegin(), all.lines.cend(), [](const DiffLine &line) { return line.text.contains(u'\n'); }));
        QCOMPARE(std::count_if(all.lines.cbegin(), all.lines.cend(), [&](const DiffLine &line) { return line.kind == DiffLine::File && line.text == inOneLine(name); }), 1);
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

    // The config of a repository can be from anybody, such as from an archive, and git would start the programs in it
    void startsNothing()
    {
        TempRepo repo;
        const QString ran = repo.path + u"/../ran"_s;
        repo.write(u"../run.sh"_s, "#!/bin/sh\necho x >> " + ran.toUtf8() + "\ncat\n");
        QFile::setPermissions(repo.path + u"/../run.sh"_s, QFile::Permissions(0x7755));
        const QByteArray program = repo.path.toUtf8() + "/../run.sh";
        repo.write(u".gitattributes"_s, "*.txt filter=own=x diff=own\n");
        repo.write(u"a.txt"_s, "a\n");
        repo.commit();
        repo.write(u"commit"_s, repo.git({"cat-file", "commit", "HEAD"}).replace("\n\n",
                   "\ngpgsig -----BEGIN PGP SIGNATURE-----\n \n abc\n -----END PGP SIGNATURE-----\n\n"));
        const QByteArray commit = repo.git({"hash-object", "-t", "commit", "-w", "commit"}).trimmed();
        repo.git({"reset", "-q", "--soft", commit});
        for (const char *key : {"filter.own=x.clean", "gpg.program", "core.fsmonitor", "diff.own.command", "diff.own.textconv", "core.pager"}) {
            repo.git({"config", key, program});
        }
        repo.git({"config", "log.showSignature", "true"});
        repo.git({"config", "grep.column", "true"});
        QTest::qWait(20);
        repo.write(u"a.txt"_s, "b\n"); // With the same size it has to be read
        QFile::remove(ran);
        QFile::remove(repo.path + u"/../ran"_s);
        repo.git({"-c", "core.fsmonitor=false", "status"});
        QVERIFY(QFile::exists(ran)); // The test is right
        QFile::remove(ran);

        const RepoState state = read(repo);
        QVERIFY2(state.error.isEmpty(), qPrintable(state.error));
        QCOMPARE(text(diff(repo, state, u"a.txt"_s)), QStringList({u"@@@ -1 +1 @@"_s, u"-a"_s, u"+b"_s}));
        DiffRequest request{repo.path, state.against, {file(state, u"a.txt"_s)}, false};
        request.file = u"a.txt"_s;
        request.wholeFile = true;
        QVERIFY(readDiff(request).error.isEmpty());
        request.wholeFile = false;
        request.commit = QString::fromLatin1(commit);
        QVERIFY(text(readDiff(request)).contains(u"+a"_s));
        QCOMPARE(listCommits(repo.path, QString(), 10).size(), 1);
        QCOMPARE(listSubjects(repo.path).size(), 1);
        QCOMPARE(readLog(repo.path, {LogRequest::All}).entries.size(), 1);
        QCOMPARE(readLog(repo.path, {LogRequest::CheckedOut, QString(), u"a.txt"_s, true}).entries.value(0).files.size(), 1);
        QCOMPARE(listCommitFiles(repo.path, QString::fromLatin1(commit)).size(), 2);
        QVERIFY(commit.startsWith(listSubjects(repo.path)[0].hash.toUtf8()));
        const QList<SearchHit> hits = searchLines(repo.path, parseQuery(u"filter"_s), false, {});
        QCOMPARE(hits.size(), 1);
        QVERIFY(hits[0].text.startsWith("*.txt filter"_L1));
        QVERIFY(!QFile::exists(ran));
    }

    void renamed()
    {
        TempRepo repo;
        repo.write(u"old.txt"_s, numbered(1, 50));
        repo.commit();
        repo.git({"mv", "old.txt", "new.txt"});
        repo.write(u"new.txt"_s, numbered(1, 50) + "one more\n");
        auto check = [&](DiffRequest request, int added) {
            const QStringList lines = text(readDiff(request));
            QCOMPARE(lines.filter(QRegularExpression(u"^\\+"_s)).size(), added);
            QVERIFY(lines.contains(u"iRenamed from old.txt"_s));
        };
        const RepoState state = read(repo);
        DiffRequest request{repo.path, state.against, {file(state, u"new.txt"_s)}, false};
        request.file = u"new.txt"_s;
        check(request, 1);
        request.wholeFile = true;
        const Diff whole = readDiff(request);
        QCOMPARE(std::count_if(whole.lines.cbegin(), whole.lines.cend(), [](const DiffLine &line) { return line.changed; }), 1);
        request.wholeFile = false;
        repo.commit();
        request.commit = u"HEAD"_s;
        check(request, 1);

        // A new file is not a copy of one that looks like it
        repo.write(u"like.txt"_s, numbered(1, 50) + "other\n");
        repo.commit();
        request.file = u"like.txt"_s;
        const QStringList lines = text(readDiff(request));
        QCOMPARE(lines.filter(QRegularExpression(u"^\\+"_s)).size(), 51);
    }

    // Names that are not UTF-8, and times that are not here yet
    void strangeFiles()
    {
#ifdef Q_OS_MACOS
        QSKIP("All names are UTF-8 there");
#endif
        TempRepo repo;
        repo.write(u"a.txt"_s, "a\n");
        repo.commit();
        repo.write(u"a.txt"_s, "ab\n");
        QFile file(repo.path + u"/a.txt"_s);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(QDateTime::currentDateTime().addYears(3), QFileDevice::FileModificationTime));
        file.close();
        QProcess::execute(u"sh"_s, {u"-c"_s, u"cd \"$1\" && echo x > \"$(printf 'caf\\351.txt')\""_s, u"sh"_s, repo.path});
        StateReader reader;
        RepoState state;
        QVERIFY(reader.read(repo.path, Compare{false}, state));
        QCOMPARE(state.fileCount, 2);
        QTest::qWait(20);
        QVERIFY(!reader.read(repo.path, Compare{false}, state));
        reader.read(repo.path, Compare{true}, state);
        const Diff diff = readDiff({repo.path, state.against, state.files, true});
        QProcess::execute(u"sh"_s, {u"-c"_s, u"rm \"$1\"/caf*"_s, u"sh"_s, repo.path}); // Qt can not, so the folder would stay
#ifndef Q_OS_WIN // Where all names are Unicode
        QVERIFY(!text(diff).filter(u"not UTF-8"_s).isEmpty());
#endif
        QVERIFY(text(diff).contains(u"+ab"_s));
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
                const QFileInfo info(it.next()); // The folder can have older times of it on Windows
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
        listFiles(repo.path);
        listCommits(repo.path, QString(), 10);
        const Log log = readLog(repo.path, {LogRequest::All});
        readLog(repo.path, {LogRequest::CheckedOut, QString(), u"a.txt"_s, true});
        listCommitFiles(repo.path, log.entries.value(0).hash);
        listSubjects(repo.path);
        searchLines(repo.path, parseQuery(u"text"_s), true, {});
        QCOMPARE(snapshot(), before);
    }

    // The lines that are left out are counted, and more of them can be asked for
    void moreLines()
    {
        TempRepo repo;
        QByteArray before = numbered(1, 100).replace("line", " line"); // As git takes one that starts with a letter for a function
        before.replace(" line 46\n", "int main() {\n");
        repo.write(u"a.txt"_s, before);
        repo.write(u"b.txt"_s, before);
        repo.commit();
        QByteArray now = before;
        now.replace(" line 20\n", "changed\nand more\n").replace(" line 50\n", "other\n").replace(" line 59\n", "near\n").replace(" line 95\n", "last\n");
        repo.write(u"a.txt"_s, now);
        repo.write(u"b.txt"_s, QByteArray(before).replace(" line 97\n", "end\n"));
        const RepoState state = read(repo);
        const auto hunks = [](const Diff &diff) {
            QStringList list;
            for (const DiffLine &line : diff.lines) {
                if (line.kind == DiffLine::Hunk) {
                    list.append(u"%1: %2"_s.arg(line.hidden).arg(line.text));
                }
            }
            return list;
        };
        DiffRequest request{repo.path, state.against, {file(state, u"a.txt"_s)}, false};
        request.file = u"a.txt"_s;
        const QString main = u" int main() {"_s;
        // As git has them, with one more at the end as there are more lines. Two lines between two of them are there too.
        QCOMPARE(hunks(readDiff(request)), QStringList({u"16: @@ -17,7 +17,8 @@"_s, u"23: @@ -47,16 +48,16 @@"_s + main,
                                                       u"29: @@ -92,7 +93,7 @@"_s + main, u"-1: …"_s}));
        const auto numbers = [](const Diff &diff) {
            QList<int> list;
            for (const DiffLine &line : diff.lines) {
                if (line.kind == DiffLine::Context) {
                    list.append(line.oldNumber);
                }
            }
            return list;
        };
        request.more = {{u"a.txt"_s, 7, 16}};
        Diff diff = readDiff(request);
        QCOMPARE(hunks(diff)[0], u"6: @@ -7,17 +7,18 @@"_s);
        QCOMPARE(diff.lines[1].text, u" line 7"_s);
        QCOMPARE(hunks(diff).last(), u"2: …"_s); // Now all of the file was read
        request.more = {{u"a.txt"_s, 24, 46}, {u"a.txt"_s, 99, 108}, {u"b.txt"_s, 1, 5}};
        diff = readDiff(request);
        QVERIFY(numbers(diff).contains(24) && numbers(diff).contains(46) && numbers(diff).contains(100) && !numbers(diff).contains(1));
        QCOMPARE(hunks(diff)[0], u"16: @@ -17,46 +17,47 @@"_s);
        QCOMPARE(hunks(diff).size(), 2);

        // The same in a list with all files, where each one has its own
        DiffRequest all{repo.path, state.against, state.files, true};
        all.more = {{u"b.txt"_s, 84, 93}};
        diff = readDiff(all);
        QVERIFY(numbers(diff).contains(84));
        QCOMPARE(hunks(diff).last(), u"83: @@ -84,17 +84,17 @@"_s + main); // It is shown until the end

        // They are not there without the change that they were beside
        request.more = {{u"a.txt"_s, 30, 35}};
        QVERIFY(!numbers(readDiff(request)).contains(30));

        // And in a commit
        repo.commit("Change");
        DiffRequest commit{repo.path, QString(), {}, false};
        commit.commit = u"HEAD"_s;
        commit.withHeaders = true;
        commit.more = {{u"b.txt"_s, 84, 93}};
        diff = readDiff(commit);
        QVERIFY(numbers(diff).contains(84));
        QVERIFY(hunks(diff).contains(u"-1: …"_s)); // Of the other file
        repo.write(u"new.txt"_s, numbered(1, 30));
        repo.git({"add", "new.txt"});
        const RepoState added = read(repo);
        QCOMPARE(hunks(TestGit::diff(repo, added, u"new.txt"_s)), QStringList{u"0: @@ -0,0 +1,30 @@"_s});
    }

    // The words that are different are marked, also when there are more lines on one side
    void marks()
    {
        const QByteArray start = "diff --git a/a.md b/a.md\n--- a/a.md\n+++ b/a.md\n@@ -1,3 +1,4 @@\n";
        const auto marked = [](const DiffLine &line) {
            QStringList parts;
            for (const DiffLine::Mark &mark : line.marks) {
                parts.append(line.text.mid(mark.start, mark.length));
            }
            return parts;
        };
        const auto lines = parseDiff(start + "-1. Open the list\n-2. On **LogView**, tap **File**.\n-3. Tap the folder **log_can** and then the log.\n"
                                     "+1. Open the list\n+2. Select **Express** somewhere else.\n+3. On **LogView**, tap **File**.\n"
                                     "+4. Tap the folder `example_logs` and then a log.\n", 100).value(u"a.md"_s);
        QCOMPARE(lines.size(), 8);
        QCOMPARE(marked(lines[1]), QStringList());
        QCOMPARE(marked(lines[2]), QStringList({u"2"_s}));
        QCOMPARE(marked(lines[3]), QStringList({u"3"_s, u"**log_can**"_s, u"the"_s}));
        QCOMPARE(marked(lines[5]), QStringList()); // It is all new
        QCOMPARE(marked(lines[6]), QStringList({u"3"_s}));
        QCOMPARE(marked(lines[7]), QStringList({u"4"_s, u"`example_logs`"_s, u"a"_s}));

        // Very long lines and many of them are not a problem
        QByteArray removed = "-", added = "+", many;
        for (int i = 0; i < 900; i++) {
            removed += "a ";
            added += "b ";
            many += "-line " + QByteArray::number(i) + '\n';
        }
        for (int i = 0; i < 900; i++) {
            many += "+line " + QByteArray::number(i + 5000) + '\n';
        }
        QCOMPARE(parseDiff("diff --git a/a b/a\n--- a/a\n+++ b/a\n@@ -1 +1 @@\n" + removed + "\n" + added + "\n", 100).value(u"a"_s).size(), 3);
        QCOMPARE(parseDiff("diff --git a/a b/a\n--- a/a\n+++ b/a\n@@ -1,900 +1,900 @@\n" + many, 5000).value(u"a"_s).size(), 1801);
    }

    // What was removed is beside what was added for it, and both sides have as many lines
    void sideBySide()
    {
        TempRepo repo;
        repo.write(u"a.txt"_s, numbered(1, 40));
        repo.write(u"b.txt"_s, "b\n");
        repo.commit();
        QByteArray text = numbered(1, 9) + "ten\n" + numbered(13, 20) + "new\nnew\n" + numbered(21, 39); // Without 11, 12 and 40
        repo.write(u"a.txt"_s, text);
        repo.write(u"c.txt"_s, "c\n");
        const RepoState state = read(repo, false);
        const auto side = [](const QList<DiffLine> &lines, int DiffLine::*number) {
            QByteArray text;
            int last = 0;
            for (const DiffLine &line : lines) {
                if (line.kind == DiffLine::Context || line.kind == DiffLine::Added || line.kind == DiffLine::Removed) {
                    [&]() { QVERIFY(line.*number > last); }();
                    last = line.*number;
                    text += line.text.toUtf8() + '\n';
                }
            }
            return text;
        };
        DiffRequest request;
        request.path = repo.path;
        request.against = state.against;
        request.file = u"a.txt"_s;
        for (const FileChange &file : state.files) {
            if (file.path == request.file) {
                request.files = {file};
            }
        }
        request.wholeFile = true;
        const Diff one = readDiff(request);
        QVERIFY(one.before.isEmpty());
        QVERIFY(one.lines[9].changed && !one.lines[10].changed && one.lines[18].changed);
        QVERIFY(one.lines[38].removedAbove && !one.lines[10].removedAbove);

        request.sides = Sides::Aligned;
        request.firstLine = request.lastLine = 10;
        request.note = u"Here"_s;
        const Diff whole = readDiff(request);
        QCOMPARE(whole.lines.size(), whole.before.size());
        QCOMPARE(side(whole.lines, &DiffLine::newNumber), text);
        QCOMPARE(side(whole.before, &DiffLine::oldNumber), numbered(1, 40));
        QCOMPARE(whole.lines[9].kind, DiffLine::Note);
        QCOMPARE(whole.before[9].text, QString());
        QCOMPARE(whole.lines[10].text, u"ten"_s);
        QCOMPARE(whole.before[10].text, u"line 10"_s);
        QCOMPARE(whole.lines[11].kind, DiffLine::Blank);
        QCOMPARE(whole.before[11].text, u"line 11"_s);

        // Joined, each side is as it is
        request.sides = Sides::Joined;
        const Diff joined = readDiff(request);
        QCOMPARE(joined.before.size(), 40);
        QCOMPARE(joined.lines.size(), 40); // With the note
        QCOMPARE(side(joined.lines, &DiffLine::newNumber), text);
        QCOMPARE(side(joined.before, &DiffLine::oldNumber), numbered(1, 40));
        QCOMPARE(joined.blocks.size(), 4);
        const auto is = [&joined](int index, int before, int beforeCount, int now, int nowCount, bool isNote = false) {
            const DiffBlock &b = joined.blocks[index];
            return b.before == before && b.beforeCount == beforeCount && b.now == now && b.nowCount == nowCount && b.isNote == isNote;
        };
        QVERIFY(is(0, 9, 0, 9, 1, true));
        QVERIFY(is(1, 9, 3, 10, 1));
        QVERIFY(is(2, 20, 0, 19, 2));
        QVERIFY(is(3, 39, 1, 40, 0));
        request.firstLine = request.lastLine = 20; // In a block
        const Diff inBlock = readDiff(request);
        QCOMPARE(inBlock.blocks.size(), 3);
        QCOMPARE(inBlock.blocks[1].nowCount, 3);
        QCOMPARE(inBlock.blocks[2].now, 40);
        request.sides = Sides::Aligned;

        // Only the changes, of one and of all files
        request.wholeFile = false;
        request.note.clear();
        const Diff changes = readDiff(request);
        QCOMPARE(changes.lines.size(), changes.before.size());
        QCOMPARE(changes.lines[0].kind, DiffLine::Hunk);
        QCOMPARE(changes.before[0].text, changes.lines[0].text);
        request.file.clear();
        request.files = state.files;
        request.withHeaders = true;
        const Diff all = readDiff(request);
        QCOMPARE(all.lines.size(), all.before.size());
        QCOMPARE(all.before[0].text, u"a.txt"_s);

        // There is only one side of a file that is new or did not change
        request.withHeaders = false;
        for (const QString &name : {u"b.txt"_s, u"c.txt"_s}) {
            request.file = name;
            request.files.clear();
            for (const FileChange &file : state.files) {
                if (file.path == name) {
                    request.files = {file};
                }
            }
            for (const bool wholeFile : {false, true}) {
                request.wholeFile = wholeFile;
                QVERIFY(readDiff(request).before.isEmpty());
            }
        }

        // In a commit
        repo.commit();
        request.file = u"a.txt"_s;
        request.files.clear();
        request.commit = u"HEAD"_s;
        for (const bool wholeFile : {false, true}) {
            request.wholeFile = wholeFile;
            const Diff commit = readDiff(request);
            QVERIFY(!commit.before.isEmpty());
            QCOMPARE(commit.lines.size(), commit.before.size());
            if (wholeFile) {
                QCOMPARE(side(commit.lines, &DiffLine::newNumber), text);
            }
        }
        request.sides = Sides::One;
        const Diff marked = readDiff(request);
        QVERIFY(marked.lines[9].changed && !marked.lines[10].changed && marked.lines[38].removedAbove);
    }

    void allFiles()
    {
        TempRepo repo, inside(u"inside"_s);
        inside.write(u"a.txt"_s, "a\n");
        inside.commit();
        repo.write(u"b/å b.txt"_s, "b\n");
        repo.git({"-c", "protocol.file.allow=always", "submodule", "add", "-q", inside.path.toUtf8(), "lib"});
        repo.commit();
        repo.write(u"new.txt"_s, "new\n");
        bool ok = false;
        QCOMPARE(listFiles(repo.path, {}, false, &ok), QStringList({u".gitmodules"_s, u"b/å b.txt"_s, u"lib"_s}));
        QVERIFY(ok);
        QVERIFY(listFiles(repo.path).contains(u"new.txt"_s));
        listFiles(repo.path + u"/none"_s, {}, true, &ok);
        QVERIFY(!ok);

        DiffRequest request;
        request.path = repo.path;
        request.file = u"lib"_s;
        request.wholeFile = true;
        const Diff diff = readDiff(request);
        QCOMPARE(diff.lines.size(), 1);
        QVERIFY(diff.lines[0].text.contains(u"submodule"_s));
    }
};

QTEST_GUILESS_MAIN(TestGit)
#include "test_git.moc"
