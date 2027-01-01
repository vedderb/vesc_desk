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

#include "git.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QSet>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr int maxFolders = 8000;
constexpr int timeoutMs = 60000;

QProcessEnvironment gitEnvironment()
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // These point git to another repository, and are set when this is started from a git hook
    for (const QString &name : {u"GIT_DIR"_s, u"GIT_WORK_TREE"_s, u"GIT_INDEX_FILE"_s, u"GIT_COMMON_DIR"_s,
                                u"GIT_PREFIX"_s, u"GIT_OBJECT_DIRECTORY"_s, u"GIT_EXTERNAL_DIFF"_s, u"GIT_DIFF_OPTS"_s,
                                u"GIT_GLOB_PATHSPECS"_s, u"GIT_NOGLOB_PATHSPECS"_s, u"GIT_ICASE_PATHSPECS"_s, u"LANGUAGE"_s}) {
        env.remove(name);
    }
    env.insert(u"GIT_OPTIONAL_LOCKS"_s, u"0"_s); // Do not write the index and do not lock it
    env.insert(u"GIT_LITERAL_PATHSPECS"_s, u"1"_s);
    env.insert(u"GIT_NO_LAZY_FETCH"_s, u"1"_s);
    env.insert(u"GIT_ALLOW_PROTOCOL"_s, u"none"_s); // The same for older versions of git
    env.insert(u"GIT_TERMINAL_PROMPT"_s, u"0"_s);
    env.insert(u"LC_ALL"_s, u"C.UTF-8"_s);
    return env;
}

QString text(const QByteArray &bytes)
{
    return QString::fromUtf8(bytes);
}

QString line(const GitResult &result)
{
    return result.ok ? text(result.out.trimmed()) : QString();
}

// Takes what is before the next zero byte
QByteArray takeField(const QByteArray &data, qsizetype &pos)
{
    qsizetype end = data.indexOf('\0', pos);
    if (end < 0) {
        end = data.size();
    }
    QByteArray field = data.mid(pos, end - pos);
    pos = end + 1;
    return field;
}

// What git tells about one file with --raw and --numstat, which come after each other. Returns the file, or nullptr when the field
// is something else.
const FileChange *takeChange(const QByteArray &data, const QByteArray &field, qsizetype &pos, QHash<QString, FileChange> &files)
{
    if (field.startsWith(':')) { // :old mode, new mode, old hash, new hash, status
        FileChange file;
        file.status = field.mid(field.lastIndexOf(' ') + 1, 1).at(0);
        file.path = text(takeField(data, pos));
        if (file.status == 'R' || file.status == 'C') {
            file.oldPath = file.path;
            file.path = text(takeField(data, pos));
        }
        return &*files.insert(file.path, file);
    } else if (field.count('\t') >= 2) { // Added, removed, path
        const qsizetype first = field.indexOf('\t');
        const qsizetype second = field.indexOf('\t', first + 1);
        QString name = text(field.mid(second + 1));
        if (name.isEmpty()) {
            takeField(data, pos);
            name = text(takeField(data, pos));
        }
        FileChange &file = files[name];
        file.path = name;
        file.binary = field.startsWith('-');
        file.added = file.binary ? -1 : field.left(first).toInt();
        file.removed = file.binary ? -1 : field.mid(first + 1, second - first - 1).toInt();
        return &file;
    }
    return nullptr;
}

QString findOperation(const QString &gitDir)
{
    auto has = [&](const QString &name) { return QFileInfo::exists(gitDir + u'/' + name); };
    if (has(u"rebase-merge"_s) || has(u"rebase-apply"_s)) {
        return u"rebasing"_s;
    } else if (has(u"MERGE_HEAD"_s)) {
        return u"merging"_s;
    } else if (has(u"CHERRY_PICK_HEAD"_s)) {
        return u"cherry-picking"_s;
    } else if (has(u"REVERT_HEAD"_s)) {
        return u"reverting"_s;
    } else if (has(u"BISECT_LOG"_s)) {
        return u"bisecting"_s;
    }
    return QString();
}

