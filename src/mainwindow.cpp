#include "mainwindow.h"
#include "agentclient.h"
#include "askdialog.h"
#include "filesearch.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QToolButton>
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
    mAddPool.setMaxThreadCount(1);
    mAddPool.setExpiryTimeout(5000);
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

    mViewer = new Viewer;
    auto *menu = new QToolButton;
    menu->setText(tr("☰"));
    menu->setToolTip(tr("Menu"));
    menu->setAutoRaise(true);
    menu->setPopupMode(QToolButton::InstantPopup);
    mMenu = new QMenu(this);
    menu->setMenu(mMenu);
    menu->setStyleSheet(u"QToolButton::menu-indicator { image: none; }"_s);
    makeMenu();

    mAllowAgents = new QCheckBox(tr("Agents"));
    mAllowAgents->setToolTip(tr("Let agents on this computer see what is open here and show you places in this window"));
    mAgentStatus = new QLabel;
    mAgentStatus->setContentsMargins(8, 4, 8, 4);
    mAgentStatus->setWordWrap(true);
    mAgentStatus->setTextFormat(Qt::PlainText);

    mAskedBar = new QWidget;
    auto *askedLayout = new QHBoxLayout(mAskedBar);
    askedLayout->setContentsMargins(8, 4, 8, 4);
    mAsked = new QLabel;
    mAsked->setWordWrap(true);
    mAsked->setTextFormat(Qt::PlainText);
    auto *allow = new QPushButton(tr("Allow"));
    auto *refuse = new QPushButton(tr("Not Now"));
    askedLayout->addWidget(mAsked, 1);
    askedLayout->addWidget(allow);
    askedLayout->addWidget(refuse);
    mAskedBar->hide();

    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    auto *leftBar = new QHBoxLayout;
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftBar->setContentsMargins(6, 6, 6, 6);
    leftBar->addWidget(menu);
    leftBar->addWidget(add);
    leftBar->addStretch();
    leftBar->addWidget(mAllowAgents);
    leftBar->addSpacing(6);
    leftBar->addWidget(mFollow);
    leftLayout->addLayout(leftBar);
    leftLayout->addWidget(mAskedBar);
    leftLayout->addWidget(mTree, 3);
    leftLayout->addWidget(makePlacesPanel(), 1);
    leftLayout->addWidget(mAgentStatus);

    mSplitter = new QSplitter;
    mSplitter->addWidget(left);
    mSplitter->addWidget(mViewer);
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
        }
        save();
    });
    connect(mViewer, &Viewer::userMoved, this, &MainWindow::userMoved);
    connect(mViewer, &Viewer::currentChanged, this, &MainWindow::selectCurrent);
    connect(mViewer, &Viewer::compareChanged, this, &MainWindow::save);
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
    connect(mTree, &QTreeView::customContextMenuRequested, this, &MainWindow::showContextMenu);
    connect(mTree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        if (const FileChange *file = mModel.file(index)) {
            mViewer->open({mModel.repo(index), file->path}, Viewer::Keep);
        }
    });

    // The ages of the files are in minutes
    mAgeTimer.setInterval(20000);
    mAgeTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&mAgeTimer, &QTimer::timeout, mTree->viewport(), qOverload<>(&QWidget::update));
    mAgeTimer.start();

    mFollowTimer.setSingleShot(true);
    mFollowTimer.setInterval(followMs);
    connect(&mFollowTimer, &QTimer::timeout, this, [this]() {
        if (mFollowRepo) {
            followTo(mFollowRepo, mFollowPath);
        }
    });

    mAgents = new Agents(windowIdFor(settingsFile), this);
    connect(mAllowAgents, &QCheckBox::toggled, this, [this](bool on) {
        mAgents->setAllowed(on);
        mAskedBar->hide();
        save();
    });
    connect(allow, &QPushButton::clicked, this, [this]() { mAllowAgents->setChecked(true); });
    connect(refuse, &QPushButton::clicked, mAskedBar, &QWidget::hide);
    connect(mAgents, &Agents::changed, this, &MainWindow::updateAgents);
    connect(mAgents, &Agents::asked, this, [this](const QString &name) {
        mAsked->setText(tr("%1 wants to see what is open here and to show you places.").arg(name));
        mAskedBar->show();
        QApplication::alert(this);
    });
    connect(mViewer, &Viewer::askClicked, this, &MainWindow::ask);

    load();
    mLoading = false;
    updateAgents();
    mSinceRefresh.start();
}

