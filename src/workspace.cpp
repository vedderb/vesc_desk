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

#include "workspace.h"
#include "actionlog.h"
#include "agentclient.h"
#include "askdialog.h"
#include "browsedialog.h"
#include "comments.h"
#include "config.h"
#include "dialogs.h"
#include "diffview.h"
#include "fileprogram.h"
#include "filespanel.h"
#include "listbar.h"
#include "logpanel.h"
#include "menus.h"
#include "offerdialog.h"
#include "pagetab.h"
#include "placespanel.h"
#include "reposet.h"
#include "reviewpanel.h"
#include "searchdialog.h"
#include "sidesplitter.h"
#include "symbols.h"
#include "theme.h"
#include "tools.h"
#ifdef HAS_TERMINAL
#include "chatpanel.h"
#include "partsplitter.h"
#include "terminalpanel.h"
#endif
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr int followMs = 1500;
constexpr int saveMs = 1000;
constexpr int longestSaveMs = 10000; // While something changes all the time
constexpr int maxSavedHistory = 50;

}

Workspace::Workspace(const QString &stateFile, QWidget *parent, const std::shared_ptr<RepoSource> &source)
    : Tab(parent), mSettings(stateFile, QSettings::IniFormat), mSource(source)
{
    mStatePool.setMaxThreadCount(2);
    mStatePool.setExpiryTimeout(5000);
    mAddPool.setMaxThreadCount(1);
    mAddPool.setExpiryTimeout(5000);

    mViewer = new Viewer;
    mSplitter = new SideSplitter(420, this);
    mSplitter->addWidget(makeLeft());
    makeCommands(); // Some are switches, which show how the buttons are
    mRight = new QStackedWidget;
    mRight->addWidget(mViewer);
    mSplitter->addWidget(mRight);
    mSplitter->setStretchFactor(1, 1);
    mSplitter->setSizes({420, 780});
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(makeAskedBar());
    layout->addWidget(makeTerminals(), 1);

    mAgents = new Agents(tabIdFor(stateFile), this);
    connectList();
    connectParts();
    setFocusProxy(mTree); // Until a review is shown

    load();
#ifdef HAS_TERMINAL
    if (mTerminals) {
        mTerminals->load(mSettings);
    }
    mChats->load(mSettings);
#endif
    mLoading = false;
    readSet(mSettings.value("openAll"_L1).toBool());
    loadSession();
    loadList();
    mDescriptionWanted = isLocal() && mList == Review && mSettings.value("describing"_L1).toBool(); // When the branch is known
    updateSymbols();
    updateFolders();
    updateAgents();
    // A click on a button does not take the keyboard, or the next space would press it again. The Tab key still goes there.
    for (auto *button : findChildren<QAbstractButton *>()) {
        if (button->focusPolicy() != Qt::NoFocus) {
            button->setFocusPolicy(Qt::TabFocus);
        }
    }
}

Workspace::~Workspace()
{
    *mClosed = true;
    disconnect(mTree->selectionModel(), nullptr, this, nullptr);
    delete mAgents;
    delete mDescription; // Saves itself while the repository is there
    delete mViewer;
    qDeleteAll(findChildren<Repo *>()); // This also stops git, so that the pools do not have to wait
}

// And the chats, with what is there until now. The terminals of another computer are not in here.
QWidget *Workspace::makeTerminals()
{
#ifdef HAS_TERMINAL
    if (isLocal()) {
        mTerminals = new TerminalPanel(&mModel);
        mTerminals->setTab(tabIdFor(file()));
        connect(mTerminals, &TerminalPanel::agentStarted, this, [this]() { mAllowAgents->setChecked(true); });
    }
    auto *files = new PartSplitter(0.36);
    files->addWidget(mSplitter);
    mChats = new ChatPanel(&mModel, tabIdFor(file()), files, !isLocal());
    connect(mChats->button(), &QToolButton::clicked, this, &Workspace::toggleChat);
    connect(mChats, &ChatPanel::started, this, [this]() { mAllowAgents->setChecked(true); });
    connect(mChats, &ChatPanel::changed, this, &Workspace::saveSoon);
    connect(mChats, &ChatPanel::closed, this, [this]() { mViewer->view()->setFocus(); });
    connect(mChats, &ChatPanel::fileWanted, this, &Workspace::showFile);
    connect(mChats, &ChatPanel::terminalWanted, this, &Workspace::startTask);
    if (!mTerminals) {
        return files;
    }
    mChats->setLower(mTerminals);
    connect(mTerminals, &TerminalPanel::chatWanted, mChats, &ChatPanel::start);
    connect(mTerminals, &TerminalPanel::taskEnded, mChats, &ChatPanel::tryAgain);
    mTerminals->addButton(mChats->button());
    connect(mTerminals, &TerminalPanel::changed, this, &Workspace::saveSoon);
    connect(mTerminals, &TerminalPanel::closed, this, [this]() { mViewer->view()->setFocus(); });
    connect(mTerminals, &TerminalPanel::fileWanted, this, &Workspace::showFile);
    return mTerminals->placeBelow(files);
#else
    return mSplitter;
#endif
}

QWidget *Workspace::makeLeft()
{
    auto *add = new QPushButton(tr("Add…"));
    add->setToolTip(tr("Add a git repository or a worktree. A folder can be dropped on the window too."));
    mView = new QPushButton;
    mView->setAccessibleName(tr("View"));
    mView->setToolTip(tr("What the repository is compared with, the order of the files, and which ones are listed"));
    mFollow = new QPushButton(tr("Follow"));
    mFollow->setAccessibleName(mFollow->text());
    mFollow->setCheckable(true);
    mFollow->setToolTip(tr("Follow: go to the file that was just changed. This turns off when you select or scroll something."));

    auto *lists = new QWidget;
    lists->setObjectName(u"lists"_s);
    auto *listsLayout = new QHBoxLayout(lists);
    listsLayout->setContentsMargins(0, 0, 0, 0);
    listsLayout->setSpacing(0);
    mLists = new QButtonGroup(this);
    const QList<std::array<QString, 3>> names{
        {tr("Changes"), u"edit"_s, tr("The files that are different, and what changed in them")},
        {tr("Files"), u"file"_s, tr("All files in their folders, also those that did not change")},
        {tr("Review"), u"commits"_s, tr("The commits of a branch and what each one changed, with a description for the pull request")},
        {tr("Log"), u"log"_s, tr("All commits of the repository, of any branch or of one file, with a filter")}};
    QList<ListBar::Button> listButtons;
    for (int i = 0; i < names.size(); i++) {
        const auto &[text, symbol, tip] = names[i];
        auto *button = new QPushButton(text);
        listButtons.append({button, symbol});
        button->setToolTip(tr("%1: %2").arg(text, tip));
        button->setCheckable(true);
        button->setChecked(i == mList);
        mLists->addButton(button, i);
        listsLayout->addWidget(button);
    }

    mTree = new RepoTree;
    mTree->setModel(&mModel);
    mTree->setItemDelegate(new RepoDelegate(mTree));
    mTree->setExpandsOnDoubleClick(true);
    mTree->setFiles([this](const QModelIndex &index) {
        const FileChange *file = mModel.file(index);
        return file && file->status != 'D' ? file->path : QString();
    }, true, mSource);

    mAllowAgents = new QPushButton(tr("Agents"));
    mAllowAgents->setAccessibleName(mAllowAgents->text());
    mAllowAgents->setCheckable(true);
    mAllowAgents->setToolTip(isLocal() ? tr("Agents: let those on this computer see what is open here and show you places in this window")
                                       : tr("Agents: let those on the other computer see what is open and show you places"));
    mAllowPictures = new QPushButton;
    mAllowPictures->setAccessibleName(tr("Pictures"));
    mAllowPictures->setCheckable(true);
    mAllowPictures->setEnabled(false); // Always there, so that nothing moves
    mAllowPictures->setToolTip(tr("Pictures: let agents also take pictures of %1, so that you can talk about what you see. For this Agents has to be on.\n"
                                  "They show everything in it while this tab is open, also comments that you did not send.")
                               .arg(isLocal() ? tr("this window") : tr("the window on the other computer")));
    mAgentStatus = new QLabel;
    mAgentStatus->setObjectName(u"agents"_s);
    mAgentStatus->setContentsMargins(6, 2, 6, 2);
    mAgentStatus->setWordWrap(true);
    mAgentStatus->setTextFormat(Qt::PlainText);

    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    mListBar = new ListBar({mFollow, mAllowAgents}, listButtons);
    mListBar->setObjectName(u"listBar"_s);
    auto *leftBar = new QHBoxLayout(mListBar);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftBar->setContentsMargins(4, 2, 4, 2);
    leftBar->setSpacing(4);
    leftBar->addWidget(add);
    leftBar->addWidget(lists);
    leftBar->addWidget(mView);
    leftBar->addStretch();
    leftBar->addWidget(mFollow);
    leftBar->addWidget(mAllowAgents);
    leftBar->addWidget(mAllowPictures);
    QSizePolicy policy = mFollow->sizePolicy();
    policy.setRetainSizeWhenHidden(true); // It is not for all lists, but the others stay where they are
    mFollow->setSizePolicy(policy);
    leftLayout->addWidget(mListBar);
    mFolders = new QWidget;
    mFolders->setObjectName(u"onlyFolders"_s);
    mFolders->setAttribute(Qt::WA_StyledBackground);
    auto *folders = new QVBoxLayout(mFolders);
    folders->setContentsMargins(6, 1, 2, 1);
    folders->setSpacing(0);
    leftLayout->addWidget(mFolders);
    leftLayout->addWidget(mTree, 3);
    mFiles = new FilesPanel(&mModel, mSource);
    mFiles->hide();
    leftLayout->addWidget(mFiles, 3);
    mReview = new ReviewPanel(&mModel);
    mReview->hide();
    leftLayout->addWidget(mReview, 3);
    mLog = new LogPanel(&mModel);
    mLog->hide();
    leftLayout->addWidget(mLog, 3);
    mPlaces = new PlacesPanel;
    leftLayout->addWidget(mPlaces, 1);
    mCommentPanel = new CommentPanel;
    leftLayout->addWidget(mCommentPanel, 1);
    leftLayout->addWidget(mAgentStatus);
    connect(add, &QPushButton::clicked, this, &Workspace::chooseFolder);
    return left;
}

