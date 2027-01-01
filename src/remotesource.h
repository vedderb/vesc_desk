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

#ifndef REMOTESOURCE_H
#define REMOTESOURCE_H

#include "remotelink.h"
#include "reposource.h"
#include <QHash>
#include <QMutex>
#include <QWaitCondition>

// The repositories of a VESC Desk on another computer. It is asked over the link and does the same there as RepoSource does here. When
// the connection is lost those that wait go on waiting, and are asked again when it is back.
class RemoteSource : public QObject, public RepoSource
{
    Q_OBJECT

public:
    static std::shared_ptr<RemoteSource> make();

    void setLink(MessageLink *link); // nullptr while there is none
    void answered(const QByteArray &bytes); // The number of the question, and what answer() gave there, compressed
    void close(); // Nobody waits any more
    void programTold(const QByteArray &bytes);
    static QByteArray programOf(const QString &ending); // On the computer that has it, for programTold

    bool isLocal() const override { return false; }
    const FileProgram &program(const QString &file) override; // None until the other computer has told it
    Diff diff(const DiffRequest &request, const CancelFlag &cancel) override;
    QList<Branch> branches(const QString &path, const CancelFlag &cancel) override;
    QList<Commit> commits(const QString &path, const QString &since, int most, const QString &folder, const CancelFlag &cancel) override;
    QList<FileChange> commitFiles(const QString &path, const QString &commit, const QString &folder, const CancelFlag &cancel) override;
    Commit message(const QString &path, const QString &commit, const CancelFlag &cancel) override;
    Log log(const QString &path, const LogRequest &request, const QByteArray &known, const CancelFlag &cancel) override;
    QStringList files(const QString &path, bool untracked, bool &ok, const CancelFlag &cancel) override;
    QStringList ignoredFiles(const QString &path, const CancelFlag &cancel) override;
    QList<CommitInfo> subjects(const QString &path, const CancelFlag &cancel) override;
    QList<SearchHit> lines(const QString &path, const SearchQuery &query, bool allowMistake, const CancelFlag &cancel) override;
    FoundRepos find(const QStringList &folders, bool withWorktrees, const CancelFlag &cancel) override;
    FolderNow folder(const QString &path, bool withFiles, const CancelFlag &cancel) override;
    FileNow picture(const QString &path, const QDateTime &known, const CancelFlag &cancel) override;

    static QByteArray answer(const QByteArray &question, const CancelFlag &cancel); // On the computer that has them

signals:
    void programsChanged();

private:
    enum Kind : quint8 { AskDiff, AskBranches, AskCommits, AskFiles, AskSubjects, AskLines, AskFind, AskFolder, AskPicture, AskCommitFiles, AskLog, AskMessage,
                       AskIgnored };
    struct Waiting {
        QByteArray question;
        QByteArray answer = {};
        bool isDone = false;
    };

    template<typename Result, typename... Values> Result ask(const CancelFlag &cancel, Kind kind, const Values &...values);
    QByteArray wait(const QByteArray &question, const CancelFlag &cancel);
    void send(quint32 number);

    MessageLink *mLink = nullptr; // Only for the thread that this belongs to
    QMutex mMutex;
    QWaitCondition mAnswered;
    QHash<quint32, Waiting> mWaiting;
    quint32 mLastNumber = 0;
    QHash<QString, FileProgram> mPrograms; // By the ending of the file
    bool mClosed = false;
};

// Of a repository, as it is now
struct RemoteState {
    QString path;
    QString about;
    Compare compare;
    RepoState state;
};
QDataStream &operator<<(QDataStream &stream, const RemoteState &state);
QDataStream &operator>>(QDataStream &stream, RemoteState &state);

#endif // REMOTESOURCE_H