MainWindow::~MainWindow()
{
    disconnect(mTree->selectionModel(), nullptr, this, nullptr);
    delete mAgents;
    delete mViewer;
    qDeleteAll(findChildren<Repo *>()); // This also stops git, so that the pools do not have to wait
}

void MainWindow::makeMenu()
{
    auto add = [this](const QString &text, const QKeySequence &keys, auto function) {
        QAction *action = mMenu->addAction(text, this, function);
        action->setShortcut(keys);
        addAction(action); // The shortcut also works when the menu is closed
        return action;
    };
    add(tr("Go to File or Repository…"), Qt::CTRL | Qt::Key_P, [this]() { searchFile(); });
    add(tr("Back"), Qt::ALT | Qt::Key_Left, [this]() { mViewer->goBack(); });
    add(tr("Forward"), Qt::ALT | Qt::Key_Right, [this]() { mViewer->goForward(); });
    mMenu->addSeparator();
    add(tr("Next Changed File"), Qt::CTRL | Qt::Key_Down, [this]() { changeFile(1); });
    add(tr("Previous Changed File"), Qt::CTRL | Qt::Key_Up, [this]() { changeFile(-1); });
    add(tr("Changes or Whole File"), Qt::CTRL | Qt::Key_D, [this]() { mViewer->toggleWholeFile(); });
    add(tr("Find in Text"), QKeySequence::Find, [this]() { mViewer->startFind(); });
    mMenu->addSeparator();
    add(tr("Keep Open in a Tab"), Qt::CTRL | Qt::Key_K, [this]() { mViewer->open(mViewer->current(), Viewer::Keep); });
    add(tr("Next Tab"), Qt::CTRL | Qt::Key_Tab, [this]() { mViewer->changeTab(1); });
    add(tr("Previous Tab"), Qt::CTRL | Qt::SHIFT | Qt::Key_Tab, [this]() { mViewer->changeTab(-1); });
    add(tr("Close Tab"), Qt::CTRL | Qt::Key_W, [this]() { mViewer->closeTab(); });
    mMenu->addSeparator();
    add(tr("Ask an Agent…"), Qt::CTRL | Qt::Key_Return, [this]() { ask(); });
    add(tr("Next Place"), Qt::ALT | Qt::Key_Down, [this]() { changePlace(1); });
    add(tr("Previous Place"), Qt::ALT | Qt::Key_Up, [this]() { changePlace(-1); });
    add(tr("Back to Where You Were"), Qt::ALT | Qt::Key_Home, [this]() { leavePlaces(); });
    mMenu->addSeparator();
    add(tr("Follow"), Qt::CTRL | Qt::Key_L, [this]() { mFollow->toggle(); });
    QAction *numbers = mMenu->addAction(tr("Repository 1 to 9 in the list\tCtrl+1 to 9"));
    numbers->setEnabled(false);
    for (int i = 0; i < 9; i++) {
        auto *shortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i)), this);
        connect(shortcut, &QShortcut::activated, this, [this, i]() {
            if (i < mModel.repos().size()) {
                userMoved();
                mViewer->open({mModel.repos()[i]});
                mTree->scrollTo(mModel.index(i, 0), QAbstractItemView::PositionAtTop);
            }
        });
    }
}