// When an agent that is not allowed yet wants something
QWidget *Workspace::makeAskedBar()
{
    mAskedBar = new QWidget;
    auto *askedLayout = new QHBoxLayout(mAskedBar);
    askedLayout->setContentsMargins(6, 2, 4, 2);
    mAskedBar->setObjectName(u"asked"_s);
    mAskedBar->setAttribute(Qt::WA_StyledBackground);
    mAsked = new QLabel;
    mAsked->setWordWrap(true);
    mAsked->setTextFormat(Qt::PlainText);
    auto *allow = new QPushButton(tr("Allow"));
    allow->setToolTip(tr("Turns on Agents, until you turn it off"));
    auto *refuse = new QPushButton(tr("Not Now"));
    refuse->setToolTip(tr("It can see nothing, and can ask again"));
    askedLayout->addWidget(mAsked, 1);
    askedLayout->addWidget(allow);
    askedLayout->addWidget(refuse);
    mAskedBar->hide();
    connect(allow, &QPushButton::clicked, this, [this]() { mAllowAgents->setChecked(true); });
    connect(refuse, &QPushButton::clicked, mAskedBar, &QWidget::hide);
    return mAskedBar;
}

void Workspace::connectList()
{
    connect(mTree, &QTreeView::pressed, this, [this](const QModelIndex &index) {
        if (mModel.olderCount(index) == 0) {
            userMoved();
        }
    });
    connect(mTree, &QTreeView::clicked, this, [this](const QModelIndex &index) {
        if (mModel.olderCount(index) > 0 && mModel.order().olderHours == 0) {
            showContextMenu(mTree->visualRect(index).bottomLeft());
        } else if (mModel.olderCount(index) > 0) {
            Repo *repo = mModel.repo(index);
            mUpdatingTree = true;
            mModel.setOlderShown(repo, !mModel.isOlderShown(repo));
            mUpdatingTree = false;
            selectCurrent();
            save();
        } else if (Repo *repo = mModel.repo(index)) {
            // It can be the current one while the viewer has a commit
            const FileChange *file = mModel.file(index);
            const Location location{repo, file ? file->path : QString()};
            if (!mViewer->current().isSameFile(location) || mRight->currentWidget() != mViewer) {
                showChanges(location.repo, location.path);
            }
        }
    });
    connect(mTree->verticalScrollBar(), &QScrollBar::actionTriggered, this, &Workspace::userMoved);
    connect(mTree->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this](const QItemSelection &selected) {
        const QModelIndexList indexes = selected.indexes(); // Without those that can not be selected
        if (!mUpdatingTree && !indexes.isEmpty()) {
            userMoved();
            const QModelIndex index = indexes.first();
            const FileChange *file = mModel.file(index);
            ActionLog::add(u"list"_s, {{u"repository"_s, mModel.repo(index)->path()}, {u"file"_s, file ? file->path : QString()}});
            showChanges(mModel.repo(index), file ? file->path : QString());
        }
    });
    connect(mTree, &RepoTree::programWanted, this, [this](const QModelIndex &index) { openInProgram(mModel.repo(index), mModel.file(index)->path); });
    connect(mFiles, &FilesPanel::programWanted, this, &Workspace::openInProgram);
    connect(mTree, &QTreeView::expanded, this, &Workspace::save);
    connect(mTree, &QTreeView::collapsed, this, &Workspace::save);
    connect(mTree, &QTreeView::customContextMenuRequested, this, &Workspace::showContextMenu);
    connect(mTree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
        if (const FileChange *file = mModel.file(index)) {
            mViewer->open({mModel.repo(index), file->path}, Viewer::Keep);
        }
    });

    // The ages of the files are in minutes
    mAgeTimer.setInterval(20000);
    mAgeTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&mAgeTimer, &QTimer::timeout, this, [this]() {
        mUpdatingTree = true;
        mModel.updateAges();
        mUpdatingTree = false;
        mTree->viewport()->update();
    });
    mAgeTimer.start();
}

void Workspace::connectParts()
{
    connect(mView, &QPushButton::clicked, this, [this]() {
        if (Repo *repo = shownRepo()) {
            mViewer->readBranches(repo, [this, repo](const QList<Branch> &branches) { showListMenu(repo, branches); });
        } else {
            showListMenu(nullptr, {});
        }
    });
    connect(mFollow, &QPushButton::toggled, this, [this](bool on) {
        if (on && !mLoading) {
            goToNewest(false);
        } else if (!on) {
            mFollowTimer.stop();
            mFollowRepo = nullptr;
        }
        save();
    });
    connect(mViewer, &Viewer::userMoved, this, &Workspace::userMoved);
    connect(mViewer, &Viewer::currentChanged, this, &Workspace::selectCurrent);
    connect(mViewer, &Viewer::currentChanged, this, [this]() {
        // The user has seen a single one when they go on. With more of them they can come back for the next.
        if (mPlaces->places().size() == 1 && !mPlaces->places()[0].isSameFile(mViewer->current())) {
            mPlaces->clear();
        }
    });
    connect(mPlaces, &PlacesPanel::opened, this, [this](const Location &location) {
        userMoved();
        mViewer->open(location);
    });
    connect(mPlaces, &PlacesPanel::left, this, [this](const PlacesPanel::Before &before) {
        mViewer->open(before.location);
        mFollow->setChecked(before.follow);
    });
    connect(mPlaces, &PlacesPanel::changed, this, &Workspace::saveSoon);
    connect(mViewer, &Viewer::currentChanged, this, &Workspace::saveSoon);
    connect(mViewer, &Viewer::sessionChanged, this, &Workspace::saveSoon);
    connect(mSplitter, &QSplitter::splitterMoved, this, &Workspace::saveSoon);
    connect(mViewer, &Viewer::compareChanged, this, [this]() {
        updateFolders();
        save();
    });
    connect(mReview, &ReviewPanel::menuWanted, this, [this](const QString &path, const QPoint &pos) {
        auto *menu = makeMenu(this);
        if (!path.isEmpty()) {
            addShowInFiles(menu, mReview->repo(), path);
            menu->addSeparator();
        }
        addLogAction(menu, mReview->repo(), path, true);
        addFolderActions(menu, mReview->repo(), path);
        menu->popup(pos);
    });
    connect(mLog, &LogPanel::menuWanted, this, [this](const QString &hash, const QString &path, const QPoint &pos) {
        auto *menu = makeMenu(this);
        if (!path.isEmpty()) {
            addShowInFiles(menu, mLog->repo(), path);
            addLogAction(menu, mLog->repo(), path, true);
        }
        menu->addAction(tr("Show Message"), this, [this, hash]() { mLog->showMessage(hash); });
        menu->addAction(tr("Copy Hash"), this, [hash]() { QGuiApplication::clipboard()->setText(hash); });
        menu->popup(pos);
    });
    connect(mLog, &LogPanel::changed, this, &Workspace::saveSoon);
    connect(mLog, &LogPanel::opened, this, [this](const Location &location, bool keep) {
        userMoved();
        mViewer->open(location, keep ? Viewer::Keep : Viewer::Preview);
    });

    mSaveTimer.setSingleShot(true);
    mSaveTimer.setInterval(saveMs);
    connect(&mSaveTimer, &QTimer::timeout, this, &Workspace::saveSession);

    mFollowTimer.setSingleShot(true);
    mFollowTimer.setInterval(followMs);
    connect(&mFollowTimer, &QTimer::timeout, this, [this]() {
        if (mFollowRepo) {
            followTo(mFollowRepo, mFollowPath);
        }
    });

    connect(mAllowPictures, &QPushButton::toggled, this, [this](bool on) {
        mAgents->setPicturesAllowed(on);
        save();
    });
    connect(mAllowAgents, &QPushButton::toggled, this, [this](bool on) {
        if (!mLoading) {
            ActionLog::add(u"agents"_s, {{u"allowed"_s, on}});
        }
        mAgents->setAllowed(on);
        mAllowPictures->setEnabled(on);
        mAskedBar->hide();
        save();
    });
    connect(mAgents, &Agents::changed, this, &Workspace::updateAgents);
    connect(mAgents, &Agents::asked, this, [this](const QString &name) {
        mAskedName = name;
        mTimesAsked++;
        mAsked->setText(tr("%1 wants to see what is open here and to show you places.").arg(name));
        mAskedBar->show();
        emit attention(false);
    });
    connect(mViewer, &Viewer::askClicked, this, &Workspace::ask);
    connect(mViewer, &Viewer::opened, this, &Workspace::hideDescription);
    connect(mLists, &QButtonGroup::idClicked, this, [this](int id) { showList(List(id)); });
    connect(mFiles, &FilesPanel::opened, this, [this](const Location &location, bool keep) {
        userMoved();
        mViewer->open(location, keep ? Viewer::Keep : Viewer::Preview);
    });
    connect(mFiles, &FilesPanel::changed, this, &Workspace::saveSoon);
    connect(mFiles, &FilesPanel::menuWanted, this, [this](Repo *repo, const QString &path, bool isFolder, const QPoint &pos) {
        if (path.isEmpty()) {
            showRepoMenu(repo, pos);
        } else if (isFolder) {
            showFolderMenu(repo, path, pos);
        } else {
            showFileMenu(repo, path, pos);
        }
    });
    connect(mReview, &ReviewPanel::opened, this, [this](const Location &location) {
        userMoved();
        mViewer->open(location);
    });
    connect(mReview, &ReviewPanel::filled, this, &Workspace::selectCurrent);
    connect(mReview, &ReviewPanel::descriptionWanted, this, &Workspace::showDescription);
    connect(mReview, &ReviewPanel::repoChanged, this, [this]() {
        if (mRight->currentWidget() != mViewer) {
            showDescription();
        }
        saveSoon();
    });
    connect(mViewer, &Viewer::pageWanted, this, &Tab::pageWanted);

    connect(mViewer, &Viewer::commentsChanged, this, [this]() {
        mCommentPanel->setComments(mViewer->comments());
        saveSoon();
    });
    connect(mCommentPanel, &CommentPanel::sendWanted, this, &Workspace::ask);
    connect(mCommentPanel, &CommentPanel::cleared, this, [this]() { mViewer->setComments({}); });
    connect(mCommentPanel, &CommentPanel::removed, this, [this](int index) {
        QList<Comment> comments = mViewer->comments();
        comments.removeAt(index);
        mViewer->setComments(comments);
    });
    connect(mCommentPanel, &CommentPanel::editWanted, mViewer, &Viewer::editComment);
    connect(mCommentPanel, &CommentPanel::opened, this, [this](int index) {
        userMoved();
        mViewer->open(mViewer->comments()[index].location);
    });
}

