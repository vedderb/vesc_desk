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

#include "remotesource.h"

static constexpr int lookMs = 50; // Whether it is still wanted

// ---- What is sent, with all that there is in each of them ----

static QDataStream &operator<<(QDataStream &stream, const FileChange &file)
{
    return stream << file.path << file.oldPath << qint8(file.status) << file.binary << file.added << file.removed << file.changed << file.size;
}

static QDataStream &operator>>(QDataStream &stream, FileChange &file)
{
    qint8 status = 0;
    stream >> file.path >> file.oldPath >> status >> file.binary >> file.added >> file.removed >> file.changed >> file.size;
    file.status = char(status);
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const Compare &compare)
{
    return stream << compare.wholeBranch << compare.base << compare.direct << compare.untracked << compare.folder;
}

static QDataStream &operator>>(QDataStream &stream, Compare &compare)
{
    return stream >> compare.wholeBranch >> compare.base >> compare.direct >> compare.untracked >> compare.folder;
}

static QDataStream &operator<<(QDataStream &stream, const RepoState &state)
{
    return stream << state.missing << state.error << state.project << state.branch << state.operation << state.gitDir << state.base << state.against
                  << state.files << state.fileCount << state.others;
}

static QDataStream &operator>>(QDataStream &stream, RepoState &state)
{
    return stream >> state.missing >> state.error >> state.project >> state.branch >> state.operation >> state.gitDir >> state.base >> state.against
                  >> state.files >> state.fileCount >> state.others;
}

static QDataStream &operator<<(QDataStream &stream, const DiffLine::Mark &mark)
{
    return stream << mark.start << mark.length;
}

static QDataStream &operator>>(QDataStream &stream, DiffLine::Mark &mark)
{
    return stream >> mark.start >> mark.length;
}

static QDataStream &operator<<(QDataStream &stream, const DiffLine &line)
{
    return stream << line.text << line.oldNumber << line.newNumber << line.marks << quint8(line.kind) << quint8(line.language) << line.state
                  << line.marked << line.changed << line.removedAbove << line.hidden;
}

static QDataStream &operator>>(QDataStream &stream, DiffLine &line)
{
    quint8 kind = 0, language = 0;
    stream >> line.text >> line.oldNumber >> line.newNumber >> line.marks >> kind >> language >> line.state >> line.marked >> line.changed
        >> line.removedAbove >> line.hidden;
    line.kind = DiffLine::Kind(kind);
    line.language = Language(language);
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const DiffBlock &block)
{
    return stream << block.before << block.beforeCount << block.now << block.nowCount << block.isNote;
}

static QDataStream &operator>>(QDataStream &stream, DiffBlock &block)
{
    return stream >> block.before >> block.beforeCount >> block.now >> block.nowCount >> block.isNote;
}

static QDataStream &operator<<(QDataStream &stream, const Picture &picture)
{
    return stream << picture.isThere << picture.image << picture.size << picture.format << picture.bytes << picture.isDrawing;
}

static QDataStream &operator>>(QDataStream &stream, Picture &picture)
{
    return stream >> picture.isThere >> picture.image >> picture.size >> picture.format >> picture.bytes >> picture.isDrawing;
}

static QDataStream &operator<<(QDataStream &stream, const Diff &diff)
{
    return stream << diff.pictureBefore << diff.pictureNow << diff.isPictureChanged << diff.lines << diff.before << diff.blocks << diff.page
                  << diff.wrap << diff.error << diff.pictureBefore.pdf << diff.pictureNow.pdf;
}

static QDataStream &operator>>(QDataStream &stream, Diff &diff)
{
    stream >> diff.pictureBefore >> diff.pictureNow >> diff.isPictureChanged >> diff.lines >> diff.before >> diff.blocks >> diff.page
                  >> diff.wrap >> diff.error;
    if (!stream.atEnd()) { // An older one does not send them
        stream >> diff.pictureBefore.pdf >> diff.pictureNow.pdf;
    }
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const ShownLines &lines)
{
    return stream << lines.file << lines.first << lines.last;
}

static QDataStream &operator>>(QDataStream &stream, ShownLines &lines)
{
    return stream >> lines.file >> lines.first >> lines.last;
}

static QDataStream &operator<<(QDataStream &stream, const DiffRequest &request)
{
    return stream << request.path << request.against << request.files << request.withHeaders << request.folder << request.file << request.wholeFile
                  << qint32(request.sides) << request.withPage << request.withPictures << request.commit << request.firstLine << request.lastLine
                  << request.note << request.more;
}

