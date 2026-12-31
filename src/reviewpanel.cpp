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

#include "reviewpanel.h"
#include "agentclient.h"
#include "commitdialog.h"
#include "dialogs.h"
#include "messagebutton.h"
#include "repo.h"
#include "repobox.h"
#include "repomodel.h"
#include "theme.h"
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QStandardItemModel>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {

constexpr int mostCommits = 500;
constexpr int mostLatest = 50; // When there is nothing that they are compared with

enum Row { Description, AllChanges, OneCommit, OneFile };
enum Role { RowRole = Qt::UserRole, HashRole, FileRole, AddedRole, RemovedRole, TimeRole };

QStandardItem *makeItem(Row row, const QString &text, const QString &tip)
{
    auto *item = new QStandardItem(text);
    item->setData(int(row), RowRole);
    item->setToolTip(plainTip(tip));
    item->setEditable(false);
    return item;
}

void setCounts(QStandardItem *item, const QList<FileChange> &files)
{
    int added = 0, removed = 0;
    for (const FileChange &file : files) {
        added += std::max(file.added, 0);
        removed += std::max(file.removed, 0);
    }
    item->setData(added, AddedRole);
    item->setData(removed, RemovedRole);
}

} // namespace

ReviewPanel::ReviewPanel(const RepoModel *model, QWidget *parent) : QWidget(parent), mModel(model)
{
    mPool.setMaxThreadCount(1);
    mPool.setExpiryTimeout(5000);
    mRepos = new RepoBox(mModel, true);
    mRepos->setToolTip(tr("The repository to review, with its branch"));
    mSummary = new QLabel;
    mSummary->setObjectName(u"hint"_s);
    mSummary->setTextFormat(Qt::PlainText);
    mSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // Cut off when there is no space
    mSummary->setToolTip(tr("What the branch is compared with can be chosen in the menu of the button at the right above the list"));
    mItems = new QStandardItemModel(this);
    mTree = new RepoTree;
    mTree->setModel(mItems);
    mMessageButton = new MessageButton(mTree, true, [](const QModelIndex &index) { return index.data(RowRole).toInt() == OneCommit; });
    mTree->setItemDelegate(new ReviewDelegate(mMessageButton, mTree));
    mTree->setExpandsOnDoubleClick(true);
    setFocusProxy(mTree);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 0, 6, 3);
    bar->setSpacing(8);
    bar->addWidget(mRepos, 1);
    bar->addWidget(mSummary, 1);
    layout->addLayout(bar);
    layout->addWidget(mTree, 1);

    connect(mTree, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        if (mRepo) {
            emit menuWanted(mTree->indexAt(pos).data(FileRole).toString(), mTree->viewport()->mapToGlobal(pos));
        }
    });
    connect(mMessageButton, &QToolButton::clicked, this, [this]() { showMessage(mMessageButton->commit().data(HashRole).toString()); });
    connect(mTree, &QTreeView::clicked, this, &ReviewPanel::openRow);
    connect(mTree, &QTreeView::activated, this, &ReviewPanel::openRow);
    connect(mRepos, &RepoBox::chosen, this, [this](Repo *repo) {
        setRepo(repo);
        emit opened({mRepo});
    });
    connect(mTree->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this](const QItemSelection &selected) {
        const QModelIndexList indexes = selected.indexes();
        if (mUpdating || indexes.isEmpty() || !mRepo) {
            return;
        }
        const QModelIndex index = indexes.first();
        if (index.data(RowRole).toInt() == Description) {
            if (mRepo->isLocal()) {
                emit descriptionWanted();
            }
        } else {
            emit opened({mRepo, index.data(FileRole).toString(), false, index.data(HashRole).toString()});
            if (mMessage) {
                showMessage(index.data(HashRole).toString());
            }
        }
    });
}

// With another computer it is a tab of its own, which only a click or Enter opens, and not the arrow keys
void ReviewPanel::openRow(const QModelIndex &index)
{
    if (mRepo && !mRepo->isLocal() && index.data(RowRole).toInt() == Description) {
        emit descriptionWanted();
    }
}