void Workspace::makeCommands()
{
    Commands &menu = mCommands;
    menu.startGroup(tr("Find"));
    menu.add(u"search"_s, tr("Search Everywhere…"),
             tr("Finds files, text and commits in all repositories of this tab. Letters can be left out."),
             Qt::CTRL | Qt::Key_P, [this]() { search(); });
    menu.add(u"find"_s, tr("Find in Text"), tr("Finds text in the file or the changes that are shown now"),
             QKeySequence::Find, [this]() { mViewer->startFind(); });

    menu.startGroup(tr("Go To"));
    menu.addRow(u"history"_s, tr("Where You Were"),
                tr("Back to the files and places that you looked at before, and forward again, as in a web browser"), tr("Alt"),
                menu.make(tr("Back"), Qt::ALT | Qt::Key_Left, [this]() { mViewer->goBack(); }), nullptr,
                menu.make(tr("Forward"), Qt::ALT | Qt::Key_Right, [this]() { mViewer->goForward(); }));
    menu.addRow(u"file"_s, tr("Changed File"),
                tr("Opens the file above or below in the list of changes, and goes on in the next repository after the last one"), tr("Ctrl"),
                menu.make(tr("Previous Changed File"), Qt::CTRL | Qt::Key_Up, [this]() { changeFile(-1); }), nullptr,
                menu.make(tr("Next Changed File"), Qt::CTRL | Qt::Key_Down, [this]() { changeFile(1); }));
    menu.addRow(u"page"_s, tr("Open File"),
                tr("Goes through the files that are open, which have their tabs above the text"), tr("Ctrl+Tab"),
                menu.make(tr("Previous File Tab"), Qt::CTRL | Qt::SHIFT | Qt::Key_Tab, [this]() { mViewer->changeTab(-1); }), nullptr,
                menu.make(tr("Next File Tab"), Qt::CTRL | Qt::Key_Tab, [this]() { mViewer->changeTab(1); }));
    menu.addRow(u"place"_s, tr("Place in the List"),
                tr("An agent can show you several places in the code, and Step Through in the search keeps what it found. "
                   "They are then in a list at the left. This goes to the one above or below in it."), tr("Alt"),
                menu.make(tr("Previous Place"), Qt::ALT | Qt::Key_Up, [this]() { mPlaces->changePlace(-1); }), nullptr,
                menu.make(tr("Next Place"), Qt::ALT | Qt::Key_Down, [this]() { mPlaces->changePlace(1); }));
    menu.add(u"leave"_s, tr("Back from the List"),
             tr("Closes the list of places from an agent or a search, and goes back to where you were before it came"),
             QKeySequence(), [this]() { mPlaces->leave(); });

    menu.startGroup(tr("This File"));
    menu.add(u"page"_s, tr("Changes or Whole File"),
             tr("Switches between only the lines around what changed, and all of the file with the changes pointed out"),
             QKeySequence(), [this]() { mViewer->toggleWholeFile(); });
    QAction *sides = menu.add(u"sides-joined"_s, tr("Side by Side"),
                              tr("The text as it was before at the left and as it is now at the right, instead of both in one text"),
                              QKeySequence(), [this]() { mViewer->toggleSides(); });
    sides->setCheckable(true);
    const auto updateSides = [this, sides]() { sides->setChecked(mViewer->sides() != Sides::One); };
    connect(mViewer, &Viewer::sidesChanged, sides, updateSides);
    updateSides();
    menu.add(u"comment"_s, tr("Comment on Selected Lines"),
             tr("Select lines first. Your comments are listed at the left, until you send them to an agent or remove them."),
             QKeySequence(), [this]() { mViewer->startComment(); });
    menu.add(u"pin"_s, tr("Keep Open"),
             tr("The next file that you click on opens in the same tab, instead of the one that is there. "
                "This keeps the one that is shown now in a tab of its own."),
             QKeySequence(), [this]() { mViewer->open(mViewer->current(), Viewer::Keep); });
    menu.add(u"close"_s, tr("Close"), tr("Closes the tab of the file that is shown. Back opens it again."),
             QKeySequence(), [this]() { mViewer->closeTab(); });

    menu.startGroup(tr("This Tab"));
    menu.add(u"agent"_s, tr("Ask an Agent…"),
             tr("Write what you want and send it to a chat or another agent, with the lines you selected, your comments or what is open"),
             Qt::CTRL | Qt::Key_Return, [this]() { ask(); });
    menu.add(u"tabs"_s, tr("All Files"),
             tr("Lists everything in the repositories at the left, not only what changed. Choose it again to go back to the changes."),
             QKeySequence(), [this]() { showList(mList == Files ? Changes : Files); });
    menu.add(u"commits"_s, tr("Review Commits"),
             tr("Lists the commits of a branch at the left, to go through what each one changed and to write a description "
                "for the pull request. Choose it again to go back to the changes."),
             QKeySequence(), [this]() { showList(mList == Review ? Changes : Review); });
    menu.add(u"log"_s, tr("Log"),
             tr("Lists all commits of a repository at the left, of any branch or of one file. Choose it again to go back to the changes."),
             QKeySequence(), [this]() { showList(mList == History ? Changes : History); });
#ifdef HAS_TERMINAL
    menu.add(u"terminal"_s, tr("Terminal"), tr("Opens or closes the terminals of this tab. They go on while they are closed."),
             Qt::Key_F12, [this]() { mTerminals ? mTerminals->toggle() : emit terminalWanted(QString()); });
    menu.add(u"comment"_s, tr("Chat with an Agent"),
             tr("Opens or closes the chat with Claude, where you see what it does and answer its questions"),
             QKeySequence(), [this]() { toggleChat(); });
#endif
    QAction *follow = menu.add(u"eye"_s, tr("Follow Changes"),
                               tr("Goes to each file when something changes in it, such as while an agent works. "
                                  "It turns off when you select or scroll something."),
                               QKeySequence(), [this]() { mFollow->toggle(); });
    follow->setCheckable(true);
    follow->setChecked(mFollow->isChecked());
    connect(mFollow, &QPushButton::toggled, follow, &QAction::setChecked);
    if (isLocal()) {
        menu.add(u"list"_s, tr("Save as Repository Set…"),
                 tr("Writes a Markdown file with a list of the repositories in this tab. Opening it brings them up together, "
                    "and you can write in it what they are for, which agents read too."),
                 QKeySequence(), [this]() { saveSet(); });
    }
    if (isLocal() && mSettings.contains("set"_L1)) {
        menu.add(u"edit"_s, tr("Edit %1").arg(QFileInfo(mSettings.value("set"_L1).toString()).fileName()),
                 tr("The file with the list of repositories that this tab was opened from"), QKeySequence(), [this]() {
            emit pageWanted(mSetFile);
        });
    }
    if (isLocal()) {
        menu.add(u"copy"_s, tr("Save a Copy…"),
                 tr("Writes this tab to a file: its repositories, open files, comments and where you were. Open that file later "
                    "with New Tab to go on from there. The tab itself is always saved, also without this."),
                 QKeySequence(), [this]() { saveCopy(); });
    }
}

void Workspace::showPlaces(const QString &title, const QList<Location> &places)
{
    mPlaces->setPlaces(title, places, {mViewer->current(), mFollow->isChecked()});
    emit placesShown();
    emit attention(true);
}

void Workspace::clearPlaces()
{
    mPlaces->clear();
}

void Workspace::ask()
{
    if (mRight->currentWidget() != mViewer) {
        mDescription->ask(this);
        return;
    }
    auto *dialog = new AskDialog(mAgents, mTerminals, mChats, mViewer, mPlaces->places(), mWish, this);
    connect(dialog, &AskDialog::wishChanged, this, [this](const QString &wish) {
        mWish = wish;
        saveSoon();
    });
    dialog->show();
}

void Workspace::writeCommand([[maybe_unused]] const QString &command, [[maybe_unused]] const QString &folder, [[maybe_unused]] const QString &from,
                             const std::function<void(const QString &error)> &done)
{
#ifdef HAS_TERMINAL
    mTerminals->writeCommand(command, folder, from, done);
#else
    done(u"There are no terminals on this system"_s);
#endif
}