static QDataStream &operator>>(QDataStream &stream, DiffRequest &request)
{
    qint32 sides = 0;
    stream >> request.path >> request.against >> request.files >> request.withHeaders >> request.folder >> request.file >> request.wholeFile
        >> sides >> request.withPage >> request.withPictures >> request.commit >> request.firstLine >> request.lastLine >> request.note
        >> request.more;
    request.sides = Sides(sides);
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const Branch &branch)
{
    return stream << branch.name << branch.changed;
}

static QDataStream &operator>>(QDataStream &stream, Branch &branch)
{
    return stream >> branch.name >> branch.changed;
}

static QDataStream &operator<<(QDataStream &stream, const Commit &commit)
{
    return stream << commit.hash << commit.subject << commit.body << commit.author << commit.time << commit.files;
}

static QDataStream &operator>>(QDataStream &stream, Commit &commit)
{
    return stream >> commit.hash >> commit.subject >> commit.body >> commit.author >> commit.time >> commit.files;
}

static QDataStream &operator<<(QDataStream &stream, const LogRequest &request)
{
    return stream << quint8(request.branches) << request.branch << request.only << request.isFile;
}

static QDataStream &operator>>(QDataStream &stream, LogRequest &request)
{
    quint8 branches = 0;
    stream >> branches >> request.branch >> request.only >> request.isFile;
    request.branches = LogRequest::Branches(branches);
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const Log::Entry &entry)
{
    return stream << entry.hash << entry.subject << entry.author << entry.time << entry.parents << entry.branches << entry.remotes << entry.tags
                  << entry.files;
}

static QDataStream &operator>>(QDataStream &stream, Log::Entry &entry)
{
    return stream >> entry.hash >> entry.subject >> entry.author >> entry.time >> entry.parents >> entry.branches >> entry.remotes >> entry.tags
                  >> entry.files;
}

static QDataStream &operator<<(QDataStream &stream, const Log &log)
{
    return stream << log.key << log.isSame << log.isAll << log.error << log.entries;
}

static QDataStream &operator>>(QDataStream &stream, Log &log)
{
    return stream >> log.key >> log.isSame >> log.isAll >> log.error >> log.entries;
}

static QDataStream &operator<<(QDataStream &stream, const CommitInfo &commit)
{
    return stream << commit.hash << commit.subject << commit.time;
}

static QDataStream &operator>>(QDataStream &stream, CommitInfo &commit)
{
    return stream >> commit.hash >> commit.subject >> commit.time;
}

static QDataStream &operator<<(QDataStream &stream, const SearchQuery &query)
{
    return stream << query.words << query.paths << query.line;
}

static QDataStream &operator>>(QDataStream &stream, SearchQuery &query)
{
    return stream >> query.words >> query.paths >> query.line;
}

static QDataStream &operator<<(QDataStream &stream, const SearchHit &hit)
{
    return stream << qint32(hit.kind) << hit.file << hit.line << hit.commit << hit.text << hit.function << hit.score << hit.positions << hit.time;
}

static QDataStream &operator>>(QDataStream &stream, SearchHit &hit)
{
    qint32 kind = 0;
    stream >> kind >> hit.file >> hit.line >> hit.commit >> hit.text >> hit.function >> hit.score >> hit.positions >> hit.time;
    hit.kind = SearchHit::Kind(kind);
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const FoundRepos::Repo &repo)
{
    return stream << repo.path << repo.branch << repo.changed;
}

static QDataStream &operator>>(QDataStream &stream, FoundRepos::Repo &repo)
{
    return stream >> repo.path >> repo.branch >> repo.changed;
}

static QDataStream &operator<<(QDataStream &stream, const FoundRepos &found)
{
    return stream << found.repos << found.without << found.worktrees << found.inside;
}

static QDataStream &operator>>(QDataStream &stream, FoundRepos &found)
{
    return stream >> found.repos >> found.without >> found.worktrees >> found.inside;
}

static QDataStream &operator<<(QDataStream &stream, const FolderNow::Entry &entry)
{
    return stream << entry.name << quint8(entry.kind);
}

static QDataStream &operator>>(QDataStream &stream, FolderNow::Entry &entry)
{
    quint8 kind = 0;
    stream >> entry.name >> kind;
    entry.kind = FolderNow::Kind(kind);
    return stream;
}

static QDataStream &operator<<(QDataStream &stream, const FolderNow &folder)
{
    return stream << folder.path << folder.entries;
}

static QDataStream &operator>>(QDataStream &stream, FolderNow &folder)
{
    return stream >> folder.path >> folder.entries;
}

static QDataStream &operator<<(QDataStream &stream, const FileNow &file)
{
    return stream << file.time << file.bytes;
}

static QDataStream &operator>>(QDataStream &stream, FileNow &file)
{
    return stream >> file.time >> file.bytes;
}

