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

#include "filespanel.h"
#include "actionlog.h"
#include "repomodel.h"
#include "theme.h"
#include <QScopedValueRollback>
#include <QSettings>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

FilesPanel::FilesPanel(const RepoModel *repos, const std::shared_ptr<RepoSource> &source, QWidget *parent) : QWidget(parent), mRepos(repos)
{
    mPool.setMaxThreadCount(1);
    mPool.setExpiryTimeout(5000);
    mTree = new RepoTree;
    mTree->setModel(&mModel);
    mTree->setItemDelegate(new FilesDelegate(mTree));
    mTree->setExpandsOnDoubleClick(false); // One click does it
    mTree->setFiles([this](const QModelIndex &index) { return mModel.node(index)->isFolder || mModel.node(index)->repo ? QString() : mModel.node(index)->name; }, false, source);
    connect(mTree, &RepoTree::programWanted, this, [this](const QModelIndex &index) { emit programWanted(mModel.repo(index), mModel.path(index)); });
    setFocusProxy(mTree);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(mTree);

    connect(mRepos, &QAbstractItemModel::rowsInserted, this, &FilesPanel::updateRepos);
    connect(mRepos, &QAbstractItemModel::rowsRemoved, this, &FilesPanel::updateRepos);
    connect(mRepos, &QAbstractItemModel::rowsMoved, this, &FilesPanel::updateRepos);

    connect(mTree->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this](const QItemSelection &selected) {
        const QModelIndex index = selected.indexes().value(0);
        if (!mUpdating && index.isValid() && !mModel.node(index)->isFolder) {
            const Location location{mModel.repo(index), mModel.path(index), true};
            ActionLog::add(u"files"_s, {{u"repository"_s, location.repo->path()}, {u"file"_s, location.path}});
            emit opened(location, false);
        }
    });
    connect(mTree, &QTreeView::clicked, this, [this](const QModelIndex &index) {
        const Location location{mModel.repo(index), mModel.path(index), true};
        if (mModel.node(index)->isFolder) {
            mTree->setExpanded(index, !mTree->isExpanded(index));
        } else if (!location.isSamePlace(mCurrent)) { // It is marked already, but its changes or a line in it are shown
            emit opened(location, false);
        }
    });
    connect(mTree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        if (!mModel.node(index)->isFolder) {
            emit opened({mModel.repo(index), mModel.path(index), true}, true);
        }
    });
    connect(mTree, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        const QModelIndex index = mTree->indexAt(pos);
        if (index.isValid()) {
            emit menuWanted(mModel.repo(index), mModel.path(index), mModel.node(index)->isFolder, mTree->viewport()->mapToGlobal(pos));
        }
    });
    for (const auto signal : {&QTreeView::expanded, &QTreeView::collapsed}) {
        connect(mTree, signal, this, [this]() {
            if (!mUpdating) {
                emit changed();
            }
        });
    }
    connect(mTree, &QTreeView::expanded, this, [this](const QModelIndex &index) {
        if (!mUpdating && mModel.node(index)->status == '!') {
            read(mModel.repo(index)); // Nothing tells when what git ignores is written
        }
    });
}

FilesPanel::~FilesPanel()
{
    *mClosed = true;
    mPool.waitForDone();
}

void FilesPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    for (Repo *repo : mRepos->repos()) {
        read(repo); // Not while nobody sees it
    }
    if (!event->spontaneous()) {
        QTimer::singleShot(0, this, [this]() { // When it has its size
            mRevealed = false;
            markCurrent();
        });
    }
}

void FilesPanel::setIgnored(bool ignored)
{
    if (ignored != mIgnored) {
        mIgnored = ignored;
        for (Repo *repo : mRepos->repos()) {
            read(repo);
        }
    }
}

void FilesPanel::updateRepos()
{
    const QScopedValueRollback updating(mUpdating, true);
    const QList<Repo *> &repos = mRepos->repos();
    mModel.setRepos(repos);
    mFolders.removeIf([&](const auto &entry) { return !repos.contains(entry.key()); });
}

void FilesPanel::repoUpdated(Repo *repo)
{
    read(repo);
    mTree->viewport()->update(); // The branch can be another one
}

void FilesPanel::read(Repo *repo)
{
    if (!repo->hasState() || !isVisible()) {
        return;
    } else if (mReading.contains(repo)) {
        mAgain.insert(repo);
        return;
    }
    mReading.insert(repo);
    mPool.start([this, repo, guarded = QPointer<Repo>(repo), source = repo->source(), path = repo->path(), compare = repo->compare(),
                 changes = repo->state().files + repo->state().others, missing = repo->state().missing, withIgnored = mIgnored, closed = mClosed]() {
        bool ok = false;
        const QStringList paths = missing ? QStringList() : source->files(path, compare.untracked, ok, closed);
        const QStringList ignored = ok && withIgnored ? source->ignoredFiles(path, closed) : QStringList();
        const std::shared_ptr<FileNode> files = ok || missing ? makeFileTree(paths, changes, compare.folder, ignored) : nullptr;
        // This waits for the pool before it is gone
        QMetaObject::invokeMethod(this, [this, repo, guarded, files]() {
            mReading.remove(repo);
            const bool again = mAgain.remove(repo);
            if (guarded && files) { // Or what is there stays
                fill(guarded, *files);
            }
            if (again && mRepos->repos().contains(repo)) { // It can be another one at the same address
                read(repo);
            }
        }, Qt::QueuedConnection);
    });
}