void Workspace::toggleChat()
{
#ifdef HAS_TERMINAL
    if (!mChats) {
        return;
    } else if (mChats->isEmpty() && !mModel.repos().isEmpty()) {
        const QString path = shownRepo()->path();
        mChats->start(u"claude"_s, path, path);
    } else if (sender() == mChats->button()) {
        mChats->setOpen(!mChats->isOpen());
    } else {
        mChats->toggle();
    }
#endif
}

void Workspace::cancelCommand()
{
#ifdef HAS_TERMINAL
    if (mTerminals) {
        mTerminals->cancelCommand();
    }
#endif
}

void Workspace::startTask([[maybe_unused]] const QString &name, [[maybe_unused]] const QString &repo, [[maybe_unused]] const QString &folder)
{
#ifdef HAS_TERMINAL
    if (mTerminals) {
        mTerminals->startTask(name, repo, folder);
    } else {
        if (!tools::agent(name).id.isEmpty()) {
            mAllowAgents->setChecked(true);
        }
        emit terminalWanted(repo, name, folder);
    }
#endif
}

bool Workspace::hasAgents() const
{
#ifdef HAS_TERMINAL
    const auto programs = mTerminals ? mTerminals->programs() : QList<TerminalPanel::Program>();
    if (!mChats->isEmpty() || std::any_of(programs.cbegin(), programs.cend(), [](const TerminalPanel::Program &program) { return program.isAgent; })) {
        return true;
    }
#endif
    return !mAgents->waiting().isEmpty();
}

void Workspace::showList(List list)
{
    mLists->button(list)->setChecked(true);
    if (list == mList) {
        return;
    }
    const List before = mList;
    mList = list;
    const QList<QWidget *> widgets{mTree, mFiles, mReview, mLog};
    const QWidget *focus = QApplication::focusWidget();
    const bool wasInList = focus && (focus == widgets[before] || widgets[before]->isAncestorOf(focus));
    widgets[before]->hide();
    widgets[list]->show();
    mFollow->setVisible(list == Changes);
    setFocusProxy(widgets[list]);
    if (wasInList) {
        setFocus();
    }
    if (list != Changes) {
        userMoved();
    }
    if (list == Review) {
        Repo *shown = mViewer->current().repo;
        if (!mReview->repo() && shown) {
            mReview->setRepo(shown);
        }
        mReview->updateRepos();
        if (mReview->repo()) {
            mReview->repoUpdated(mReview->repo());
        }
    } else {
        mDescriptionWanted = false;
        hideDescription();
    }
    if (list == History) {
        if (!mLog->repo() && mViewer->current().repo) {
            mLog->setRepo(mViewer->current().repo);
        }
        mLog->updateRepos();
    }
    selectCurrent();
    saveSoon();
}

// It is a file beside the state of the tabs, so that agents can write it and nothing gets into the repository
static QString descriptionFile(const Repo *repo)
{
    static const QRegularExpression notInNames(u"[^\\w.-]+"_s);
    // Readable, and with a part that differs when only the folder does
    const QByteArray id = QCryptographicHash::hash((repo->path() + u'\n' + repo->state().branch).toUtf8(), QCryptographicHash::Sha1);
    const QString name = (repo->name() + u'-' + repo->state().branch).replace(notInNames, u"-"_s).left(100) + u'-'
                         + QString::fromLatin1(id.toHex().left(6));
    return configFolder() + u"/descriptions/"_s + name + u".md"_s;
}

QString Workspace::makeDescription(const Repo *repo)
{
    const QString path = descriptionFile(repo);
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.exists() && file.open(QIODevice::WriteOnly)) {
        file.close();
    }
    return path;
}

void Workspace::showDescription()
{
    const Repo *repo = mReview->repo();
    if (!repo || !repo->hasState()) {
        return;
    } else if (!isLocal()) {
        emit descriptionWanted(repo->path());
        return;
    }
    const QString file = descriptionFile(repo);
    if (!mDescription || mDescription->path() != file) {
        makeDescription(repo);
        if (mDescription) {
            mDescription->saveAll();
            delete mDescription;
        }
        const QString state = file.chopped(2) + u"vesc_desk"_s;
        QSettings saved(state, QSettings::IniFormat);
        if (!saved.contains("page"_L1)) {
            saved.setValue("page"_L1, file);
            saved.setValue("mode"_L1, int(PageTab::Both));
        }
        saved.sync();
        mDescription = new PageTab(state);
        mDescription->setDescription(repo->path(), repo->state().branch);
        connect(mDescription, &PageTab::askWanted, this, &Workspace::ask);
        connect(mDescription, &PageTab::closeWanted, this, &Workspace::hideDescription);
        connect(mDescription, &PageTab::linkWanted, this, &Tab::pageWanted);
        mRight->addWidget(mDescription);
    }
    userMoved();
    mRight->setCurrentWidget(mDescription);
    // Both have commands with the same keys
    for (QAction *action : mCommands.actions()) {
        for (const QAction *other : mDescription->commands().actions()) {
            if (!action->shortcut().isEmpty() && action->shortcut() == other->shortcut()) {
                action->setEnabled(false);
            }
        }
    }
    mReview->setDescriptionCurrent();
    saveSoon();
}

void Workspace::hideDescription()
{
    if (mRight->currentWidget() == mViewer) {
        return;
    }
    mDescription->saveAll();
    mRight->setCurrentWidget(mViewer);
    for (QAction *action : mCommands.actions()) {
        action->setEnabled(true);
    }
    selectCurrent();
    saveSoon();
}

void Workspace::zoomChanged()
{
    mViewer->zoomChanged();
    if (mDescription) {
        mDescription->zoomChanged();
    }
#ifdef HAS_TERMINAL
    if (mChats) {
        mChats->showAgain();
    }
#endif
}

void Workspace::keepTerminals()
{
#ifdef HAS_TERMINAL
    mTerminals->keep(file());
#endif
}

bool Workspace::mayRestart()
{
#ifdef HAS_TERMINAL
    return mChats->mayRestart();
#else
    return true;
#endif
}

QString Workspace::endQuestion() const
{
#ifdef HAS_TERMINAL
    return mTerminals->endQuestion(tr("They end too. Go on?"), mChats->working());
#else
    return QString();
#endif
}

bool Workspace::mayEnd()
{
    const QString question = endQuestion();
    return question.isEmpty() || confirm(this, tr("Terminal"), question);
}