namespace {
struct Files {
    QStringList list;
    bool ok = false;
};
}

static QDataStream &operator<<(QDataStream &stream, const Files &files)
{
    return stream << files.list << files.ok;
}

static QDataStream &operator>>(QDataStream &stream, Files &files)
{
    return stream >> files.list >> files.ok;
}

QDataStream &operator<<(QDataStream &stream, const RemoteState &state)
{
    return stream << state.path << state.about << state.compare << state.state;
}

QDataStream &operator>>(QDataStream &stream, RemoteState &state)
{
    return stream >> state.path >> state.about >> state.compare >> state.state;
}

// ---- Here ----

// The last thread that waits can be the one that removes it
std::shared_ptr<RemoteSource> RemoteSource::make()
{
    return std::shared_ptr<RemoteSource>(new RemoteSource, [](RemoteSource *source) { source->deleteLater(); });
}

void RemoteSource::setLink(MessageLink *link)
{
    mLink = link;
    mPrograms.removeIf([](const auto &one) { return one->name.isEmpty(); }); // The answer can be lost
    if (link) {
        QList<quint32> numbers;
        {
            const QMutexLocker locker(&mMutex);
            numbers = mWaiting.keys();
        }
        for (const quint32 number : std::as_const(numbers)) {
            send(number);
        }
    }
}

const FileProgram &RemoteSource::program(const QString &file)
{
    static const FileProgram none;
    const QString ending = programEnding(file);
    if (ending.isEmpty()) {
        return none;
    }
    const auto found = mPrograms.constFind(ending);
    if (found != mPrograms.cend()) {
        return *found;
    }
    if (mLink) {
        mPrograms.insert(ending, FileProgram()); // It is only asked once
        mLink->send(MessageLink::WhichProgram, ending);
    }
    return none;
}

QByteArray RemoteSource::programOf(const QString &ending)
{
    constexpr int size = 64; // Enough for a large font on a screen with a high resolution
    const FileProgram &program = programFor(u'a' + ending);
    return packMessage(ending, program.name, program.icon.pixmap(size, size).toImage());
}

void RemoteSource::programTold(const QByteArray &bytes)
{
    QString ending;
    FileProgram program;
    QImage icon;
    if (readMessage(bytes, ending, program.name, icon) && !program.name.isEmpty()) {
        program.icon = QIcon(QPixmap::fromImage(icon));
        mPrograms.insert(ending, program);
        emit programsChanged();
    }
}

void RemoteSource::close()
{
    const QMutexLocker locker(&mMutex);
    mClosed = true;
    mAnswered.wakeAll();
}

void RemoteSource::send(quint32 number)
{
    QByteArray question;
    {
        const QMutexLocker locker(&mMutex);
        question = mWaiting.value(number).question;
    }
    if (mLink && !question.isEmpty()) { // It can be cancelled already
        mLink->send(MessageLink::Question, number, question);
    }
}

void RemoteSource::answered(const QByteArray &bytes)
{
    quint32 number = 0;
    QByteArray answer;
    if (readMessage(bytes, number, answer)) {
        const QMutexLocker locker(&mMutex);
        const auto found = mWaiting.find(number);
        if (found != mWaiting.end()) {
            found->answer = answer;
            found->isDone = true;
            mAnswered.wakeAll();
        }
    }
}

QByteArray RemoteSource::wait(const QByteArray &question, const CancelFlag &cancel)
{
    QMutexLocker locker(&mMutex);
    const quint32 number = ++mLastNumber;
    mWaiting.insert(number, {question});
    QMetaObject::invokeMethod(this, [this, number]() { send(number); }, Qt::QueuedConnection);
    while (!mClosed && !mWaiting[number].isDone && !(cancel && *cancel)) {
        mAnswered.wait(&mMutex, lookMs);
    }
    const Waiting done = mWaiting.take(number);
    if (!done.isDone) {
        QMetaObject::invokeMethod(this, [this, number]() {
            if (mLink) {
                mLink->send(MessageLink::Cancel, number);
            }
        }, Qt::QueuedConnection);
    }
    locker.unlock();
    return done.isDone ? qUncompress(done.answer) : QByteArray();
}

template<typename Result, typename... Values> Result RemoteSource::ask(const CancelFlag &cancel, Kind kind, const Values &...values)
{
    Result result{};
    if (!readMessage(wait(packMessage(quint8(kind), values...), cancel), result)) {
        return Result{};
    }
    return result;
}

Diff RemoteSource::diff(const DiffRequest &request, const CancelFlag &cancel)
{
    return ask<Diff>(cancel, AskDiff, request);
}

QList<Branch> RemoteSource::branches(const QString &path, const CancelFlag &cancel)
{
    return ask<QList<Branch>>(cancel, AskBranches, path);
}

