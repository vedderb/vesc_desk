#include "mainwindow.h"
#include "diffview.h"
#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr int followMs = 1500;
constexpr int refreshWhenActiveMs = 10000;
}

MainWindow::MainWindow(const QString &settingsFile, QWidget *parent)
    : QMainWindow(parent),
      mSettings(settingsFile.isEmpty() ? QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral(APP_NAME),
                                                   QStringLiteral(APP_NAME)).fileName() : settingsFile,
                QSettings::IniFormat)
{
    mStatePool.setMaxThreadCount(2);
    mStatePool.setExpiryTimeout(5000);
    mDiffPool.setMaxThreadCount(1);
    mDiffPool.setExpiryTimeout(5000);
    setWindowTitle(QStringLiteral(APP_NAME));
    setAcceptDrops(true);

    auto *add = new QPushButton(tr("Add Folder…"));
    add->setToolTip(tr("Add a git repository or a worktree. A folder can be dropped on the window too."));
    mFollow = new QCheckBox(tr("Follow"));
    mFollow->setToolTip(tr("Go to the file that was just changed. This turns off when you select or scroll something."));

    mTree = new QTreeView;
    mTree->setModel(&mModel);
    mTree->setItemDelegate(new RepoDelegate(mTree));
    mTree->setHeaderHidden(true);
    mTree->setIndentation(14);
    mTree->setFrameShape(QFrame::NoFrame);
    mTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    mTree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mTree->setContextMenuPolicy(Qt::CustomContextMenu);
    mTree->setExpandsOnDoubleClick(true);

    mTitle = new QLabel;
    mTitle->setTextInteractionFlags(Qt::TextSelectableByMouse);
    mTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mCompare = new QComboBox;
    mCompare->addItems({tr("Uncommitted Changes"), tr("Whole Branch")});
    mCompare->setToolTip(tr("Whole Branch also has what was committed since the branch left its base"));
    mBase = new QPushButton;
    mBase->setToolTip(tr("The branch that this one is compared with"));
    mView = new DiffView;
    mView->setAcceptDrops(false); // They go to the window

    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    auto *leftBar = new QHBoxLayout;
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftBar->setContentsMargins(6, 6, 6, 6);
    leftBar->addWidget(add);
    leftBar->addStretch();
    leftBar->addWidget(mFollow);
    leftLayout->addLayout(leftBar);
    leftLayout->addWidget(mTree);

    auto *right = new QWidget;
    auto *rightLayout = new QVBoxLayout(right);
    auto *rightBar = new QHBoxLayout;
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);
    rightBar->setContentsMargins(6, 6, 6, 6);
    rightBar->addWidget(mTitle, 1);
    rightBar->addWidget(mCompare);
    rightBar->addWidget(mBase);
    rightLayout->addLayout(rightBar);
    rightLayout->addWidget(mView);

    mSplitter = new QSplitter;
    mSplitter->addWidget(left);
    mSplitter->addWidget(right);
    mSplitter->setStretchFactor(1, 1);
    mSplitter->setChildrenCollapsible(false);
    mSplitter->setSizes({420, 780});
    setCentralWidget(mSplitter);
    resize(1200, 750);

    connect(add, &QPushButton::clicked, this, [this]() {
        QString folder = QFileDialog::getExistingDirectory(this, tr("Add Folder"), mSettings.value("lastFolder"_L1).toString());
        if (!folder.isEmpty()) {
            mSettings.setValue("lastFolder"_L1, QFileInfo(folder).path());
            addFolders({folder});
        }
    });
    connect(mFollow, &QCheckBox::toggled, this, [this](bool on) {
        if (on) {
            goToNewest(false);
        } else {
            mFollowTimer.stop();
            mFollowRepo = nullptr;
            mScrollToChange = false;
        }
        save();
    });
    connect(mView, &DiffView::userMoved, this, &MainWindow::userMoved);
    connect(mTree, &QTreeView::pressed, this, &MainWindow::userMoved);
    connect(mTree->verticalScrollBar(), &QScrollBar::actionTriggered, this, &MainWindow::userMoved);
    connect(mTree->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this](const QItemSelection &selected) {
        if (!mUpdatingTree && !selected.isEmpty()) {
            userMoved();
            const QModelIndex index = selected.indexes().first();
            const FileChange *file = mModel.file(index);
            showChanges(mModel.repo(index), file ? file->path : QString());
        }
    });
    connect(mTree, &QTreeView::expanded, this, &MainWindow::save);
    connect(mTree, &QTreeView::collapsed, this, &MainWindow::save);
    connect(mTree, &QTreeView::customContextMenuRequested, this, &MainWindow::showMenu);
    connect(mCompare, &QComboBox::activated, this, [this](int index) {
        if (mRepo) {
            mRepo->setCompare(index == 1, mRepo->wantedBase());
            updateHeader();
            save();
        }
    });
    connect(mBase, &QPushButton::clicked, this, &MainWindow::showBases);

    // The ages of the files are in minutes
    mAgeTimer.setInterval(20000);
    mAgeTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&mAgeTimer, &QTimer::timeout, mTree->viewport(), qOverload<>(&QWidget::update));
    mAgeTimer.start();

    mSlowDiff.setSingleShot(true);
    mSlowDiff.setInterval(300);
    connect(&mSlowDiff, &QTimer::timeout, this, [this]() {
        mView->clearDiff(tr("Reading…"));
        mTargetInView = -1;
    });
    mFollowTimer.setSingleShot(true);
    mFollowTimer.setInterval(followMs);
    connect(&mFollowTimer, &QTimer::timeout, this, [this]() {
        if (mFollowRepo) {
            followTo(mFollowRepo, mFollowPath);
        }
    });

    load();
    mLoading = false;
    mSinceRefresh.start();
    updateHeader();
}