QString rebasedBranch(const QString &gitDir)
{
    for (const QString &folder : {u"/rebase-merge"_s, u"/rebase-apply"_s}) {
        QFile file(gitDir + folder + u"/head-name"_s);
        if (file.open(QIODevice::ReadOnly)) {
            QString name = text(file.readAll().trimmed());
            return name.startsWith("refs/heads/"_L1) ? name.mid(11) : QString();
        }
    }
    return QString();
}

void readTimes(const QString &path, FileChange &file)
{
    QFileInfo info(path + u'/' + file.path);
    if (info.exists() || info.isSymLink()) {
        // The second one is also set when a file is moved to its place, and when only its mode changes. The first one can be
        // in the future when the file comes from somewhere else, and would then be new each time.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 written = info.lastModified().toMSecsSinceEpoch();
#ifdef Q_OS_WIN
        const qint64 moved = info.birthTime().toMSecsSinceEpoch(); // The other one is the same as the first there
#else
        const qint64 moved = info.metadataChangeTime().toMSecsSinceEpoch();
#endif
        file.changed = std::min(written > now && moved > 0 ? moved : std::max(written, moved), now);
        file.size = info.size();
    }
}

struct Status {
    QString head, branch;
    QSet<QString> conflicts, uncommitted;
    QStringList untracked;
    QByteArray signature; // It is another one when something changed
};

Status parseStatus(const QByteArray &data, const QString &path)
{
    Status status;
    status.signature = data;
    for (qsizetype pos = 0; pos < data.size();) {
        const QByteArray field = takeField(data, pos);
        if (field.startsWith("# branch.oid ")) {
            status.head = text(field.mid(13));
        } else if (field.startsWith("# branch.head ")) {
            status.branch = text(field.mid(14));
        }
        // The path comes after a number of fields that depends on the type
        int fields = field.startsWith("1 ") ? 8 : field.startsWith("u ") ? 10 : field.startsWith("? ") ? 1 : 0;
        if (fields == 0) {
            continue;
        }
        qsizetype start = 0;
        for (int i = 0; i < fields; i++) {
            start = field.indexOf(' ', start) + 1;
        }
        FileChange file;
        file.path = text(field.mid(start));
        if (field.startsWith('u')) {
            status.conflicts.insert(file.path);
        } else if (field.startsWith('?')) {
            if (file.path.endsWith(u'/')) {
                continue; // Another repository or worktree inside this one
            }
            status.untracked.append(file.path);
        }
        status.uncommitted.insert(file.path);
        readTimes(path, file); // So that it is noticed when a file that is changed already changes again
        status.signature += QByteArray::number(file.changed) + ' ' + QByteArray::number(file.size) + '\n';
    }
    return status;
}

// The newest first, and those outside of the folder in a list of their own
void sortFiles(RepoState &state, const QString &folder)
{
    std::sort(state.files.begin(), state.files.end(), [](const FileChange &a, const FileChange &b) {
        return a.changed != b.changed ? a.changed > b.changed : a.path < b.path;
    });
    if (!folder.isEmpty()) {
        const QString start = folder + u'/';
        const auto outside = std::stable_partition(state.files.begin(), state.files.end(), [&](const FileChange &file) {
            return file.path.startsWith(start) || file.oldPath.startsWith(start) || file.path == folder; // Or a submodule
        });
        state.others = QList<FileChange>(outside, state.files.end());
        state.files.erase(outside, state.files.end());
    }
    state.fileCount = int(state.files.size());
    for (QList<FileChange> *list : {&state.files, &state.others}) {
        if (list->size() > RepoState::maxFiles) {
            list->resize(RepoState::maxFiles);
        }
    }
}