void Workspace::showFile(const QString &path, int line)
{
    for (Repo *repo : mModel.repos()) {
        if (repo->contains(path)) {
            Location location{repo, path.mid(repo->path().size() + 1), true};
            location.firstLine = location.lastLine = line;
            userMoved();
            mViewer->open(location);
            return;
        }
    }
    if (isMarkdown(path) || !isLocal()) {
        emit pageWanted(path);
    } else {
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}

void Workspace::updateAgents()
{
    mAllowAgents->setChecked(mAgents->allowed());
    QStringList names;
    for (const Agents::Waiting &waiting : mAgents->waiting()) {
        if (!waiting.isInTerminal) {
            names.append(waiting.name);
        }
    }
    QStringList lines;
    if (!names.isEmpty()) {
        lines.append(names.size() == 1 ? tr("● %1 waits for your request").arg(names[0])
                                       : tr("● Waiting for your request: %1").arg(names.join(", "_L1)));
    }
    if (!mAgents->lastAction().isEmpty()) {
        lines.append(mAgents->lastAction());
    }
    mAgentStatus->setText(lines.join(u'\n'));
    mAgentStatus->setVisible(mAgents->allowed() && !lines.isEmpty());
}

void Workspace::search()
{
    // What is selected, or what was searched before
    const QString selected = mViewer->selectedView()->selectedText().trimmed();
    if (!selected.isEmpty() && selected.size() < 100 && !selected.contains(QChar::ParagraphSeparator)) {
        mSearchText = selected;
    }
    auto *dialog = new SearchDialog(mModel.repos(), mViewer->current().repo, mSearchText, this);
    connect(dialog, &SearchDialog::textChanged, this, [this](const QString &text) {
        mSearchText = text;
        saveSoon();
    });
    connect(dialog, &SearchDialog::chosen, this, [this](const Location &location, bool keep) {
        userMoved();
        mViewer->open(location, keep ? Viewer::Keep : Viewer::Preview);
    });
    connect(dialog, &SearchDialog::listed, this, [this](const QString &text, const QList<Location> &locations) {
        showPlaces(locations.size() == 1 ? tr("“%1”: 1 place").arg(text) : tr("“%1”: %2 places").arg(text).arg(locations.size()),
                   locations);
    });
    dialog->open();
}

void Workspace::changeFile(int step)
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

void Workspace::load()
{
    mSplitter->restore(mSettings.value("splitter"_L1).toByteArray());
    loadAgents();
    loadChoices();
    loadRepos();
}

void Workspace::loadAgents()
{
    mAllowPictures->setChecked(mSettings.value("pictures"_L1, false).toBool());
    mAllowAgents->setChecked(mSettings.value("agents"_L1, false).toBool());
}

void Workspace::loadChoices()
{
    mFollow->setChecked(mSettings.value("follow"_L1, true).toBool());
    // New tabs start with what was chosen last
    const QSettings last = settings();
    auto choice = [&](QLatin1StringView name, const QVariant &normal) { return mSettings.value(name, last.value(name, normal)); };
    mModel.setOrder({choice("sortByName"_L1, false).toBool(), qMax(0, choice("olderHours"_L1, ListOrder().olderHours).toInt())});
    mUntracked = choice("untracked"_L1, true).toBool();
    mIgnored = choice("ignored"_L1, false).toBool();
    mFiles->setIgnored(mIgnored);
    const int sides = qBound(0, choice("sides"_L1, 0).toInt(), int(Sides::Aligned));
    mViewer->setSides(Sides(sides), false);
    mViewer->setSides(Sides(qBound(0, choice("markdownSides"_L1, sides).toInt(), int(Sides::Page))), true);
}

void Workspace::loadList()
{
    mLog->load(mSettings);
    if (mSettings.value("reviewing"_L1).toBool()) {
        const QString path = mSettings.value("reviewed"_L1).toString();
        for (Repo *repo : mModel.repos()) {
            if (repo->path() == path) {
                mReview->setRepo(repo);
            }
        }
        showList(Review);
    } else if (mSettings.value("log/shown"_L1).toBool()) {
        showList(History);
    } else {
        showList(mSettings.value("files"_L1).toBool() ? Files : Changes);
    }
}

// Also when some of them are there already
void Workspace::loadRepos()
{
    const int count = mSettings.beginReadArray("repositories"_L1);
    QStringList paths;
    for (int i = 0; i < count; i++) {
        mSettings.setArrayIndex(i);
        const Compare compare{mSettings.value("wholeBranch"_L1, true).toBool(), mSettings.value("base"_L1).toString(),
                              mSettings.value("direct"_L1, false).toBool(), mUntracked, mSettings.value("folder"_L1).toString()};
        const bool expanded = mSettings.value("expanded"_L1, true).toBool();
        paths.append(mSettings.value("path"_L1).toString());
        Repo *repo = addRepo(paths.last(), compare, expanded);
        repo->setCompare(compare);
        repo->setColorIndex(mSettings.value("color"_L1, i).toInt());
        mModel.setOlderShown(repo, mSettings.value("olderShown"_L1, false).toBool());
        const int now = int(mModel.repos().indexOf(repo));
        if (now != i && i < mModel.repos().size()) {
            mModel.moveRepo(now, i);
        }
        mTree->setExpanded(mModel.find(repo), expanded);
    }
    mSettings.endArray();
    const QList<Repo *> repos = mModel.repos();
    for (Repo *repo : repos) {
        if (!paths.contains(repo->path())) {
            removeRepo(repo);
        }
    }
}

// ---- The same tab in a window on another computer ----

// Not how large the parts are, nothing about terminals, and not the sessions of the agents, which only go on where they are
bool Workspace::isShared(const QString &key)
{
    static const QSet<QString> groups{u"agents"_s, u"before"_s, u"chats"_s, u"comments"_s, u"currentTab"_s, u"drafts"_s, u"files"_s, u"find"_s, u"findOpen"_s, u"folders"_s, u"follow"_s,
        u"followBefore"_s, u"history"_s, u"historyIndex"_s, u"ignored"_s, u"log"_s, u"markdownSides"_s, u"olderHours"_s, u"pictures"_s, u"place"_s, u"places"_s, u"placesTitle"_s, u"placesUsed"_s,
        u"repositories"_s, u"reviewed"_s, u"reviewing"_s, u"search"_s, u"sides"_s, u"sortByName"_s, u"tabs"_s, u"untracked"_s, u"wish"_s};
    return groups.contains(key.section(u'/', 0, 0)) && !(key.startsWith("chats/"_L1) && key.endsWith("/session"_L1));
}

QVariantMap Workspace::shared()
{
    if (!mLoading) {
        const QScopedValueRollback sharing(mSharing, true);
        save();
        saveSession();
    }
    QVariantMap state;
    const QStringList keys = mSettings.allKeys();
    for (const QString &key : keys) {
        if (isShared(key)) {
            // As in the file, where all of them are text, so that they can be compared
            const QVariant value = mSettings.value(key);
            const QStringList list = value.toStringList();
            const bool isList = value.typeId() == QMetaType::QStringList && list.size() != 1;
            if (!isList || !list.isEmpty()) {
                state.insert(key, isList ? QVariant(list) : QVariant(value.typeId() == QMetaType::QStringList ? list[0] : value.toString()));
            }
        }
    }
    return state;
}

void Workspace::setShared(const QVariantMap &state)
{
    if (mLoading) {
        return;
    }
    const QVariantMap before = shared();
    QSet<QString> changed;
    for (const auto &[one, other] : {std::pair(&before, &state), std::pair(&state, &before)}) {
        for (auto it = one->cbegin(); it != one->cend(); ++it) {
            if (isShared(it.key()) && other->value(it.key()) != it.value()) {
                changed.insert(it.key().section(u'/', 0, 0));
            }
        }
    }
    if (changed.isEmpty()) {
        return;
    }
    for (const QString &group : std::as_const(changed)) {
        mSettings.remove(group);
    }
    for (auto it = state.cbegin(); it != state.cend(); ++it) {
        if (changed.contains(it.key().section(u'/', 0, 0))) {
            mSettings.setValue(it.key(), it.value());
        }
    }

    const QList<Repo *> repos = mModel.repos();
    const auto isWanted = [&](const QStringList &groups) { return std::any_of(groups.cbegin(), groups.cend(), [&](const QString &one) { return changed.contains(one); }); };
    {
        const QScopedValueRollback loading(mLoading, true);
        if (isWanted({u"ignored"_s})) {
            mIgnored = mSettings.value("ignored"_L1, mIgnored).toBool();
            mFiles->setIgnored(mIgnored);
        }
        if (isWanted({u"repositories"_s, u"untracked"_s})) {
            mUntracked = mSettings.value("untracked"_L1, mUntracked).toBool();
            mUpdatingTree = true;
            loadRepos();
            mUpdatingTree = false;
        }
        if (isWanted({u"agents"_s, u"pictures"_s})) {
            loadAgents();
        }
#ifdef HAS_TERMINAL
        if (isWanted({u"chats"_s, u"drafts"_s})) {
            mChats->take(mSettings);
            mChats->save(mSettings); // The sessions are only known here
        }
#endif
        if (isWanted({u"tabs"_s, u"currentTab"_s})) {
            hideDescription();
        }
        loadSession(isWanted);
        if (isWanted({u"reviewing"_s, u"files"_s, u"reviewed"_s, u"log"_s})) {
            loadList();
        }
        mUpdatingTree = true;
        loadChoices(); // Last, as the others turn off following
        mUpdatingTree = false;
        updateFolders();
        selectCurrent();
    }
#ifdef HAS_TERMINAL
    for (Repo *repo : mModel.repos()) {
        if (mTerminals && !repos.contains(repo)) {
            mTerminals->addRepo(repo);
        }
    }
#endif
    emit titleChanged();
}

QVariantMap Workspace::alwaysTold(const QVariantMap &state) const
{
    QStringList paths;
    for (auto it = state.lowerBound(u"repositories/"_s); it != state.cend() && it.key().startsWith("repositories/"_L1); ++it) {
        if (it.key().endsWith("/path"_L1)) {
            paths.append(it.value().toString());
        }
    }
    paths.sort();
    return {{u"repositories"_s, paths}};
}

Agents::State Workspace::agentsState() const
{
    return {mAgents->waiting(), mAgents->lastAction(), mAgents->connectText(), mAskedBar->isHidden() ? QString() : mAskedName, mTimesAsked};
}

void Workspace::takeAgents(const Agents::State &state)
{
    mAgents->take(state);
    if (state.asked.isEmpty()) {
        mAskedBar->hide();
    } else if (state.timesAsked != mTimesAsked) {
        emit mAgents->asked(state.asked);
    }
    mTimesAsked = state.timesAsked;
}

// What is open in the window. The repositories are in the list already.
void Workspace::loadSession(const std::function<bool(const QStringList &groups)> &isWanted)
{
    auto readList = [this](const QString &name, int &index, auto add) {
        const int count = mSettings.beginReadArray(name);
        const int wanted = index;
        int used = 0;
        for (int i = 0; i < count; i++) {
            mSettings.setArrayIndex(i);
            const Location location = readLocation(mSettings, mModel.repos());
            if (location.repo) {
                add(location);
                used++;
            }
            if (i == wanted) {
                index = used - 1;
            }
        }
        mSettings.endArray();
    };
    Viewer::Session session;
    session.current = mSettings.value("currentTab"_L1, 0).toInt();
    readList(u"tabs"_s, session.current, [&](const Location &location) {
        session.tabs.append({location, mSettings.value("kept"_L1, true).toBool()});
    });
    session.historyIndex = mSettings.value("historyIndex"_L1, -1).toInt();
    readList(u"history"_s, session.historyIndex, [&](const Location &location) { session.history.append(location); });
    session.findText = mSettings.value("find"_L1).toString();
    session.findOpen = mSettings.value("findOpen"_L1).toBool();

    if (isWanted({u"places"_s, u"place"_s, u"placesTitle"_s, u"before"_s})) {
        mPlaces->load(mSettings, mModel.repos());
    }
    if (isWanted({u"folders"_s})) {
        mFiles->load(mSettings);
    }
    QList<Comment> comments;
    int none = -1;
    readList(u"comments"_s, none, [&](const Location &location) {
        comments.append({location, mSettings.value("code"_L1).toString(), mSettings.value("text"_L1).toString(),
                         mSettings.value("sent"_L1).toBool()});
    });
    mWish = mSettings.value("wish"_L1).toString();
    mSearchText = mSettings.value("search"_L1).toString();
    if (isWanted({u"tabs"_s, u"currentTab"_s, u"history"_s, u"historyIndex"_s, u"find"_s, u"findOpen"_s}) && !(session.tabs.isEmpty() && mViewer->openTabs().isEmpty())) {
        mViewer->takeOver(session);
    }
    if (isWanted({u"comments"_s}) && !(comments.isEmpty() && mViewer->comments().isEmpty())) {
        mViewer->setComments(comments);
    }
}

// Now and then while something changes, and when the window is closed
void Workspace::saveSession()
{
    mSaveTimer.stop();
    const Viewer::Session session = mViewer->session();
    auto writeList = [this](const QString &name, const QList<Location> &list, qsizetype first = 0) {
        mSettings.remove(name);
        mSettings.beginWriteArray(name, int(list.size() - first));
        for (qsizetype i = first; i < list.size(); i++) {
            mSettings.setArrayIndex(int(i - first));
            writeLocation(mSettings, list[i]);
        }
        mSettings.endArray();
    };
    mSettings.setValue("splitter"_L1, mSplitter->saveState());
#ifdef HAS_TERMINAL
    if (mTerminals) {
        mTerminals->save(mSettings);
    }
    mChats->save(mSettings);
#endif

    mSettings.remove("tabs"_L1);
    mSettings.beginWriteArray("tabs"_L1, int(session.tabs.size()));
    for (int i = 0; i < session.tabs.size(); i++) {
        mSettings.setArrayIndex(i);
        writeLocation(mSettings, session.tabs[i].location);
        mSettings.setValue("kept"_L1, session.tabs[i].kept);
    }
    mSettings.endArray();
    mSettings.setValue("currentTab"_L1, session.current);

    const qsizetype first = std::clamp<qsizetype>(session.historyIndex - maxSavedHistory / 2, 0,
                                                  std::max<qsizetype>(0, session.history.size() - maxSavedHistory));
    writeList(u"history"_s, session.history, first);
    mSettings.setValue("historyIndex"_L1, session.historyIndex - first);
    mSettings.setValue("find"_L1, session.findText);
    mSettings.setValue("findOpen"_L1, session.findOpen);

    mPlaces->save(mSettings);
    mSettings.remove("comments"_L1);
    mSettings.beginWriteArray("comments"_L1, int(mViewer->comments().size()));
    for (int i = 0; i < mViewer->comments().size(); i++) {
        const Comment &comment = mViewer->comments()[i];
        mSettings.setArrayIndex(i);
        writeLocation(mSettings, comment.location);
        mSettings.setValue("code"_L1, comment.code);
        mSettings.setValue("text"_L1, comment.text);
        mSettings.setValue("sent"_L1, comment.sent);
    }
    mSettings.endArray();
    mSettings.setValue("wish"_L1, mWish);
    mSettings.setValue("reviewing"_L1, mList == Review);
    mSettings.setValue("files"_L1, mList == Files);
    mSettings.setValue("sides"_L1, int(mViewer->sidesOf(false)));
    mSettings.setValue("markdownSides"_L1, int(mViewer->sidesOf(true)));
    mFiles->save(mSettings);
    mLog->save(mSettings);
    mSettings.setValue("log/shown"_L1, mList == History);
    mSettings.setValue("reviewed"_L1, mReview->repo() ? mReview->repo()->path() : QString());
    mSettings.setValue("describing"_L1, mRight->currentWidget() != mViewer || mDescriptionWanted);
    mSettings.setValue("search"_L1, mSearchText);
    mSettings.sync();
}

void Workspace::saveSoon()
{
    if (mLoading) {
        return;
    } else if (!mSharing) {
        emit stateChanged();
    }
    if (!mSaveTimer.isActive()) {
        mSinceChange.start();
    }
    if (!mSaveTimer.isActive() || mSinceChange.elapsed() < longestSaveMs) {
        mSaveTimer.start(); // From the start again, so not each second while the user scrolls
    }
}

void Workspace::save()
{
    if (mLoading) {
        return;
    }
    mSettings.setValue("follow"_L1, mFollow->isChecked());
    mSettings.setValue("agents"_L1, mAllowAgents->isChecked());
    mSettings.setValue("pictures"_L1, mAllowPictures->isChecked());
    mSettings.setValue("sortByName"_L1, mModel.order().byName);
    mSettings.setValue("olderHours"_L1, mModel.order().olderHours);
    mSettings.setValue("untracked"_L1, mUntracked);
    mSettings.setValue("ignored"_L1, mIgnored);
    mSettings.remove("repositories"_L1);
    mSettings.beginWriteArray("repositories"_L1, int(mModel.repos().size()));
    for (int i = 0; i < mModel.repos().size(); i++) {
        const Repo *repo = mModel.repos()[i];
        mSettings.setArrayIndex(i);
        mSettings.setValue("path"_L1, repo->path());
        mSettings.setValue("wholeBranch"_L1, repo->compare().wholeBranch);
        mSettings.setValue("base"_L1, repo->compare().base);
        mSettings.setValue("direct"_L1, repo->compare().direct);
        mSettings.setValue("folder"_L1, repo->compare().folder);
        mSettings.setValue("olderShown"_L1, mModel.isOlderShown(mModel.repos()[i]));
        mSettings.setValue("expanded"_L1, mTree->isExpanded(mModel.index(i, 0)));
        mSettings.setValue("color"_L1, repo->colorIndex());
    }
    mSettings.endArray();
    saveSoon();
}

void Workspace::saveAll()
{
    if (mDescription) {
        mDescription->saveAll();
    }
    save();
    saveSession();
}

void Workspace::closeEvent(QCloseEvent *event)
{
    saveAll();
    Tab::closeEvent(event);
}

void Workspace::setPaused(bool paused)
{
    for (Repo *repo : mModel.repos()) {
        repo->setPaused(paused);
    }
    if (paused) {
        mAgeTimer.stop();
    } else {
        mAgeTimer.start();
    }
}

void Workspace::refresh()
{
    for (Repo *repo : mModel.repos()) {
        repo->refresh();
    }
}

void Workspace::updateSymbols()
{
    mListBar->updateSymbols();
    mView->setIcon(symbolIcon(u"sliders"_s));
    mFollow->setIcon(symbolIcon(u"eye"_s));
    mAllowAgents->setIcon(symbolIcon(u"agent"_s));
    mAllowPictures->setIcon(symbolIcon(u"camera"_s));
}

void Workspace::colorsChanged()
{
    mTree->viewport()->update();
    mViewer->colorsChanged();
#ifdef HAS_TERMINAL
    if (mTerminals) {
        mTerminals->colorsChanged();
    }
    mChats->showAgain();
#endif
    updateSymbols();
    updateFolders();
    if (mDescription) {
        mDescription->colorsChanged();
    }
}

QString Workspace::title() const
{
    const QString name = mSettings.value("name"_L1).toString();
    return name.isEmpty() ? usualTitle() : name;
}

void Workspace::rename(const QString &name)
{
    if (name.isEmpty() || name == usualTitle()) {
        mSettings.remove("name"_L1);
    } else {
        mSettings.setValue("name"_L1, name);
    }
    emit titleChanged();
}

QString Workspace::usualTitle() const
{
    const QString title = mSetFile.isEmpty() ? mSettings.value("title"_L1).toString() : mSetTitle;
    return !title.isEmpty() ? title : mModel.repos().isEmpty() ? tr("Empty") : mModel.repos()[0]->name();
}

QString Workspace::place() const
{
    return !mSetFile.isEmpty() ? mSetFile : mModel.repos().isEmpty() ? file() : mModel.repos()[0]->path();
}

void Workspace::saveCopy()
{
    QString file = QFileDialog::getSaveFileName(this, tr("Save a Copy of This Tab"), settings().value("lastFolder"_L1).toString(),
                                                tr("%1 tabs (*.vesc_desk)").arg(QStringLiteral(APP_NAME)));
    if (file.isEmpty()) {
        return;
    }
    file += file.endsWith(".vesc_desk"_L1) ? QString() : u".vesc_desk"_s;
    saveAll();
    if (QFileInfo(file) == QFileInfo(mSettings.fileName())) {
        return; // It is where it was saved just now
    }
    QFile::remove(file); // The dialog asked about it
    QFile copy(mSettings.fileName());
    if (!copy.copy(file)) {
        warn(this, tr("Save a Copy of This Tab"), copy.errorString());
    }
}

void Workspace::saveSet()
{
    QString file = QFileDialog::getSaveFileName(this, tr("Save as Repository Set"), !mSetFile.isEmpty() ? mSetFile
                                                : settings().value("lastFolder"_L1).toString(), tr("Markdown (*.md)"), nullptr,
                                                QFileDialog::DontConfirmOverwrite);
    if (file.isEmpty()) {
        return;
    }
    file += file.endsWith(".md"_L1, Qt::CaseInsensitive) ? QString() : u".md"_s;
    if (QFileInfo::exists(file) && !confirm(this, tr("Save as Repository Set"),
            tr("%1 is there already. Add the repositories that are not in it? The rest of the file stays as it is.")
            .arg(QFileInfo(file).fileName()))) {
        return;
    }
    QList<RepoSet::Entry> repos;
    for (const Repo *repo : mModel.repos()) {
        repos.append({repo->path(), repo->about()});
    }
    QString error;
    if (!addToRepoSet(file, repos, &error)) {
        warn(this, tr("Save as Repository Set"), error);
    }
}

void Workspace::chooseFolder()
{
    if (isLocal()) {
        const QString folder = askForFolder(this, tr("Add Folder"));
        if (!folder.isEmpty()) {
            addFolders({folder});
        }
        return;
    }
    // Only the other computer knows its folders
    const QString near = mModel.repos().isEmpty() ? QString() : mModel.repos().last()->path().section(u'/', 0, -2);
    auto *dialog = new BrowseDialog(mSource, tr("Add Folder on the Other Computer"), near, false, this);
    connect(dialog, &BrowseDialog::chosen, this, [this](const QString &folder) { addFolders({folder}); });
    dialog->open();
}

void Workspace::readSet(bool all)
{
    mSetFile = mSettings.value("set"_L1).toString();
    if (mSetFile.isEmpty() || !isLocal()) {
        return;
    }
    mSettings.remove("openAll"_L1);
    if (!QFileInfo::exists(mSetFile)) {
        mSetTitle = QFileInfo(mSetFile).completeBaseName();
        return; // Go on with what was in it
    }
    const RepoSet set = readRepoSet(mSetFile);
    mSetTitle = set.title.isEmpty() ? QFileInfo(mSetFile).completeBaseName() : set.title;
    emit titleChanged();

    // What the user added to or removed from the list stays so. Only what is different in the file is done here.
    const QStringList before = mSettings.value("setRepositories"_L1).toStringList();
    QStringList now;
    for (const RepoSet::Entry &entry : set.repos) {
        const QString top = QFileInfo::exists(entry.path + "/.git"_L1) ? QFileInfo(entry.path).canonicalFilePath()
                                                                       : findRepository(entry.path);
        const QString path = top.isEmpty() ? entry.path : top; // The list then tells what is wrong with it
        now.append(path);
        auto is = [&](const Repo *repo) { return repo->path() == path; };
        const auto &repos = mModel.repos();
        const auto found = std::find_if(repos.cbegin(), repos.cend(), is);
        if (found != repos.cend()) {
            (*found)->setAbout(entry.about);
        } else if (all || !before.contains(path)) {
            addRepo(path)->setAbout(entry.about);
        }
    }
    const QList<Repo *> repos = mModel.repos();
    for (Repo *repo : repos) {
        if (before.contains(repo->path()) && !now.contains(repo->path())) {
            removeRepo(repo);
        }
    }
    mSettings.setValue("setRepositories"_L1, now);
}

Repo *Workspace::addRepo(const QString &path, const Compare &compare, bool expanded)
{
    for (Repo *repo : mModel.repos()) {
        if (repo->path() == path) {
            return repo;
        }
    }
    Compare wanted = compare;
    wanted.untracked = mUntracked;
    auto *repo = new Repo(path, wanted, &mStatePool, this, mSource);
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
    connect(repo, &Repo::updated, this, &Workspace::repoUpdated);
    mModel.addRepo(repo);
    if (mList == Review) {
        mReview->updateRepos();
    } else if (mList == History) {
        mLog->updateRepos();
    }
    mTree->setExpanded(mModel.find(repo), expanded);
#ifdef HAS_TERMINAL
    if (!mLoading && mTerminals) { // The terminals are saved on their own
        mTerminals->addRepo(repo);
    }
#endif
    emit titleChanged();
    save();
    return repo;
}

void Workspace::addFolders(const QStringList &folders, bool offerMore)
{
    mAddPool.start([this, folders, offerMore, source = mSource, closed = mClosed]() {
        const FoundRepos found = source->find(folders, offerMore, closed);
        // The pool is a part of the window, which waits for it before it is gone
        QMetaObject::invokeMethod(this, [this, found, offerMore]() {
            for (const QString &path : found.repos) {
                addRepo(path);
            }
            if (!offerMore) {
                return;
            }
            QList<OfferDialog::Offer> offers;
            for (const FoundRepos::Repo &one : found.worktrees + found.inside) {
                const OfferDialog::Offer offer{one.path, one.branch, one.changed};
                auto known = [&](const auto &other) { return other.path == offer.path; };
                auto shown = [&](const Repo *repo) { return repo->path() == offer.path; };
                if (!std::any_of(offers.cbegin(), offers.cend(), known)
                        && !std::any_of(mModel.repos().cbegin(), mModel.repos().cend(), shown)) {
                    offers.append(offer);
                }
            }
            if (!offers.isEmpty()) {
                auto *dialog = new OfferDialog(found.inside.isEmpty() ? tr("This repository has other worktrees. Which ones do you want to add?")
                                                                      : tr("Which repositories do you want to add?"), offers, this);
                connect(dialog, &OfferDialog::chosen, this, [this](const QStringList &paths) {
                    for (const QString &path : paths) {
                        addRepo(path);
                    }
                });
                dialog->open();
            } else if (!found.without.isEmpty() && found.inside.isEmpty()) {
                showMessage(this, QMessageBox::Information, tr("Add Folder"), tr("There is no git repository in %1.")
                            .arg(QDir::toNativeSeparators(found.without.join(", "_L1))));
            }
        }, Qt::QueuedConnection);
    });
}

void Workspace::removeRepo(Repo *repo)
{
    mViewer->repoRemoved(repo);
    const QList<Location> places = mPlaces->places();
    if (std::any_of(places.cbegin(), places.cend(), [&](const Location &place) { return place.repo == repo; })) {
        mPlaces->clear();
    }
    mUpdatingTree = true;
    mModel.removeRepo(repo);
    mUpdatingTree = false;
#ifdef HAS_TERMINAL
    if (mTerminals) {
        mTerminals->removeRepo(repo);
    }
    mChats->removeRepo(repo);
#endif
    if (mReview->repo() == repo) {
        hideDescription();
    }
    mReview->updateRepos();
    mLog->updateRepos();
    updateFolders();
    selectCurrent();
    delete repo;
    emit titleChanged();
    save();
}

void Workspace::repoUpdated(Repo *repo, const QSet<QString> &changedFiles, const QString &newest)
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

    mFiles->repoUpdated(repo);
    mLog->repoUpdated(repo);
    if (mList == Review) {
        mReview->repoUpdated(repo);
        if (repo == mReview->repo()) {
            // Not while the user writes in the one that is there
            const bool isOther = mRight->currentWidget() != mViewer && mDescription->path() != descriptionFile(repo)
                                 && !mDescription->isAncestorOf(QApplication::focusWidget());
            if (mDescriptionWanted || isOther) { // isOther is when the branch was changed
                mDescriptionWanted = false;
                showDescription();
            }
        }
    }
    mViewer->repoUpdated(repo);
    if (!mViewer->current().repo) {
        goToNewest(true);
    } else if (!newest.isEmpty() && mFollow->isChecked()) {
        followTo(repo, newest);
    }
    emit repoChanged(repo);
}