void ReviewPanel::showMessage(const QString &hash)
{
    const auto commit = std::find_if(mCommits.cbegin(), mCommits.cend(), [&](const Commit &one) { return one.hash == hash; });
    if (commit == mCommits.cend() || !mRepo) {
        return;
    }
    const bool isNew = !mMessage;
    if (isNew) {
        mMessage = new CommitDialog(this);
        mMessage->setAttribute(Qt::WA_DeleteOnClose);
    }
    mMessage->setCommit(*commit, QString(), mRepo->name());
    if (isNew) {
        mMessage->show();
    }
}

ReviewPanel::~ReviewPanel()
{
    *mClosed = true;
    mPool.waitForDone();
}

void ReviewPanel::updateRepos()
{
    const QList<Repo *> &repos = mModel->repos();
    if (!repos.contains(mRepo)) {
        setRepo(repos.value(0));
    }
    mRepos->updateRepos(mRepo);
}

void ReviewPanel::setRepo(Repo *repo)
{
    if (repo == mRepo && repo) {
        return;
    }
    mRepo = repo;
    mCommits.clear();
    mItems->clear();
    mSummary->clear();
    mRepos->setRepo(repo);
    read();
    emit repoChanged();
}

void ReviewPanel::repoUpdated(const Repo *repo)
{
    mRepos->repoUpdated(repo);
    if (repo == mRepo) {
        read();
    }
}

void ReviewPanel::read()
{
    if (!mRepo || !mRepo->hasState() || !isVisibleTo(parentWidget())) {
        return;
    } else if (mReading) {
        mAgain = true;
        return;
    }
    mReading = true;
    const QString since = mRepo->state().base.isEmpty() ? QString() : mRepo->state().against;
    mPool.start([this, repo = mRepo, source = mRepo->source(), path = mRepo->path(), folder = mRepo->compare().folder, since, closed = mClosed]() {
        const QList<Commit> commits = source->commits(path, since, since.isEmpty() ? mostLatest : mostCommits, folder, closed);
        QMetaObject::invokeMethod(this, [this, repo, commits]() {
            mReading = false;
            if (repo && repo == mRepo) {
                fill(commits);
            }
            if (mAgain || repo != mRepo) {
                mAgain = false;
                read();
            }
        }, Qt::QueuedConnection);
    });
}

void ReviewPanel::fill(const QList<Commit> &commits)
{
    const RepoState &state = mRepo->state();
    const bool hasBase = !state.base.isEmpty();
    const QString count = commits.size() == 1 ? tr("1 commit") : tr("%1 commits").arg(commits.size());
    mSummary->setText(hasBase ? count + u' ' + mRepo->comparedWith() : tr("The latest commits"));

    if (mItems->rowCount() == 0) {
        mItems->appendRow(makeItem(Description, tr("Description"),
                                   tr("What this branch is for, as the text of the pull request. It is kept by VESC Desk and not in the repository.")));
        mItems->appendRow(makeItem(AllChanges, QString(), tr("Everything that is different, also what is not committed")));
    }
    mItems->item(1)->setText(tr("All Changes"));
    setCounts(mItems->item(1), state.files);
    if (commits == mCommits) {
        return;
    }

    // What is open and selected stays so
    QStringList open;
    for (int i = 2; i < mItems->rowCount(); i++) {
        if (mTree->isExpanded(mItems->index(i, 0))) {
            open.append(mItems->item(i)->data(HashRole).toString());
        }
    }
    const QModelIndex current = mTree->currentIndex();
    const QString hash = current.data(HashRole).toString(), path = current.data(FileRole).toString();
    mUpdating = true;
    mCommits = commits;
    mItems->removeRows(2, mItems->rowCount() - 2);
    for (const Commit &commit : commits) {
        const QString when = QLocale().toString(QDateTime::fromMSecsSinceEpoch(commit.time), QLocale::ShortFormat);
        QStandardItem *item = makeItem(OneCommit, commit.subject, u"%1\n%2, %3  %4"_s.arg(commit.body.isEmpty() ? commit.subject
                                       : commit.subject + u"\n\n"_s + commit.body, commit.author, when, commit.hash));
        item->setData(commit.hash, HashRole);
        item->setData(commit.time, TimeRole);
        setCounts(item, commit.files);
        for (const FileChange &file : commit.files) {
            QStandardItem *row = makeItem(OneFile, file.path, file.oldPath.isEmpty() ? file.path : tr("%1, before %2").arg(file.path, file.oldPath));
            row->setData(commit.hash, HashRole);
            row->setData(file.path, FileRole);
            row->setData(int(file.status), RowRole + 100);
            row->setData(file.binary ? -1 : file.added, AddedRole);
            row->setData(file.removed, RemovedRole);
            item->appendRow(row);
        }
        mItems->appendRow(item);
        mTree->setExpanded(item->index(), open.contains(commit.hash));
    }
    mUpdating = false;
    if (!hash.isEmpty()) {
        setCurrent({mRepo, path, false, hash});
    } else if (!current.isValid()) {
        emit filled();
    }
}