GitResult run(const QString &folder, const QStringList &args, const CancelFlag &cancel, qint64 maxBytes, const QProcessEnvironment &env)
{
    // Not left to Windows, which looks in the current folder first
    static const QString first = QStandardPaths::findExecutable(u"git"_s);
    const QString program = first.isEmpty() ? QStandardPaths::findExecutable(u"git"_s) : first; // It can be installed meanwhile
    GitResult result;
    if (program.isEmpty()) {
        result.error = u"git is not installed"_s;
        return result;
    }
    QProcess process;
    process.setProcessEnvironment(env);
    process.setWorkingDirectory(folder);
    process.setStandardInputFile(QProcess::nullDevice());
    // git would start programs for the first two. git diff normally locks and writes the index when files were touched, also
    // with GIT_OPTIONAL_LOCKS=0.
    process.start(program, QStringList{u"-c"_s, u"core.fsmonitor=false"_s, u"-c"_s, u"log.showSignature=false"_s,
                                       u"-c"_s, u"diff.autoRefreshIndex=false"_s, u"-c"_s, u"core.quotePath=false"_s} + args,
                  QIODevice::ReadOnly);
    if (!process.waitForStarted()) {
        result.error = QFileInfo::exists(folder) ? u"git could not be started"_s : u"The folder is gone"_s;
        return result;
    }

    QElapsedTimer timer;
    timer.start();
    while (process.state() != QProcess::NotRunning) {
        process.waitForReadyRead(200);
        result.out += process.readAllStandardOutput();
        result.truncated = result.out.size() > maxBytes;
        bool cancelled = cancel && *cancel;
        if (result.truncated || cancelled || timer.elapsed() > timeoutMs) {
            process.kill();
            process.waitForFinished();
            if (result.truncated) {
                result.out.truncate(maxBytes);
                result.ok = true;
            } else {
                result.error = cancelled ? u"Cancelled"_s : u"git took too long"_s;
            }
            return result;
        }
    }

    result.out += process.readAllStandardOutput();
    result.ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    if (!result.ok) {
        result.error = text(process.readAllStandardError()).section(u'\n', 0, 0).trimmed();
        if (result.error.startsWith("fatal: "_L1)) {
            result.error.remove(0, 7);
        }
        if (result.error.isEmpty()) {
            result.error = u"git failed"_s;
        } else if (result.error.startsWith("unable to read "_L1) || result.error.contains("promisor"_L1)) {
            result.error = u"This is a partial clone, and git has not downloaded what is needed for this"_s;
        }
    }
    return result;
}

} // namespace

GitResult runGit(const QString &folder, const QStringList &args, const CancelFlag &cancel, qint64 maxBytes)
{
    static const QProcessEnvironment env = gitEnvironment();
    return run(folder, args, cancel, maxBytes, env);
}

GitResult runGitOnFiles(const QString &folder, const QStringList &args, const CancelFlag &cancel, qint64 maxBytes)
{
    // Those that the user has set up for all repositories stay, and git-lfs when it is only set up for this one
    static const QStringList known{u"clean\ngit-lfs clean -- %f"_s, u"process\ngit-lfs filter-process"_s};
    const QByteArray config = runGit(folder, {u"config"_s, u"--show-scope"_s, u"--includes"_s, u"-z"_s, u"--get-regexp"_s,
                                              u"^filter\\..*\\.(clean|process)$"_s}, cancel).out;
    QStringList names;
    for (qsizetype pos = 0; pos < config.size();) {
        const QByteArray scope = takeField(config, pos);
        const QString entry = text(takeField(config, pos)); // filter.<name>.clean and its value in the next line
        const qsizetype dot = entry.lastIndexOf(u'.', entry.indexOf(u'\n'));
        if ((scope == "local" || scope == "worktree") && dot > 0 && !known.contains(entry.sliced(dot + 1))) {
            names.append(entry.first(dot));
        }
    }
    static const QProcessEnvironment normal = gitEnvironment();
    QProcessEnvironment env = normal;
    int count = 0;
    for (const QString &name : std::as_const(names)) {
        for (const auto &[key, value] : {std::pair(u".clean"_s, QString()), {u".process"_s, QString()}, {u".required"_s, u"false"_s}}) {
            env.insert(u"GIT_CONFIG_KEY_%1"_s.arg(count), name + key);
            env.insert(u"GIT_CONFIG_VALUE_%1"_s.arg(count++), value);
        }
    }
    if (count > 0) {
        env.insert(u"GIT_CONFIG_COUNT"_s, QString::number(count));
    }
    return run(folder, args, cancel, maxBytes, env);
}