void Workspace::selectCurrent()
{
    const Location location = mViewer->current();
    selectInTree(location.repo, location.commit.isEmpty() ? location.path : QString(), false);
    mFiles->setCurrent(location);
    if (mList == Review && mRight->currentWidget() == mViewer) {
        mReview->setCurrent(location);
    }
    mLog->setCurrent(location);
}

void Workspace::selectInTree(Repo *repo, const QString &path, bool scroll)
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

void Workspace::userMoved()
{
    mFollow->setChecked(false);
}

void Workspace::setFollow(bool follow)
{
    mFollow->setChecked(follow);
}

bool Workspace::follow() const
{
    return mFollow->isChecked();
}

void Workspace::goToNewest(bool onlyWhenAllAreRead)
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

void Workspace::followTo(Repo *repo, const QString &path)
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

void Workspace::showChanges(Repo *repo, const QString &path)
{
    mViewer->open({repo, path});
}

void Workspace::setOrder(const ListOrder &order)
{
    mUpdatingTree = true;
    mModel.setOrder(order);
    mUpdatingTree = false;
    selectCurrent();
    QSettings last = settings();
    last.setValue("sortByName"_L1, order.byName);
    last.setValue("olderHours"_L1, order.olderHours);
    save();
}

void Workspace::setUntracked(bool untracked)
{
    mUntracked = untracked;
    for (Repo *repo : mModel.repos()) {
        Compare compare = repo->compare();
        compare.untracked = untracked;
        repo->setCompare(compare);
    }
    settings().setValue("untracked"_L1, untracked);
    save();
}