MainWindow::~MainWindow()
{
    if (mDiffCancel) {
        *mDiffCancel = true;
    }
    disconnect(mTree->selectionModel(), nullptr, this, nullptr);
    qDeleteAll(findChildren<Repo *>()); // This also stops git, so that the pools do not have to wait
}

void MainWindow::load()
{
    restoreGeometry(mSettings.value("geometry"_L1).toByteArray());
    mSplitter->restoreState(mSettings.value("splitter"_L1).toByteArray());
    mFollow->setChecked(mSettings.value("follow"_L1, true).toBool());
    const int count = mSettings.beginReadArray("repositories"_L1);
    for (int i = 0; i < count; i++) {
        mSettings.setArrayIndex(i);
        addRepo(mSettings.value("path"_L1).toString(), mSettings.value("wholeBranch"_L1, true).toBool(),
                mSettings.value("base"_L1).toString(), mSettings.value("expanded"_L1, true).toBool());
    }
    mSettings.endArray();
}

void MainWindow::save()
{
    if (mLoading) {
        return;
    }
    mSettings.setValue("follow"_L1, mFollow->isChecked());
    mSettings.remove("repositories"_L1);
    mSettings.beginWriteArray("repositories"_L1, int(mModel.repos().size()));
    for (int i = 0; i < mModel.repos().size(); i++) {
        const Repo *repo = mModel.repos()[i];
        mSettings.setArrayIndex(i);
        mSettings.setValue("path"_L1, repo->path());
        mSettings.setValue("wholeBranch"_L1, repo->wholeBranch());
        mSettings.setValue("base"_L1, repo->wantedBase());
        mSettings.setValue("expanded"_L1, mTree->isExpanded(mModel.index(i, 0)));
    }
    mSettings.endArray();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    mSettings.setValue("geometry"_L1, saveGeometry());
    mSettings.setValue("splitter"_L1, mSplitter->saveState());
    save();
    QMainWindow::closeEvent(event);
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        for (Repo *repo : mModel.repos()) {
            repo->setPaused(isMinimized());
        }
        isMinimized() ? mAgeTimer.stop() : mAgeTimer.start();
    } else if (event->type() == QEvent::ActivationChange && isActiveWindow() && !mLoading
               && mSinceRefresh.elapsed() > refreshWhenActiveMs) {
        mSinceRefresh.start();
        for (Repo *repo : mModel.repos()) {
            repo->refresh();
        }
    }
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    if (!urls.isEmpty() && urls.first().isLocalFile()) {
        event->setDropAction(Qt::LinkAction); // Never move what is dropped
        event->accept();
    }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    QStringList folders;
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl &url : urls) {
        QFileInfo info(url.toLocalFile());
        folders.append(info.isDir() ? info.filePath() : info.path());
    }
    event->setDropAction(Qt::LinkAction);
    event->accept();
    addFolders(folders);
}