QWidget *MainWindow::makePlacesPanel()
{
    mPlacesPanel = new QWidget;
    auto *layout = new QVBoxLayout(mPlacesPanel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    mPlacesTitle = new QLabel;
    mPlacesTitle->setTextFormat(Qt::PlainText);
    mPlacesTitle->setWordWrap(true);
    mPlacesTitle->setStyleSheet(u"background: #f0b41e; color: black; padding: 5px 8px; font-weight: bold;"_s);
    mPlacesList = new QListWidget;
    mPlacesList->setFrameShape(QFrame::NoFrame);
    mPlacesList->setWordWrap(true);
    mPlacesList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(6, 4, 6, 4);
    auto *back = new QPushButton(tr("Back to Where You Were"));
    back->setToolTip(tr("Alt+Home"));
    auto *previous = new QToolButton;
    auto *next = new QToolButton;
    previous->setArrowType(Qt::UpArrow);
    previous->setToolTip(tr("Previous place (Alt+Up)"));
    next->setArrowType(Qt::DownArrow);
    next->setToolTip(tr("Next place (Alt+Down)"));
    auto *close = new QPushButton(tr("Close"));
    close->setToolTip(tr("Remove this list and stay here"));
    buttons->addWidget(back);
    buttons->addWidget(previous);
    buttons->addWidget(next);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addWidget(mPlacesTitle);
    layout->addWidget(mPlacesList);
    layout->addLayout(buttons);
    mPlacesPanel->hide();

    connect(back, &QPushButton::clicked, this, &MainWindow::leavePlaces);
    connect(previous, &QToolButton::clicked, this, [this]() { changePlace(-1); });
    connect(next, &QToolButton::clicked, this, [this]() { changePlace(1); });
    connect(close, &QPushButton::clicked, this, &MainWindow::clearPlaces);
    connect(mPlacesList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < mPlaces.size()) {
            userMoved();
            mViewer->open(mPlaces[row]);
        }
    });
    // Also when it is the current one but the user went somewhere else
    connect(mPlacesList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        mViewer->open(mPlaces[mPlacesList->row(item)]);
    });
    return mPlacesPanel;
}

void MainWindow::showPlaces(const QString &by, const QList<Location> &places)
{
    // Remember where the user was, but not when that is a place from an agent too
    const Location current = mViewer->current();
    const bool isPlace = std::any_of(mPlaces.cbegin(), mPlaces.cend(), [&](const Location &place) {
        return place.isSamePlace(current);
    });
    if (!isPlace || !mBefore.repo) {
        mBefore = current;
        mFollowBefore = mFollow->isChecked();
    }

    mPlaces.clear(); // Nothing is opened while the list changes
    mPlacesList->clear();
    for (const Location &place : places) {
        QString text = u"%1. %2"_s.arg(mPlacesList->count() + 1)
                       .arg(place.path.isEmpty() ? tr("All changes") : place.path.section(u'/', -1));
        if (place.firstLine > 0) {
            text += u":%1"_s.arg(place.firstLine);
        }
        text += u"  –  "_s + place.repo->name();
        if (!place.note.isEmpty()) {
            text += u'\n' + place.note;
        }
        mPlacesList->addItem(new QListWidgetItem(colorIcon(place.repo->color()), text));
    }
    mPlaces = places;
    mPlacesTitle->setText(places.size() == 1 ? tr("%1 shows you a place").arg(by)
                                             : tr("%1 shows you %2 places").arg(by).arg(places.size()));
    mPlacesPanel->show();
    mPlacesList->setCurrentRow(0);
    // Tells that something happened without taking the focus from where the user is
    if (!isActiveWindow()) {
        QApplication::alert(this);
    }
}

void MainWindow::clearPlaces()
{
    mPlaces.clear();
    mPlacesList->clear();
    mPlacesPanel->hide();
    mBefore = Location();
}

void MainWindow::changePlace(int step)
{
    const int row = mPlacesList->currentRow() + step;
    if (row >= 0 && row < mPlaces.size()) {
        mPlacesList->setCurrentRow(row);
    }
}