// Finds the commit where the branch left its base. Without a wanted one that is the closest of main and master here and
// on the remotes, as the local one can be older than what the branch was made from.
void StateReader::findBase(const QString &path, const QString &head, const QString &branch, const Compare &compare,
                           const CancelFlag &cancel)
{
    const QString &wanted = compare.base;
    GitResult refs;
    if (wanted.isEmpty()) {
        refs = runGit(path, {u"for-each-ref"_s, u"--format=%(refname) %(objectname) %(symref)"_s, u"refs/heads/main"_s,
                             u"refs/heads/master"_s, u"refs/remotes/*/main"_s, u"refs/remotes/*/master"_s,
                             u"refs/remotes/*/HEAD"_s}, cancel);
    } else {
        refs = runGit(path, {u"rev-parse"_s, u"--verify"_s, u"--quiet"_s, u"--end-of-options"_s,
                             wanted + u"^{commit}"_s}, cancel);
    }

    QByteArray key = head.toUtf8() + '\n' + branch.toUtf8() + '\n' + wanted.toUtf8() + '\n' + (compare.direct ? "direct\n" : "") + refs.out;
    if (key == mBaseKey) {
        return;
    }
    mBaseKey = key;
    mBaseName.clear();
    mBaseCommit.clear();
    mBaseError.clear();

    struct Candidate { QString name, commit; };
    QList<Candidate> candidates;
    if (!wanted.isEmpty()) {
        if (!refs.ok) {
            mBaseError = u"%1 was not found"_s.arg(wanted);
            return;
        }
        if (compare.direct) { // They do not even need a common history
            mBaseName = wanted;
            mBaseCommit = line(refs);
            return;
        }
        candidates.append({wanted, line(refs)});
    } else {
        QSet<QString> seen;
        const auto rows = refs.out.split('\n');
        for (const QByteArray &row : rows) {
            const QStringList parts = text(row).split(u' ');
            if (parts.size() < 2) {
                continue;
            }
            QString name = parts.value(2).isEmpty() ? parts[0] : parts[2];
            if (name == "refs/heads/"_L1 + branch || seen.contains(name)) {
                continue;
            }
            seen.insert(name);
            name.remove(0, name.startsWith("refs/heads/"_L1) ? 11 : 13);
            candidates.append({name, parts[1]});
        }
    }

    int best = -1;
    for (const Candidate &candidate : std::as_const(candidates)) {
        QString commit = line(runGit(path, {u"merge-base"_s, head, candidate.commit}, cancel));
        if (commit.isEmpty()) {
            continue; // They have no common history
        }
        int distance = line(runGit(path, {u"rev-list"_s, u"--count"_s, commit + u".."_s + head}, cancel)).toInt();
        if (best < 0 || distance < best) {
            best = distance;
            mBaseName = candidate.name;
            mBaseCommit = compare.direct ? candidate.commit : commit;
        }
    }
    if (best < 0 && !wanted.isEmpty()) {
        mBaseError = u"No common history with %1"_s.arg(wanted);
    }
    if (cancel && *cancel) {
        mBaseKey.clear();
    }
}

void StateReader::countLines(const QString &path, FileChange &file)
{
    auto known = mLineCounts.constFind(file.path);
    if (known == mLineCounts.constEnd() || known->changed != file.changed || known->size != file.size) {
        LineCount count{file.changed, file.size, -1, false};
        QFileInfo info(path + u'/' + file.path);
        if (info.isSymLink()) {
            count.lines = 1;
        } else if (info.isFile() && file.size <= maxCountSize) {
            QFile f(info.filePath());
            if (f.open(QIODevice::ReadOnly)) {
                const QByteArray data = f.readAll();
                count.binary = data.left(8000).contains('\0');
                if (!count.binary) {
                    count.lines = int(data.count('\n')) + (data.isEmpty() || data.endsWith('\n') ? 0 : 1);
                }
            }
        }
        known = mLineCounts.insert(file.path, count);
    }
    file.added = known->lines;
    file.removed = known->lines < 0 ? -1 : 0;
    file.binary = known->binary;
}