QList<Commit> RemoteSource::commits(const QString &path, const QString &since, int most, const QString &folder, const CancelFlag &cancel)
{
    return ask<QList<Commit>>(cancel, AskCommits, path, since, qint32(most), folder);
}

QList<FileChange> RemoteSource::commitFiles(const QString &path, const QString &commit, const QString &folder, const CancelFlag &cancel)
{
    return ask<QList<FileChange>>(cancel, AskCommitFiles, path, commit, folder);
}

Commit RemoteSource::message(const QString &path, const QString &commit, const CancelFlag &cancel)
{
    return ask<Commit>(cancel, AskMessage, path, commit);
}

Log RemoteSource::log(const QString &path, const LogRequest &request, const QByteArray &known, const CancelFlag &cancel)
{
    return ask<Log>(cancel, AskLog, path, request, known);
}

QStringList RemoteSource::files(const QString &path, bool untracked, bool &ok, const CancelFlag &cancel)
{
    const Files files = ask<Files>(cancel, AskFiles, path, untracked);
    ok = files.ok;
    return files.list;
}

QStringList RemoteSource::ignoredFiles(const QString &path, const CancelFlag &cancel)
{
    return ask<QStringList>(cancel, AskIgnored, path);
}

QList<CommitInfo> RemoteSource::subjects(const QString &path, const CancelFlag &cancel)
{
    return ask<QList<CommitInfo>>(cancel, AskSubjects, path);
}

QList<SearchHit> RemoteSource::lines(const QString &path, const SearchQuery &query, bool allowMistake, const CancelFlag &cancel)
{
    return ask<QList<SearchHit>>(cancel, AskLines, path, query, allowMistake);
}

FoundRepos RemoteSource::find(const QStringList &folders, bool withWorktrees, const CancelFlag &cancel)
{
    return ask<FoundRepos>(cancel, AskFind, folders, withWorktrees);
}

FolderNow RemoteSource::folder(const QString &path, bool withFiles, const CancelFlag &cancel)
{
    return ask<FolderNow>(cancel, AskFolder, path, withFiles);
}

FileNow RemoteSource::picture(const QString &path, const QDateTime &known, const CancelFlag &cancel)
{
    return ask<FileNow>(cancel, AskPicture, path, known);
}

// ---- There ----

QByteArray RemoteSource::answer(const QByteArray &question, const CancelFlag &cancel)
{
    QDataStream stream(question);
    stream.setVersion(QDataStream::Qt_6_0);
    quint8 kind = 0;
    QString path;
    stream >> kind;
    RepoSource &source = *RepoSource::local();
    switch (kind) {
    case AskDiff: {
        DiffRequest request;
        stream >> request;
        return packMessage(source.diff(request, cancel));
    }
    case AskBranches:
        stream >> path;
        return packMessage(source.branches(path, cancel));
    case AskCommits: {
        QString since, folder;
        qint32 most = 0;
        stream >> path >> since >> most >> folder;
        return packMessage(source.commits(path, since, most, folder, cancel));
    }
    case AskFiles: {
        Files files;
        bool untracked = true;
        stream >> path >> untracked;
        files.list = source.files(path, untracked, files.ok, cancel);
        return packMessage(files);
    }
    case AskSubjects:
        stream >> path;
        return packMessage(source.subjects(path, cancel));
    case AskLines: {
        SearchQuery query;
        bool allowMistake = false;
        stream >> path >> query >> allowMistake;
        return packMessage(source.lines(path, query, allowMistake, cancel));
    }
    case AskFind: {
        QStringList folders;
        bool withWorktrees = false;
        stream >> folders >> withWorktrees;
        return packMessage(source.find(folders, withWorktrees, cancel));
    }
    case AskFolder: {
        bool withFiles = false;
        stream >> path >> withFiles;
        return packMessage(source.folder(path, withFiles, cancel));
    }
    case AskPicture: {
        QDateTime known;
        stream >> path >> known;
        return packMessage(source.picture(path, known, cancel));
    }
    case AskCommitFiles: {
        QString commit, folder;
        stream >> path >> commit >> folder;
        return packMessage(source.commitFiles(path, commit, folder, cancel));
    }
    case AskLog: {
        LogRequest request;
        QByteArray known;
        stream >> path >> request >> known;
        return packMessage(source.log(path, request, known, cancel));
    }
    case AskMessage: {
        QString commit;
        stream >> path >> commit;
        return packMessage(source.message(path, commit, cancel));
    }
    case AskIgnored:
        stream >> path;
        return packMessage(source.ignoredFiles(path, cancel));
    default:
        return QByteArray();
    }
}