void Workspace::setIgnored(bool ignored)
{
    mIgnored = ignored;
    mFiles->setIgnored(ignored);
    settings().setValue("ignored"_L1, ignored);
    save();
}

void Workspace::addFolderActions(QMenu *menu, Repo *repo, const QString &path)
{
    const QString &now = repo->compare().folder;
    for (QString folder = path.section(u'/', 0, -2); !folder.isEmpty(); folder = folder.section(u'/', 0, -2)) {
        if (folder != now) {
            QAction *only = menu->addAction(tr("Only %1").arg(buttonText(folder)), this,
                                            [this, folder, guarded = QPointer<Repo>(repo)]() {
                if (guarded) {
                    mViewer->setFolder(guarded, folder);
                }
            });
            only->setToolTip(tr("The lists and all changes only have what is in this folder"));
        }
    }
    if (path.isEmpty()) {
        QMenu *folders = menu->addMenu(tr("Only One Folder"));
        folders->menuAction()->setToolTip(tr("The lists and all changes only have what is in it"));
        mViewer->addFolders(folders, repo);
    } else if (!now.isEmpty()) {
        menu->addAction(tr("The Whole Repository"), this, [this, guarded = QPointer<Repo>(repo)]() {
            if (guarded) {
                mViewer->setFolder(guarded, QString());
            }
        });
    }
}

void Workspace::updateFolders()
{
    while (QLayoutItem *item = mFolders->layout()->takeAt(0)) {
        item->widget()->hide();
        item->widget()->deleteLater(); // It can be the one that was clicked
        delete item;
    }
    for (Repo *repo : mModel.repos()) {
        const QString folder = repo->compare().folder;
        if (folder.isEmpty()) {
            continue;
        }
        auto *row = new QWidget;
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);
        auto *color = new QLabel;
        color->setPixmap(colorIcon(repo->color()).pixmap(10, 10));
        auto *text = new QLabel(tr("%1: only %2").arg(repo->name(), folder));
        text->setTextFormat(Qt::PlainText);
        text->setToolTip(plainTip(tr("The lists and all changes only have what is in\n%1")
                                  .arg(QDir::toNativeSeparators(repo->path() + u'/' + folder))));
        text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        auto *all = new QToolButton;
        all->setIcon(symbolIcon(u"close"_s));
        all->setAutoRaise(true);
        all->setFocusPolicy(Qt::TabFocus);
        all->setToolTip(tr("Show the whole repository again"));
        all->setAccessibleName(tr("The Whole Repository"));
        connect(all, &QToolButton::clicked, this, [this, guarded = QPointer<Repo>(repo)]() {
            if (guarded) {
                mViewer->setFolder(guarded, QString());
            }
        });
        layout->addWidget(color);
        layout->addWidget(text, 1);
        layout->addWidget(all);
        mFolders->layout()->addWidget(row);
    }
    mFolders->setVisible(mFolders->layout()->count() > 0);
}