bool StateReader::read(const QString &path, const Compare &compare, RepoState &state, const CancelFlag &cancel)
{
    const QString settings = (QStringList{path, QString::number(compare.wholeBranch), QString::number(compare.direct),
                                            QString::number(compare.untracked), compare.base, compare.folder}).join(u'\n');
    if (settings != mSettings) {
        *this = StateReader();
        mSettings = settings;
    }

    state = RepoState();
    auto fail = [&](const QString &error) {
        state.error = error;
        QByteArray signature = "error " + error.toUtf8();
        bool isNew = signature != mSignature;
        *this = StateReader(); // It can be another repository when it is back
        mSettings = settings;
        mSignature = signature;
        return isNew;
    };

    if (!QFileInfo::exists(path + u"/.git"_s)) {
        state.missing = !QFileInfo::exists(path);
        return fail(state.missing ? u"The folder is gone"_s : u"There is no git repository here any more"_s);
    }

    if (mGitDir.isEmpty()) {
        GitResult dirs = runGit(path, {u"rev-parse"_s, u"--absolute-git-dir"_s, u"--git-common-dir"_s}, cancel);
        const QList<QByteArray> rows = dirs.out.split('\n');
        if (!dirs.ok || rows.size() < 2) {
            return fail(dirs.error);
        }
        mGitDir = text(rows[0]);
        QString common = QDir::cleanPath(QDir(path).absoluteFilePath(text(rows[1])));
        mProject = common.endsWith("/.git"_L1) ? common.section(u'/', -2, -2) : common.section(u'/', -1);
        if (mProject.endsWith(".git"_L1)) {
            mProject.chop(4);
        }
    }

    GitResult status = runGitOnFiles(path, {u"status"_s, u"--porcelain=v2"_s, u"-z"_s, u"--branch"_s, u"--no-ahead-behind"_s,
                                     compare.untracked ? u"--untracked-files=all"_s : u"--untracked-files=no"_s, u"--no-renames"_s}, cancel);
    if (!status.ok || status.truncated) {
        return fail(status.ok ? u"There are too many changed files"_s : status.error);
    }

    Status now = parseStatus(status.out, path);
    const QString &head = now.head;
    QByteArray &signature = now.signature;
    state.branch = now.branch;

    bool hasCommits = head != "(initial)"_L1;
    state.project = mProject;
    state.gitDir = mGitDir;
    state.operation = findOperation(mGitDir);
    signature += state.operation.toUtf8() + '\n';
    if (state.branch == "(detached)"_L1) {
        QString rebased = rebasedBranch(mGitDir);
        state.branch = rebased.isEmpty() ? u"detached at %1"_s.arg(head.left(8)) : rebased;
    }

    state.against = head;
    if (!hasCommits) {
        state.against = line(runGit(path, {u"hash-object"_s, u"-t"_s, u"tree"_s, u"--stdin"_s}, cancel)); // Empty tree
        state.operation = u"no commits yet"_s;
    } else if (compare.wholeBranch) {
        findBase(path, head, state.branch, compare, cancel);
        state.error = mBaseError;
        if (!mBaseCommit.isEmpty()) {
            state.base = mBaseName;
            state.against = mBaseCommit;
        }
        signature += mBaseKey;
    }
    if (signature == mSignature) {
        return false;
    }

    GitResult diff = runGitOnFiles(path, {u"diff"_s, u"--raw"_s, u"--numstat"_s, u"-z"_s, u"-M"_s, u"--no-ext-diff"_s,
                                   u"--no-textconv"_s, state.against, u"--"_s}, cancel);
    if (!diff.ok || diff.truncated) {
        return fail(diff.ok ? u"There are too many changed files"_s : diff.error);
    }

    QHash<QString, FileChange> files;
    QSet<QString> maybeSame;
    for (qsizetype pos = 0; pos < diff.out.size();) {
        const QByteArray field = takeField(diff.out, pos);
        const FileChange *file = takeChange(diff.out, field, pos, files);
        if (file && file->status == 'M'
            && field.startsWith(':') && field.mid(1, 6) == field.mid(8, 6) && !now.uncommitted.contains(file->path)) {
            maybeSame.insert(file->path);
        }
    }
    // Files that were written with what they had before are listed too, until something else updates the index
    for (const QString &name : std::as_const(maybeSame)) {
        const FileChange &file = files[name];
        if (state.base.isEmpty() || (!file.binary && file.added <= 0 && file.removed <= 0)) {
            files.remove(name);
        }
    }
    for (const QString &name : std::as_const(now.untracked)) {
        FileChange file;
        file.path = name;
        file.status = '?';
        files.insert(name, file);
    }

    QHash<QString, qint64> removed;
    for (FileChange &file : files) {
        if (now.conflicts.contains(file.path)) {
            file.status = 'U';
        }
        readTimes(path, file);
        if (file.changed == 0) {
            file.changed = mRemoved.value(file.path, mHasPrevious ? QDateTime::currentMSecsSinceEpoch() : 0);
            removed.insert(file.path, file.changed);
        }
        state.files.append(file);
    }
    mRemoved = removed;

    sortFiles(state, compare.folder);

    QSet<QString> counted;
    for (FileChange &file : state.files) {
        if (file.status == '?') {
            countLines(path, file);
            counted.insert(file.path);
        }
    }
    mLineCounts.removeIf([&](const auto &it) { return !counted.contains(it.key()); });

    if (cancel && *cancel) {
        return false;
    }
    mHasPrevious = true;
    mSignature = signature;
    return true;
}