void MainWindow::leavePlaces()
{
    if (mPlacesPanel->isHidden()) {
        return;
    }
    const Location before = mBefore;
    clearPlaces();
    mViewer->open(before);
    mFollow->setChecked(mFollowBefore);
}

void MainWindow::ask()
{
    auto *dialog = new AskDialog(mAgents, mViewer, mPlaces, this);
    dialog->show();
}

void MainWindow::updateAgents()
{
    mAllowAgents->setChecked(mAgents->allowed());
    QStringList names;
    for (const Agents::Waiting &waiting : mAgents->waiting()) {
        names.append(waiting.name);
    }
    QStringList lines;
    if (!names.isEmpty()) {
        lines.append(names.size() == 1 ? tr("● %1 waits for your request").arg(names[0])
                                       : tr("● Waiting for your request: %1").arg(names.join(", "_L1)));
    }
    if (!mAgents->lastAction().isEmpty()) {
        lines.append(mAgents->lastAction() + QDateTime::currentDateTime().toString(u" (HH:mm)"_s));
    }
    mAgentStatus->setText(lines.join(u'\n'));
    mAgentStatus->setVisible(mAgents->allowed() && !lines.isEmpty());
}

void MainWindow::bringForward()
{
    if (isMinimized()) {
        setWindowState(windowState() & ~Qt::WindowMinimized);
    }
    show();
    raise();
    activateWindow();
}

void MainWindow::searchFile()
{
    auto *search = new FileSearch(mModel.repos(), this);
    connect(search, &FileSearch::chosen, this, [this](Repo *repo, const QString &path, int line, bool keep) {
        userMoved();
        Location location{repo, path};
        location.wholeFile = !path.isEmpty() && (line > 0 || !repo->file(path));
        location.firstLine = location.wholeFile ? line : 0;
        mViewer->open(location, keep ? Viewer::Keep : Viewer::Preview);
    });
    search->open();
}

void MainWindow::changeFile(int step)
{
    const Location location = mViewer->current();
    QModelIndex index = location.repo ? mModel.find(location.repo, location.path) : QModelIndex();
    if (!index.isValid() && location.repo) {
        index = mModel.find(location.repo);
    }
    // Also into the next repository
    do {
        index = !index.isValid() ? mModel.index(0, 0) : step > 0 ? mTree->indexBelow(index) : mTree->indexAbove(index);
    } while (index.isValid() && !mModel.file(index));
    if (const FileChange *file = mModel.file(index)) {
        userMoved();
        mViewer->open({mModel.repo(index), file->path});
        mTree->scrollTo(index);
    }
}

void MainWindow::load()
{
    restoreGeometry(mSettings.value("geometry"_L1).toByteArray());
    mSplitter->restoreState(mSettings.value("splitter"_L1).toByteArray());
    mFollow->setChecked(mSettings.value("follow"_L1, true).toBool());
    mAllowAgents->setChecked(mSettings.value("agents"_L1, false).toBool());
    const int count = mSettings.beginReadArray("repositories"_L1);
    for (int i = 0; i < count; i++) {
        mSettings.setArrayIndex(i);
        addRepo(mSettings.value("path"_L1).toString(), mSettings.value("wholeBranch"_L1, true).toBool(),
                mSettings.value("base"_L1).toString(), mSettings.value("expanded"_L1, true).toBool())
            ->setColorIndex(mSettings.value("color"_L1, i).toInt());
    }
    mSettings.endArray();
    const int tabs = mSettings.beginReadArray("tabs"_L1);
    for (int i = 0; i < tabs; i++) {
        mSettings.setArrayIndex(i);
        const QString path = mSettings.value("repository"_L1).toString();
        for (Repo *repo : mModel.repos()) {
            if (repo->path() == path) {
                mViewer->open({repo, mSettings.value("file"_L1).toString(), mSettings.value("wholeFile"_L1).toBool()},
                              Viewer::Keep);
            }
        }
    }
    mSettings.endArray();
}