void Workspace::addAges(QMenu *menu)
{
    addMenuTitle(menu, tr("Put Away as Older"), tr("Files that did not change for this long are below a line that you can open"));
    auto *ages = new QActionGroup(menu);
    for (const int hours : {1, 24, 7 * 24, 0}) {
        QAction *age = addMenuChoice(ages, hours > 0 ? tr("After %1").arg(hoursText(hours)) : tr("Never"),
                                     mModel.order().olderHours == hours);
        connect(age, &QAction::triggered, this, [this, hours]() { setOrder({mModel.order().byName, hours}); });
    }
    menu->addActions(ages->actions());
}

// The one that the settings in the window are about
Repo *Workspace::shownRepo() const
{
    Repo *repo = mList == Review && mReview->repo() ? mReview->repo() : mList == History && mLog->repo() ? mLog->repo() : mViewer->current().repo.data();
    return repo || mModel.repos().isEmpty() ? repo : mModel.repos().first();
}

void Workspace::showListMenu(Repo *repo, const QList<Branch> &branches)
{
    auto *menu = makeMenu(this, u"view"_s);
    if (repo) {
        mViewer->addBases(menu, repo, branches);
    }
    if (mList == Changes) {
        addMenuTitle(menu, tr("Order"));
        auto *orders = new QActionGroup(menu);
        for (const bool byName : {false, true}) {
            QAction *order = addMenuChoice(orders, byName ? tr("File Name") : tr("Latest Change First"), mModel.order().byName == byName);
            connect(order, &QAction::triggered, this, [this, byName]() { setOrder({byName, mModel.order().olderHours}); });
        }
        menu->addActions(orders->actions());
        addAges(menu);
    }
    if (mList == Changes || mList == Files) {
        addMenuTitle(menu, tr("Files"));
        QAction *untracked = menu->addAction(tr("Also Those That Git Does Not Track"));
        untracked->setToolTip(tr("New files that were never added to git, but not those that it ignores"));
        untracked->setCheckable(true);
        untracked->setChecked(mUntracked);
        connect(untracked, &QAction::toggled, this, &Workspace::setUntracked);
    }
    if (mList == Files) {
        QAction *ignored = menu->addAction(tr("Also Those That Git Ignores"));
        ignored->setToolTip(tr("Such as what a build makes. They are gray, and only in this list.\nOpen their folder again to see what is new in it."));
        ignored->setCheckable(true);
        ignored->setChecked(mIgnored);
        connect(ignored, &QAction::toggled, this, &Workspace::setIgnored);
    }
    popupBelow(menu, mView);
}

void Workspace::showContextMenu(const QPoint &pos)
{
    const QModelIndex index = mTree->indexAt(pos);
    const QPoint where = mTree->viewport()->mapToGlobal(pos);
    if (mModel.olderCount(index) > 0) {
        auto *menu = makeMenu(this);
        addAges(menu);
        menu->popup(where);
    } else if (const FileChange *file = mModel.file(index)) {
        showFileMenu(mModel.repo(index), file->path, where);
    } else if (Repo *repo = mModel.repo(index)) {
        showRepoMenu(repo, where);
    }
}

void Workspace::openInProgram(const Repo *repo, const QString &file)
{
    if (repo && !isLocal()) {
        emit programWanted(repo->path() + u'/' + file);
    } else if (repo) {
        ActionLog::add(u"program"_s, {{u"repository"_s, repo->path()}, {u"file"_s, file}});
        QDesktopServices::openUrl(QUrl::fromLocalFile(repo->path() + u'/' + file));
    }
}

void Workspace::showFileMenu(Repo *repo, const QString &file, const QPoint &pos)
{
    auto *menu = makeMenu(this);
    const QString path = repo->path() + u'/' + file;
    const bool exists = repo->hasFile(file);
    const Location location{repo, file, mList == Files};
    menu->addAction(tr("Open in a New Tab"), this, [this, location]() { mViewer->open(location, Viewer::Keep); });
    if (isMarkdown(path) && exists) {
        menu->addAction(tr("Open as Page"), this, [this, path]() { emit pageWanted(path); });
    }
    if (mList != Files) {
        addShowInFiles(menu, repo, file);
    }
    addLogAction(menu, repo, file, true);
    const QString program = mSource->program(file).name;
    if (isLocal() || !program.isEmpty()) {
        QAction *open = menu->addAction(program.isEmpty() ? tr("Open File") : tr("Open in %1").arg(buttonText(program)), this,
                                        [this, repo = QPointer<Repo>(repo), file]() { openInProgram(repo, file); });
        open->setToolTip(isLocal() ? tr("With the program that the system has for it") : tr("It runs on the other computer, and its windows are here"));
        open->setEnabled(exists);
    }
    addTerminalAction(menu, repo, QFileInfo(path).path(), exists);
    menu->addAction(tr("Copy Path"), this, [path]() { QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path)); });
    menu->addSeparator();
    addFolderActions(menu, repo, file);
    menu->popup(pos);
}

void Workspace::addTerminalAction([[maybe_unused]] QMenu *menu, [[maybe_unused]] const Repo *repo, [[maybe_unused]] const QString &folder, [[maybe_unused]] bool exists)
{
#ifdef HAS_TERMINAL
    QAction *action = menu->addAction(tr("Open Terminal Here"), this, [this, repo = repo->path(), folder]() {
        if (mTerminals) {
            mTerminals->openIn(repo, folder);
        } else {
            emit terminalWanted(repo, QString(), folder);
        }
    });
    action->setToolTip(tr("A new one in %1").arg(QDir::toNativeSeparators(folder)));
    action->setEnabled(exists);
#endif
}

void Workspace::addLogAction(QMenu *menu, Repo *repo, const QString &path, bool isFile)
{
    if (path.isEmpty()) {
        return;
    }
    QAction *action = menu->addAction(isFile ? tr("Log of This File") : tr("Log of This Folder"), this, [this, path, isFile, guarded = QPointer<Repo>(repo)]() {
        if (guarded) {
            mLog->showOnly(guarded, path, isFile);
            showList(History);
        }
    });
    action->setToolTip(tr("The commits that changed it"));
}

void Workspace::addShowInFiles(QMenu *menu, Repo *repo, const QString &file)
{
    QAction *action = menu->addAction(tr("Show in Files"), this, [this, location = Location{repo, file, true}]() {
        mViewer->open(location);
        showList(Files);
    });
    action->setToolTip(tr("The whole file as it is now, and what else is in its folder"));
    action->setEnabled(!isLocal() || QFileInfo::exists(repo->path() + u'/' + file));
}

void Workspace::showFolderMenu(Repo *repo, const QString &folder, const QPoint &pos)
{
    auto *menu = makeMenu(this);
    const QString path = repo->path() + u'/' + folder;
    if (isLocal()) {
        menu->addAction(tr("Open Folder"), this, [path]() { QDesktopServices::openUrl(QUrl::fromLocalFile(path)); });
    }
    addTerminalAction(menu, repo, path, true);
    menu->addAction(tr("Copy Path"), this, [path]() { QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path)); });
    addLogAction(menu, repo, folder, false);
    menu->addSeparator();
    addFolderActions(menu, repo, folder + u'/');
    menu->popup(pos);
}

void Workspace::showRepoMenu(Repo *repo, const QPoint &pos)
{
    auto *menu = makeMenu(this);
    const int row = int(mModel.repos().indexOf(repo));
    QPointer<Repo> guarded(repo);
#ifdef HAS_TERMINAL
    menu->addAction(tr("Open Terminal"), this, [this, guarded]() {
        if (guarded) {
            if (mTerminals) {
                mTerminals->openAt(guarded);
            } else {
                emit terminalWanted(guarded->path());
            }
        }
    });
    QAction *chat = menu->addAction(tr("Chat with Claude"), this, [this, guarded]() {
        if (guarded) {
            mChats->start(u"claude"_s, guarded->path(), guarded->path());
        }
    });
    chat->setToolTip(tr("In a panel where you see what it does and answer its questions. Agents is turned on for it."));
    for (const auto &[name, agent] : {std::pair(tr("Start Claude"), u"claude"_s), std::pair(tr("Start Codex"), u"codex"_s)}) {
        QAction *start = menu->addAction(name, this, [this, guarded, agent = agent]() {
            if (guarded) {
                startTask(agent, guarded->path(), guarded->path());
            }
        });
        start->setToolTip(tr("In a terminal, where it knows how to show you things in this window. Agents is turned on for it."));
    }
#endif
    if (isLocal()) {
        menu->addAction(tr("Open Folder"), this, [path = repo->path()]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
    }
    menu->addAction(tr("Copy Path"), this, [path = repo->path()]() {
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
    });
    menu->addAction(tr("Add Other Worktrees…"), this, [this, path = repo->path()]() { addFolders({path}); });
    addFolderActions(menu, repo, QString());
    menu->addSeparator();
    const auto move = [this, guarded](int step) {
        const int now = int(mModel.repos().indexOf(guarded));
        if (now >= 0) {
            mModel.moveRepo(now, now + step);
            save();
        }
    };
    QAction *up = menu->addAction(tr("Move Up"), this, [move]() { move(-1); });
    QAction *down = menu->addAction(tr("Move Down"), this, [move]() { move(1); });
    up->setEnabled(row > 0);
    down->setEnabled(row < mModel.repos().size() - 1);
    menu->addSeparator();
    menu->addAction(tr("Remove from List"), this, [this, guarded]() {
        if (guarded) {
            removeRepo(guarded);
        }
    });
    menu->popup(pos);
}