QString findRepository(const QString &folder)
{
    return line(runGit(folder, {u"rev-parse"_s, u"--show-toplevel"_s}));
}

qint64 lastCommitTime(const QString &path)
{
    return line(runGit(path, {u"log"_s, u"-1"_s, u"--no-show-signature"_s, u"--format=%ct"_s})).toLongLong() * 1000;
}

QList<Worktree> listWorktrees(const QString &path)
{
    QList<Worktree> list;
    bool bare = false;
    auto finish = [&]() {
        if (!list.isEmpty() && (bare || !QFileInfo::exists(list.last().path))) {
            list.removeLast();
        }
        bare = false;
    };
    const auto rows = runGit(path, {u"worktree"_s, u"list"_s, u"--porcelain"_s}).out.split('\n');
    for (const QByteArray &row : rows) {
        if (row.startsWith("worktree ")) {
            finish();
            list.append({text(row.mid(9)), u"detached"_s});
        } else if (row.startsWith("branch refs/heads/") && !list.isEmpty()) {
            list.last().branch = text(row.mid(18));
        } else if (row == "bare") {
            bare = true;
        }
    }
    finish();
    return list;
}

QList<Branch> listBranches(const QString &path)
{
    const QString out = line(runGit(path, {u"for-each-ref"_s, u"--sort=-committerdate"_s,
                                           u"--format=%(committerdate:unix) %(refname)"_s, u"refs/heads"_s, u"refs/remotes"_s}));
    QList<Branch> branches;
    const auto rows = out.split(u'\n', Qt::SkipEmptyParts);
    for (const QString &row : rows) {
        const QString ref = row.section(u' ', 1);
        if (!ref.endsWith("/HEAD"_L1)) {
            branches.append({ref.mid(ref.startsWith("refs/heads/"_L1) ? 11 : 13), row.section(u' ', 0, 0).toLongLong() * 1000});
        }
    }
    return branches;
}

static QList<FileChange> sortedFiles(const QHash<QString, FileChange> &files)
{
    QList<FileChange> list = files.values();
    std::sort(list.begin(), list.end(), [](const FileChange &a, const FileChange &b) { return a.path < b.path; });
    return list;
}

// The output of git log -z with the files of each commit. The format starts with %x01, as the files come after the fields. What
// starts an entry reads its fields, and gets the first one.
static void readEntries(const QByteArray &out, const std::function<void(const QString &hash, qsizetype &pos)> &start,
                        const std::function<void(const QList<FileChange> &files)> &end)
{
    QHash<QString, FileChange> files;
    bool isFirst = true;
    const auto finish = [&]() {
        if (!isFirst) {
            end(sortedFiles(files));
            files.clear();
        }
        isFirst = false;
    };
    for (qsizetype pos = 0; pos < out.size();) {
        QByteArray field = takeField(out, pos);
        if (field.startsWith('\n')) {
            field.remove(0, 1);
        }
        if (field.startsWith('\x01')) {
            finish();
            start(text(field.mid(1)), pos);
        } else if (!field.isEmpty()) {
            takeChange(out, field, pos, files);
        }
    }
    finish();
}