Repo *MainWindow::addRepo(const QString &path, bool wholeBranch, const QString &base, bool expanded)
{
    for (Repo *repo : mModel.repos()) {
        if (repo->path() == path) {
            return repo;
        }
    }
    auto *repo = new Repo(path, wholeBranch, base, &mStatePool, this);
    connect(repo, &Repo::updated, this, &MainWindow::repoUpdated);
    mModel.addRepo(repo);
    mTree->setExpanded(mModel.find(repo), expanded);
    save();
    return repo;
}

void MainWindow::addFolders(const QStringList &folders, bool offerMore)
{
    struct Found {
        QStringList repos;
        QStringList without; // Folders that are in no repository
        QList<Offer> worktrees, inside;
    };
    mDiffPool.start([this, folders, offerMore]() {
        Found found;
        for (const QString &folder : folders) {
            const QString path = findRepository(folder);
            if (!path.isEmpty()) {
                found.repos.append(path);
                const QList<Worktree> worktrees = offerMore ? listWorktrees(path) : QList<Worktree>();
                for (const Worktree &worktree : worktrees) {
                    found.worktrees.append({worktree.path, worktree.branch});
                }
                continue;
            }
            // Maybe it is the folder that all of them are in
            found.without.append(folder);
            QDirIterator it(folder, QDir::Dirs | QDir::NoDotAndDotDot);
            while (it.hasNext()) {
                const QString inside = it.next();
                if (QFileInfo::exists(inside + "/.git"_L1)) {
                    found.inside.append({QDir::cleanPath(inside), QString()});
                }
            }
        }
        // The pool is a part of the window, which waits for it before it is gone
        QMetaObject::invokeMethod(this, [this, found, offerMore]() {
            for (const QString &path : found.repos) {
                addRepo(path);
            }
            if (!offerMore) {
                return;
            }
            QList<Offer> offers;
            for (const Offer &offer : found.worktrees + found.inside) {
                auto known = [&](const auto &other) { return other.path == offer.path; };
                auto shown = [&](const Repo *repo) { return repo->path() == offer.path; };
                if (!std::any_of(offers.cbegin(), offers.cend(), known)
                        && !std::any_of(mModel.repos().cbegin(), mModel.repos().cend(), shown)) {
                    offers.append(offer);
                }
            }
            if (!offers.isEmpty()) {
                offerRepos(found.inside.isEmpty() ? tr("This repository has other worktrees. Which ones do you want to add?")
                                                  : tr("Which repositories do you want to add?"), offers);
            } else if (!found.without.isEmpty() && found.inside.isEmpty()) {
                QMessageBox::information(this, tr("Add Folder"), tr("There is no git repository in %1.")
                                         .arg(QDir::toNativeSeparators(found.without.join(", "_L1))));
            }
        }, Qt::QueuedConnection);
    });
}