void ReviewPanel::select(QStandardItem *item)
{
    mUpdating = true;
    if (item) {
        mTree->setCurrentIndex(item->index());
    } else {
        mTree->clearSelection();
        mTree->setCurrentIndex(QModelIndex());
    }
    mUpdating = false;
}

void ReviewPanel::setDescriptionCurrent()
{
    if (!mTree->currentIndex().isValid() || mTree->currentIndex().data(RowRole).toInt() != Description) {
        select(mItems->item(0));
    }
}

void ReviewPanel::setCurrent(const Location &location)
{
    QStandardItem *found = nullptr;
    if (location.repo == mRepo && location.commit.isEmpty() && location.path.isEmpty()) {
        found = mItems->item(1);
    }
    for (int i = 2; i < mItems->rowCount() && location.repo == mRepo && !location.commit.isEmpty(); i++) {
        QStandardItem *item = mItems->item(i);
        const QString hash = item->data(HashRole).toString();
        if (!location.commit.startsWith(hash) && !hash.startsWith(location.commit)) {
            continue;
        }
        found = location.path.isEmpty() ? item : nullptr;
        for (int j = 0; j < item->rowCount() && !found; j++) {
            found = item->child(j)->data(FileRole).toString() == location.path ? item->child(j) : nullptr;
        }
        break;
    }
    if (!found || found->index() != mTree->currentIndex()) {
        select(found);
    }
}

QString ReviewPanel::about(const Repo *repo)
{
    const RepoState &state = repo->state();
    const QString git = u"git -C %1 "_s.arg(shellQuoted(repo->path()));
    QString text;
    if (!state.base.isEmpty()) {
        text += u"  It goes to %1\n  Its commits: %2log %3..HEAD\n  All that it changes: %2diff %3 HEAD\n"_s.arg(state.base, git, state.against.left(12));
    }
    const QString &folder = repo->compare().folder;
    if (!folder.isEmpty()) {
        text += u"  The user only looks at the folder %1 of it now\n"_s.arg(folder);
    }
    return text;
}

// ---- Rows ----

QSize ReviewDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    return QSize(200, option.fontMetrics.height() + (index.parent().isValid() ? 3 : 7));
}

void ReviewDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const Colors &c = colors();
    const bool selected = option.state & QStyle::State_Selected;
    const int kind = index.data(RowRole).toInt();
    RowPainter row(painter, option);
    if (kind == OneFile) {
        FileChange file;
        file.path = index.data(FileRole).toString();
        file.status = char(index.data(RowRole + 100).toInt());
        file.added = index.data(AddedRole).toInt();
        file.removed = index.data(RemovedRole).toInt();
        file.binary = file.added < 0;
        row.drawRight(QString(), c.muted, row.ageWidth());
        row.drawFile(file, false, false, selected);
        return;
    }
    row.drawRight(kind == OneCommit ? ageText(index.data(TimeRole).toLongLong()) : QString(), c.muted, row.ageWidth());
    if (kind != Description) {
        row.drawCounts(index.data(AddedRole).toInt(), index.data(RemovedRole).toInt());
    }
    if (kind == OneCommit && index == mButton->commit()) {
        row.rect.setRight(mButton->place(option.rect, row.metrics).left());
    }
    row.rect.setRight(row.rect.right() - 2 * row.space);
    row.drawLeft(index.data().toString(), kind == OneCommit && !selected ? c.text : c.title, kind == OneCommit ? row.font : row.bold, Qt::ElideRight);
}