QList<Commit> listCommits(const QString &path, const QString &since, int most, const QString &folder, const CancelFlag &cancel)
{
    const GitResult result = runGit(path, QStringList{u"log"_s, u"-n%1"_s.arg(most), u"--raw"_s, u"--numstat"_s, u"-z"_s, u"-M"_s, u"--no-ext-diff"_s,
                                           u"--no-textconv"_s, u"--diff-merges=first-parent"_s, u"--format=format:%x01%h%x00%an%x00%ct%x00%B%x00"_s,
                                           since.isEmpty() ? u"HEAD"_s : since + u"..HEAD"_s, u"--"_s}
                                    + (folder.isEmpty() ? QStringList() : QStringList{folder}), cancel);
    QList<Commit> commits;
    readEntries(result.out, [&](const QString &hash, qsizetype &pos) {
        Commit commit;
        commit.hash = hash;
        commit.author = text(takeField(result.out, pos));
        commit.time = takeField(result.out, pos).toLongLong() * 1000;
        const QString message = text(takeField(result.out, pos)).trimmed();
        commit.subject = message.section(u'\n', 0, 0);
        commit.body = message.section(u'\n', 1).trimmed();
        commits.append(commit);
    }, [&](const QList<FileChange> &files) { commits.last().files = files; });
    return commits;
}

Commit readMessage(const QString &path, const QString &commit, const CancelFlag &cancel)
{
    const GitResult result = runGit(path, {u"show"_s, u"-s"_s, u"--no-show-signature"_s, u"--format=format:%H%x00%an%x00%ct%x00%s%x00%b%x00"_s,
                                           u"--end-of-options"_s, commit, u"--"_s}, cancel);
    Commit read;
    qsizetype pos = 0;
    read.hash = text(takeField(result.out, pos));
    read.author = text(takeField(result.out, pos));
    read.time = takeField(result.out, pos).toLongLong() * 1000;
    read.subject = text(takeField(result.out, pos));
    read.body = text(takeField(result.out, pos)).trimmed();
    return read;
}

QList<FileChange> listCommitFiles(const QString &path, const QString &commit, const QString &folder, const CancelFlag &cancel)
{
    const GitResult result = runGit(path, QStringList{u"show"_s, u"--raw"_s, u"--numstat"_s, u"-z"_s, u"-M"_s, u"--no-ext-diff"_s, u"--no-textconv"_s,
                                           u"--no-show-signature"_s, u"--diff-merges=first-parent"_s, u"--format="_s, u"--end-of-options"_s, commit, u"--"_s}
                                    + (folder.isEmpty() ? QStringList() : QStringList{folder}), cancel);
    QHash<QString, FileChange> files;
    for (qsizetype pos = 0; pos < result.out.size();) {
        takeChange(result.out, takeField(result.out, pos), pos, files);
    }
    return sortedFiles(files);
}

// From what git writes for --decorate=full, such as "HEAD -> refs/heads/main, tag: refs/tags/v1"
static void takeNames(const QString &names, Log::Entry &entry)
{
    const QStringList parts = names.split(u", "_s, Qt::SkipEmptyParts);
    for (QString name : parts) {
        name = name.section(u" -> "_s, -1);
        name.remove(u"tag: "_s);
        if (name.startsWith("refs/heads/"_L1)) {
            entry.branches.append(name.mid(11));
        } else if (name.startsWith("refs/remotes/"_L1) && !name.endsWith("/HEAD"_L1)) {
            entry.remotes.append(name.mid(13));
        } else if (name.startsWith("refs/tags/"_L1)) {
            entry.tags.append(name.mid(10));
        }
    }
}