void FilesPanel::fill(Repo *repo, FileNode &files)
{
    const QString folder = repo->compare().folder;
    const QString marked = mModel.path(mTree->currentIndex());
    {
        const QScopedValueRollback updating(mUpdating, true);
        mModel.setFiles(repo, files);
        const QStringList open = mOpen.take(repo->path());
        for (const QString &path : open) {
            const QModelIndex index = mModel.find(repo, path);
            if (index.isValid()) {
                mTree->setExpanded(index, true);
            }
        }
        if (mFolders.value(repo) != folder) { // With only one folder there is nothing else to see
            for (QModelIndex index = mModel.find(repo, folder); index.isValid(); index = index.parent()) {
                mTree->setExpanded(index, true);
            }
        }
        mFolders.insert(repo, folder);
    }
    if ((repo == mCurrent.repo && !mRevealed) || mModel.path(mTree->currentIndex()) != marked) {
        markCurrent(); // It is new, or what was marked is gone and another row is marked instead
    }
}

void FilesPanel::setCurrent(const Location &location)
{
    const bool isShown = mRevealed && location.isSameFile(mCurrent);
    mCurrent = location;
    if (!isShown) { // Or else the user can have closed its folder or gone to another row
        mRevealed = false;
        markCurrent();
    }
}

void FilesPanel::markCurrent()
{
    const QModelIndex index = mCurrent.repo ? mModel.find(mCurrent.repo, mCurrent.path) : QModelIndex();
    const QScopedValueRollback updating(mUpdating, true);
    mTree->setAutoScroll(false); // It would open the folders, also those that the user closed
    mTree->setCurrentIndex(index);
    mTree->setAutoScroll(true);
    if (index.isValid() && !mRevealed && isVisible()) {
        mRevealed = true;
        for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) {
            mTree->setExpanded(parent, true);
        }
        if (!index.parent().isValid()) {
            mTree->setExpanded(index, true);
        }
        mTree->scrollTo(index);
    }
}

void FilesPanel::load(QSettings &settings)
{
    const int count = settings.beginReadArray("folders"_L1);
    for (int i = 0; i < count; i++) {
        settings.setArrayIndex(i);
        mOpen.insert(settings.value("repository"_L1).toString(), settings.value("open"_L1).toStringList());
    }
    settings.endArray();
    const QScopedValueRollback updating(mUpdating, true);
    for (Repo *repo : mRepos->repos()) { // Those that were read already
        const QModelIndex top = mModel.find(repo);
        if (mOpen.contains(repo->path()) && mModel.rowCount(top) > 0) {
            openFolders(top, mOpen.take(repo->path()));
        }
    }
}

void FilesPanel::openFolders(const QModelIndex &index, const QStringList &open)
{
    mTree->setExpanded(index, open.contains(mModel.path(index)));
    for (int row = 0; row < mModel.rowCount(index) && mModel.node(mModel.index(row, 0, index))->isFolder; row++) {
        openFolders(mModel.index(row, 0, index), open);
    }
}

void FilesPanel::addOpenFolders(const QModelIndex &index, QStringList &open) const
{
    if (!mTree->isExpanded(index)) {
        return;
    }
    open.append(mModel.path(index));
    for (int row = 0; row < mModel.rowCount(index) && mModel.node(mModel.index(row, 0, index))->isFolder; row++) {
        addOpenFolders(mModel.index(row, 0, index), open);
    }
}

void FilesPanel::save(QSettings &settings) const
{
    settings.remove("folders"_L1);
    settings.beginWriteArray("folders"_L1);
    int count = 0;
    for (Repo *repo : mRepos->repos()) {
        QStringList open = mOpen.value(repo->path()); // When it was not read yet
        addOpenFolders(mModel.find(repo), open);
        settings.setArrayIndex(count++);
        settings.setValue("repository"_L1, repo->path());
        settings.setValue("open"_L1, open);
    }
    settings.endArray();
}

// ---- Rows ----

QSize FilesDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    return QSize(200, option.fontMetrics.height() + (index.parent().isValid() ? 3 : 7));
}

void FilesDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const auto *model = static_cast<const FilesModel *>(index.model());
    const FileNode *node = model->node(index);
    const Colors &c = colors();
    RowPainter row(painter, option);
    if (node->repo) {
        row.drawRepo(node->repo);
        return;
    }
    // The letter is last here, so that the names are where their folder is
    const bool isNew = node->status == 'A' || node->status == '?';
    const bool isIgnored = node->status == '!';
    const bool isChanged = node->status != 0 && !isIgnored;
    const QString status = !isChanged ? QString() : isNew ? u"N"_s : QString(QLatin1Char(node->status));
    row.drawRight(status, isNew ? c.added : node->status == 'U' ? c.removed : c.muted, row.metrics.horizontalAdvance(u'M') + 2 * row.space);
    row.drawCounts(node->added, node->removed);
    row.rect.setRight(row.rect.right() - row.space);
    const bool strong = isChanged || option.state & QStyle::State_Selected;
    row.drawProgram(qobject_cast<const RepoTree *>(option.widget), index);
    row.drawLeft(node->name, strong ? c.title : isIgnored ? c.muted : c.text, isChanged ? row.bold : row.font, Qt::ElideMiddle);
}