void MainWindow::save()
{
    if (mLoading) {
        return;
    }
    mSettings.setValue("follow"_L1, mFollow->isChecked());
    mSettings.setValue("agents"_L1, mAllowAgents->isChecked());
    mSettings.remove("repositories"_L1);
    mSettings.beginWriteArray("repositories"_L1, int(mModel.repos().size()));
    for (int i = 0; i < mModel.repos().size(); i++) {
        const Repo *repo = mModel.repos()[i];
        mSettings.setArrayIndex(i);
        mSettings.setValue("path"_L1, repo->path());
        mSettings.setValue("wholeBranch"_L1, repo->wholeBranch());
        mSettings.setValue("base"_L1, repo->wantedBase());
        mSettings.setValue("expanded"_L1, mTree->isExpanded(mModel.index(i, 0)));
        mSettings.setValue("color"_L1, repo->colorIndex());
    }
    mSettings.endArray();
    mSettings.remove("tabs"_L1);
    mSettings.beginWriteArray("tabs"_L1);
    int index = 0;
    const QList<Location> tabs = mViewer->keptTabs();
    for (const Location &location : tabs) {
        if (location.commit.isEmpty()) {
            mSettings.setArrayIndex(index++);
            mSettings.setValue("repository"_L1, location.repo->path());
            mSettings.setValue("file"_L1, location.path);
            mSettings.setValue("wholeFile"_L1, location.wholeFile);
        }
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
    int color = 0; // The first one that no other has
    auto used = [&]() {
        return std::any_of(mModel.repos().cbegin(), mModel.repos().cend(), [&](const Repo *other) {
            return other->colorIndex() == color;
        });
    };
    while (used()) {
        color++;
    }
    repo->setColorIndex(color);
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
    mAddPool.start([this, folders, offerMore]() {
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
    mViewer->repoRemoved(repo);
    if (std::any_of(mPlaces.cbegin(), mPlaces.cend(), [&](const Location &place) { return place.repo == repo; })) {
        clearPlaces();
    }
    mUpdatingTree = true;
    mModel.removeRepo(repo);
    mUpdatingTree = false;
    selectCurrent();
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
    selectCurrent();
    if (anchor.isValid()) {
        QScrollBar *bar = mTree->verticalScrollBar();
        bar->setValue(bar->value() + mTree->visualRect(anchor).top() - before);
    }

    mViewer->repoUpdated(repo);
    if (!mViewer->current().repo) {
        goToNewest(true);
    } else if (!newest.isEmpty() && mFollow->isChecked()) {
        followTo(repo, newest);
    }
}

void MainWindow::selectCurrent()
{
    const Location location = mViewer->current();
    selectInTree(location.repo, location.commit.isEmpty() ? location.path : QString(), false);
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
    const Location current = mViewer->current();
    const bool all = current.repo && current.path.isEmpty() && current.commit.isEmpty();
    Location location{repo, all ? QString() : path};
    location.wholeFile = !all && current.repo == repo && current.path == path && current.wholeFile;
    const bool other = !current.isSameFile(location);
    if (other && mFollowTimer.isActive()) {
        mFollowRepo = repo;
        mFollowPath = path;
        return;
    }
    mFollowRepo = nullptr;
    if (other) {
        mFollowTimer.start();
        mViewer->open(location, Viewer::Follow);
    }
    mViewer->scrollToChange(path);

    const QModelIndex index = mModel.find(repo, path);
    mUpdatingTree = true;
    mTree->scrollTo(index);
    mUpdatingTree = false;
}

void MainWindow::showChanges(Repo *repo, const QString &path)
{
    mViewer->open({repo, path});
}

void MainWindow::showContextMenu(const QPoint &pos)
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
        const Location location{repo, file->path};
        menu->addAction(tr("Open in a New Tab"), this, [this, location]() { mViewer->open(location, Viewer::Keep); });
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