Log readLog(const QString &path, const LogRequest &request, const QByteArray &known, const CancelFlag &cancel, int most)
{
    Log log;
    const GitResult head = runGit(path, {u"rev-parse"_s, u"--verify"_s, u"--quiet"_s, u"HEAD"_s}, cancel);
    const GitResult names = runGit(path, {u"for-each-ref"_s, u"--format=%(HEAD)%(objectname)%(refname)"_s}, cancel);
    log.key = QCryptographicHash::hash(head.out + names.out, QCryptographicHash::Sha1);
    if (log.key == known) {
        log.isSame = true;
        return log;
    } else if (!head.ok && (request.branches == LogRequest::CheckedOut || names.out.isEmpty())) {
        return log; // There are no commits yet
    }

    QStringList args{u"log"_s, u"-n%1"_s.arg(most + 1), u"-z"_s, u"--no-show-signature"_s, u"--decorate=full"_s,
                     u"--format=format:%x01%h%x00%p%x00%an%x00%ct%x00%D%x00%s%x00"_s};
    if (request.isFile) {
        args += {u"--follow"_s, u"--raw"_s, u"--numstat"_s, u"-M"_s, u"--no-ext-diff"_s, u"--no-textconv"_s};
    } else {
        args += u"--date-order"_s; // No commit is above one that comes after it, also when a clock was wrong
    }
    if (request.branches == LogRequest::All) {
        args += {u"--branches"_s, u"--remotes"_s, u"--tags"_s};
    }
    args += u"--end-of-options"_s;
    if (request.branches == LogRequest::One) {
        // git takes a tag with the same name first
        QString branch = request.branch;
        for (const QString &kind : {u"refs/remotes/"_s, u"refs/heads/"_s}) {
            branch = names.out.contains((kind + request.branch + u'\n').toUtf8()) ? kind + request.branch : branch;
        }
        args += branch;
    } else if (head.ok) {
        args += u"HEAD"_s;
    }
    args += u"--"_s;
    if (!request.only.isEmpty()) {
        args += request.only;
    }
    const GitResult result = runGit(path, args, cancel);
    if (!result.ok) {
        log.error = result.error.trimmed().section(u'\n', 0, 0);
        log.key.clear();
        return log;
    }
    readEntries(result.out, [&](const QString &hash, qsizetype &pos) {
        Log::Entry entry;
        entry.hash = hash;
        entry.parents = text(takeField(result.out, pos)).split(u' ', Qt::SkipEmptyParts);
        entry.author = text(takeField(result.out, pos));
        entry.time = takeField(result.out, pos).toLongLong() * 1000;
        takeNames(text(takeField(result.out, pos)), entry);
        entry.subject = text(takeField(result.out, pos));
        log.entries.append(entry);
    }, [&](const QList<FileChange> &files) { log.entries.last().files = files; });
    log.isAll = log.entries.size() <= most && !result.truncated;
    if (log.entries.size() > most) {
        log.entries.removeLast();
    }
    return log;
}

QStringList listFiles(const QString &path, const CancelFlag &cancel, bool untracked, bool *ok)
{
    const QStringList others = untracked ? QStringList{u"--others"_s, u"--exclude-standard"_s} : QStringList();
    const GitResult result = runGit(path, QStringList{u"ls-files"_s, u"-z"_s, u"--cached"_s} + others, cancel);
    if (ok) {
        *ok = result.ok;
    }
    QStringList files;
    for (qsizetype pos = 0; pos < result.out.size();) {
        const QString name = text(takeField(result.out, pos));
        if (!name.endsWith(u'/') && (files.isEmpty() || files.last() != name)) { // Conflicts are listed three times
            files.append(name);
        }
    }
    return files;
}

QStringList listIgnored(const QString &path, const CancelFlag &cancel)
{
    const GitResult result = runGit(path, {u"ls-files"_s, u"-z"_s, u"--others"_s, u"--ignored"_s, u"--exclude-standard"_s}, cancel);
    QStringList files;
    for (qsizetype pos = 0; pos < result.out.size();) {
        const QString name = text(takeField(result.out, pos));
        if (!name.endsWith(u'/')) {
            files.append(name);
        }
    }
    return files;
}

QStringList listFolders(const QString &path, bool &complete, const CancelFlag &cancel)
{
    GitResult ignored = runGit(path, {u"ls-files"_s, u"--others"_s, u"--ignored"_s, u"--exclude-standard"_s,
                                      u"--directory"_s, u"-z"_s}, cancel);
    QSet<QString> skip;
    for (qsizetype pos = 0; pos < ignored.out.size();) {
        const QByteArray field = takeField(ignored.out, pos);
        if (field.endsWith('/')) {
            skip.insert(path + u'/' + text(field.chopped(1)));
        }
    }

    complete = ignored.ok && !ignored.truncated;
    QStringList folders{path};
    for (qsizetype i = 0; i < folders.size(); i++) {
        if (folders.size() > maxFolders || (cancel && *cancel)) {
            complete = false;
            break;
        }
        QDirIterator it(folders[i], QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        while (it.hasNext()) {
            QString folder = it.next();
            if (it.fileName() != ".git"_L1 && !skip.contains(folder) && !QFileInfo::exists(folder + u"/.git"_s)) {
                folders.append(folder);
            }
        }
    }
    return folders;
}