void MainWindow::offerRepos(const QString &text, const QList<Offer> &offers)
{
    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Add Folder"));
    auto *layout = new QVBoxLayout(dialog);
    auto *list = new QListWidget;
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->addButton(tr("Add"), QDialogButtonBox::AcceptRole);
    layout->addWidget(new QLabel(text));
    layout->addWidget(list);
    layout->addWidget(buttons);
    for (const Offer &offer : offers) {
        QString name = offer.path.section(u'/', -1);
        if (!offer.note.isEmpty() && offer.note != name) {
            name += u"  (%1)"_s.arg(offer.note);
        }
        auto *item = new QListWidgetItem(name, list);
        item->setToolTip(QDir::toNativeSeparators(offer.path));
        item->setData(Qt::UserRole, offer.path);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Unchecked);
    }
    // A click on the name is enough too
    connect(list, &QListWidget::itemActivated, list, [](QListWidgetItem *item) {
        item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(dialog, &QDialog::accepted, this, [this, list]() {
        for (int i = 0; i < list->count(); i++) {
            if (list->item(i)->checkState() == Qt::Checked) {
                addRepo(list->item(i)->data(Qt::UserRole).toString());
            }
        }
    });
    dialog->resize(480, 320);
    dialog->open();
}

void MainWindow::removeRepo(Repo *repo)
{
    if (mFollowRepo == repo) {
        mFollowRepo = nullptr;
    }
    if (mRepo == repo) {
        showChanges(nullptr, QString());
    }
    mUpdatingTree = true;
    mModel.removeRepo(repo);
    mUpdatingTree = false;
    selectInTree(mRepo, mPath, false);
    delete repo;
    save();
}

void MainWindow::repoUpdated(Repo *repo, const QSet<QString> &changedFiles, const QString &newest)
{
    // Keep the rows that the user sees where they are, so remember the first one that will not move by itself
    QModelIndex first = mTree->indexAt(QPoint(0, 0));
    while (first.isValid() && mModel.file(first) && mModel.repo(first) == repo
           && (changedFiles.contains(mModel.file(first)->path) || !repo->file(mModel.file(first)->path))) {
        first = mTree->indexBelow(first);
    }
    const QPersistentModelIndex anchor(first);
    const int before = mTree->visualRect(anchor).top();

    mUpdatingTree = true;
    mModel.updateRepo(repo);
    mUpdatingTree = false;
    selectInTree(mRepo, mPath, false);
    if (anchor.isValid()) {
        QScrollBar *bar = mTree->verticalScrollBar();
        bar->setValue(bar->value() + mTree->visualRect(anchor).top() - before);
    }

    if (repo == mRepo) {
        const FileChange *file = mPath.isEmpty() ? nullptr : repo->file(mPath);
        if (mPath.isEmpty() || repo->state().against != mShownAgainst || mShownFile != (file ? *file : FileChange())) {
            startDiff();
        }
        updateHeader();
    }
    if (!mRepo) {
        goToNewest(true);
    } else if (!newest.isEmpty() && mFollow->isChecked()) {
        followTo(repo, newest);
    }
}

void MainWindow::selectInTree(Repo *repo, const QString &path, bool scroll)
{
    const QModelIndex index = repo ? mModel.find(repo, path) : QModelIndex();
    mUpdatingTree = true;
    if (index != mTree->currentIndex() || !mTree->selectionModel()->isSelected(index)) {
        mTree->setAutoScroll(false);
        mTree->setCurrentIndex(index);
        mTree->setAutoScroll(true);
    }
    if (scroll && index.isValid()) {
        mTree->scrollTo(index);
    }
    mUpdatingTree = false;
}

void MainWindow::userMoved()
{
    mFollow->setChecked(false);
}

void MainWindow::setFollow(bool follow)
{
    mFollow->setChecked(follow);
}

bool MainWindow::follow() const
{
    return mFollow->isChecked();
}

void MainWindow::goToNewest(bool onlyWhenAllAreRead)
{
    Repo *newest = nullptr;
    for (Repo *repo : mModel.repos()) {
        if (onlyWhenAllAreRead && !repo->hasState()) {
            return;
        }
        if (!repo->state().files.isEmpty() && (!newest || repo->state().files.first().changed
                                               > newest->state().files.first().changed)) {
            newest = repo;
        }
    }
    if (newest) {
        followTo(newest, newest->state().files.first().path);
    }
}

void MainWindow::followTo(Repo *repo, const QString &path)
{
    // Stay with the kind of view that the user has
    const QString target = mRepo && mPath.isEmpty() ? QString() : path;
    const bool other = repo != mRepo || target != mPath;
    if (other && mFollowTimer.isActive()) {
        mFollowRepo = repo;
        mFollowPath = path;
        return;
    }
    mFollowRepo = nullptr;
    if (other) {
        mFollowTimer.start();
        showChanges(repo, target);
        mScrollToFile = path;
    } else {
        mScrollToChange = mDiffRunning;
    }
    if (target.isEmpty()) {
        selectInTree(repo, target, false);
        mUpdatingTree = true;
        mTree->scrollTo(mModel.find(repo, path));
        mUpdatingTree = false;
    } else {
        selectInTree(repo, target, true);
    }
}

void MainWindow::showChanges(Repo *repo, const QString &path)
{
    if (repo == mRepo && path == mPath) {
        return;
    }
    mRepo = repo;
    mPath = path;
    mTarget++;
    mScrollToChange = false;
    mScrollToFile.clear();
    updateHeader();
    selectInTree(repo, path, false);
    if (repo) {
        startDiff();
        mSlowDiff.start();
    } else {
        mSlowDiff.stop();
        mView->clearDiff(QString());
        mTargetInView = -1;
    }
}

void MainWindow::startDiff()
{
    if (mDiffRunning) {
        mDiffAgain = true;
        if (mTarget != mRunningTarget) {
            *mDiffCancel = true; // Nobody waits for it any more
        }
        return;
    }
    if (!mRepo) {
        return;
    }

    DiffRequest request;
    request.path = mRepo->path();
    request.against = mRepo->state().against;
    if (mPath.isEmpty()) {
        request.files = mRepo->state().files;
        request.withHeaders = true;
    } else {
        const FileChange *file = mRepo->file(mPath);
        mShownFile = file ? *file : FileChange();
        if (file) {
            request.files.append(*file);
        }
    }
    mShownAgainst = request.against;

    mDiffRunning = true;
    mDiffAgain = false;
    mRunningTarget = mTarget;
    mDiffCancel = std::make_shared<std::atomic_bool>(false);
    mDiffPool.start([this, request, cancel = mDiffCancel, target = mTarget]() {
        const Diff diff = readDiff(request, cancel);
        // The pool is a part of the window, which waits for it before it is gone
        QMetaObject::invokeMethod(this, [this, target, diff]() { diffDone(target, diff); }, Qt::QueuedConnection);
    });
}

void MainWindow::diffDone(int target, const Diff &diff)
{
    mDiffRunning = false;
    const bool cancelled = *mDiffCancel;
    const bool again = mDiffAgain;
    if (target == mTarget && !cancelled) {
        mSlowDiff.stop();
        int line = -1;
        if (mTargetInView == target) {
            line = mView->updateDiff(diff);
        } else {
            mView->setDiff(diff);
        }
        mTargetInView = target;
        if (diff.lines.isEmpty()) {
            mView->clearDiff(!diff.error.isEmpty() ? diff.error
                             : !mRepo->state().error.isEmpty() ? mRepo->state().error : tr("No changes"));
        } else if (!mScrollToFile.isEmpty()) {
            mView->showLine(mPath.isEmpty() ? mView->findFile(mScrollToFile) : -1);
        } else if (mScrollToChange && line >= 0) {
            mView->showLine(line);
        }
        mScrollToFile.clear();
        mScrollToChange = mScrollToChange && again;
    }
    if (again) {
        startDiff();
    }
}

void MainWindow::updateHeader()
{
    mCompare->setVisible(mRepo);
    mBase->setVisible(mRepo && mRepo->wholeBranch());
    if (!mRepo) {
        mTitle->setText(mModel.repos().isEmpty()
                        ? tr("Add a folder with a git repository, or drop it on this window, to see its changes here.")
                        : tr("Select a repository or a file to see its changes."));
        return;
    }
    mTitle->setTextFormat(Qt::PlainText);
    mTitle->setText(mPath.isEmpty() ? tr("All changes in %1").arg(mRepo->name())
                                    : tr("%1 in %2").arg(mPath, mRepo->name()));
    mTitle->setToolTip(mPath.isEmpty() ? QDir::toNativeSeparators(mRepo->path()) : mPath);
    mCompare->setCurrentIndex(mRepo->wholeBranch() ? 1 : 0);
    const QString base = !mRepo->wantedBase().isEmpty() ? mRepo->wantedBase() : mRepo->state().base;
    mBase->setText(base.isEmpty() ? tr("Select Base…") : tr("Since %1").arg(base));
}

void MainWindow::showBases()
{
    mDiffPool.start([this, repo = QPointer<Repo>(mRepo), path = mRepo->path()]() {
        const QStringList branches = listBranches(path);
        QMetaObject::invokeMethod(this, [this, repo, branches]() {
            if (!repo) {
                return;
            }
            auto choose = [this, repo](const QString &base) {
                if (repo) {
                    repo->setCompare(true, base);
                    updateHeader();
                    save();
                }
            };
            auto *menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            auto addBase = [&](const QString &text, const QString &base) {
                QAction *action = menu->addAction(text, this, [choose, base]() { choose(base); });
                action->setCheckable(true);
                action->setChecked(repo->wantedBase() == base);
            };
            addBase(tr("Find Automatically"), QString());
            menu->addSeparator();
            for (const QString &branch : branches.first(std::min<qsizetype>(branches.size(), 25))) {
                if (branch != repo->state().branch) {
                    addBase(QString(branch).replace(u'&', "&&"_L1), branch);
                }
            }
            menu->addSeparator();
            menu->addAction(tr("Other…"), this, [this, repo, choose]() {
                bool ok = false;
                const QString base = QInputDialog::getText(this, tr("Base"), tr("Branch, tag or commit:"),
                                                           QLineEdit::Normal, repo ? repo->wantedBase() : QString(), &ok);
                if (ok) {
                    choose(base.trimmed());
                }
            });
            menu->popup(mBase->mapToGlobal(QPoint(0, mBase->height())));
        }, Qt::QueuedConnection);
    });
}

void MainWindow::showMenu(const QPoint &pos)
{
    const QModelIndex index = mTree->indexAt(pos);
    Repo *repo = mModel.repo(index);
    if (!repo) {
        return;
    }
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (const FileChange *file = mModel.file(index)) {
        const QString path = repo->path() + u'/' + file->path;
        QAction *open = menu->addAction(tr("Open File"), this, [path]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
        open->setEnabled(QFileInfo::exists(path));
        menu->addAction(tr("Copy Path"), this, [path]() {
            QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
        });
    } else {
        const int row = index.row();
        QPointer<Repo> guarded(repo);
        menu->addAction(tr("Open Folder"), this, [path = repo->path()]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
        menu->addAction(tr("Add Other Worktrees…"), this, [this, path = repo->path()]() { addFolders({path}); });
        menu->addSeparator();
        QAction *up = menu->addAction(tr("Move Up"), this, [this, row]() { mModel.moveRepo(row, row - 1); save(); });
        QAction *down = menu->addAction(tr("Move Down"), this, [this, row]() { mModel.moveRepo(row, row + 1); save(); });
        up->setEnabled(row > 0);
        down->setEnabled(row < mModel.repos().size() - 1);
        menu->addSeparator();
        menu->addAction(tr("Remove from List"), this, [this, guarded]() {
            if (guarded) {
                removeRepo(guarded);
            }
        });
    }
    menu->popup(mTree->viewport()->mapToGlobal(pos));
}
