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

#include "workspace.h"
#include "actionlog.h"
#include "agentclient.h"
#include "askdialog.h"
#include "comments.h"
#include "config.h"
#include "diffview.h"
#include "reposet.h"
#include "searchdialog.h"
#include "sidesplitter.h"
#include "symbols.h"
#ifdef HAS_TERMINAL
#include "terminalpanel.h"
#endif
#include "pagetab.h"
#include "reviewpanel.h"
#include "theme.h"
#include "version.h"
#include <QStackedWidget>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QActionGroup>
#include <QAction>
#include <QApplication>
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
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QStandardPaths>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr int followMs = 1500;
constexpr int saveMs = 1000;
constexpr qint64 placesMs = 60 * 60 * 1000; // An hour after they were used last
constexpr int maxSavedHistory = 50;

void writeLocation(QSettings &settings, const Location &location)
{
    settings.setValue("repository"_L1, location.repo ? location.repo->path() : QString());
    settings.setValue("file"_L1, location.path);
    settings.setValue("wholeFile"_L1, location.wholeFile);
    settings.setValue("commit"_L1, location.commit);
    settings.setValue("firstLine"_L1, location.firstLine);
    settings.setValue("lastLine"_L1, location.lastLine);
    settings.setValue("note"_L1, location.note);
    settings.setValue("label"_L1, location.label);
    settings.setValue("top"_L1, location.top);
}

// Without a repository when it is not in the list any more
Location readLocation(const QSettings &settings, const QList<Repo *> &repos)
{
    Location location;
    const QString path = settings.value("repository"_L1).toString();
    for (Repo *repo : repos) {
        if (repo->path() == path) {
            location.repo = repo;
        }
    }
    location.path = settings.value("file"_L1).toString();
    location.wholeFile = settings.value("wholeFile"_L1).toBool();
    location.commit = settings.value("commit"_L1).toString();
    location.firstLine = settings.value("firstLine"_L1).toInt();
    location.lastLine = settings.value("lastLine"_L1).toInt();
    location.note = settings.value("note"_L1).toString();
    location.label = settings.value("label"_L1).toString();
    location.top = settings.value("top"_L1, -1).toInt();
    return location;
}

// The buttons above the list. Those that also have a symbol show only that when the list is narrow.
class ListBar : public QWidget
{
public:
    explicit ListBar(const QList<QPushButton *> &buttons) : mButtons(buttons)
    {
        for (const QPushButton *button : mButtons) {
            mTexts.append(button->text());
        }
    }
    QSize minimumSizeHint() const override { return {fullWidth() - textWidth(), layout()->minimumSize().height()}; }

protected:
    bool event(QEvent *event) override
    {
        const bool done = QWidget::event(event);
        if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest) {
            const bool fits = width() >= fullWidth();
            if (fits != mHasTexts) {
                mHasTexts = fits;
                for (int i = 0; i < mButtons.size(); i++) {
                    mButtons[i]->setText(fits ? mTexts[i] : QString());
                }
            }
        }
        return done;
    }

private:
    int textWidth() const
    {
        int width = 0;
        for (int i = 0; i < mButtons.size(); i++) {
            width += mButtons[i]->isHidden() ? 0 : mButtons[i]->fontMetrics().size(Qt::TextShowMnemonic, mTexts[i]).width();
        }
        return width;
    }
    int fullWidth() const { return layout()->minimumSize().width() + (mHasTexts ? 0 : textWidth()); }

    QList<QPushButton *> mButtons;
    QStringList mTexts;
    bool mHasTexts = true;
};
}

Workspace::Workspace(const QString &stateFile, QWidget *parent)
    : Tab(parent), mSettings(stateFile, QSettings::IniFormat)
{
    mStatePool.setMaxThreadCount(2);
    mStatePool.setExpiryTimeout(5000);
    mAddPool.setMaxThreadCount(1);
    mAddPool.setExpiryTimeout(5000);

    auto *add = new QPushButton(tr("Add…"));
    add->setToolTip(tr("Add a git repository or a worktree. A folder can be dropped on the window too."));
    mView = new QPushButton;
    mView->setAccessibleName(tr("View"));
    mView->setToolTip(tr("The order of the files, which ones are older, and whether those that git does not track are listed"));
    mFollow = new QPushButton(tr("Follow"));
    mFollow->setAccessibleName(mFollow->text());
    mFollow->setCheckable(true);
    mFollow->setToolTip(tr("Follow: go to the file that was just changed. This turns off when you select or scroll something (Ctrl+L)."));

    mReviewButton = new QPushButton(tr("Review"));
    mReviewButton->setCheckable(true);
    mReviewButton->setToolTip(tr("The commits of a branch and what each one changed, with a description for the pull request (Ctrl+R)"));

    mTree = new RepoTree;
    mTree->setModel(&mModel);
    mTree->setItemDelegate(new RepoDelegate(mTree));
    mTree->setHeaderHidden(true);
    mTree->setIndentation(12);
    mTree->setFrameShape(QFrame::NoFrame);
    mTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    mTree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mTree->setContextMenuPolicy(Qt::CustomContextMenu);
    mTree->setExpandsOnDoubleClick(true);

    mViewer = new Viewer;
    makeMenu();

    mAllowAgents = new QPushButton(tr("Agents"));
    mAllowAgents->setAccessibleName(mAllowAgents->text());
    mAllowAgents->setCheckable(true);
    mAllowAgents->setToolTip(tr("Agents: let those on this computer see what is open here and show you places in this window"));
    mAllowPictures = new QPushButton;
    mAllowPictures->setAccessibleName(tr("Pictures"));
    mAllowPictures->setCheckable(true);
    mAllowPictures->setEnabled(false); // Always there, so that nothing moves
    mAllowPictures->setToolTip(tr("Pictures: let agents also take pictures of this window, so that you can talk about what you see. For this Agents has to be on.\n"
                                  "They show everything in it while this tab is open, also comments that you did not send."));
    mAgentStatus = new QLabel;
    mAgentStatus->setObjectName(u"agents"_s);
    mAgentStatus->setContentsMargins(6, 2, 6, 2);
    mAgentStatus->setWordWrap(true);
    mAgentStatus->setTextFormat(Qt::PlainText);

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

    auto *left = new QWidget;
    auto *leftLayout = new QVBoxLayout(left);
    auto *listBar = new ListBar({mFollow, mAllowAgents});
    auto *leftBar = new QHBoxLayout(listBar);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftBar->setContentsMargins(4, 2, 4, 2);
    leftBar->setSpacing(4);
    leftBar->addWidget(add);
    leftBar->addWidget(mReviewButton);
    leftBar->addWidget(mView);
    leftBar->addStretch();
    leftBar->addWidget(mFollow); // Is not there in a review, and the others stay where they are then
    leftBar->addWidget(mAllowAgents);
    leftBar->addWidget(mAllowPictures);
    leftLayout->addWidget(listBar);
    mFolders = new QWidget;
    mFolders->setObjectName(u"onlyFolders"_s);
    mFolders->setAttribute(Qt::WA_StyledBackground);
    auto *folders = new QVBoxLayout(mFolders);
    folders->setContentsMargins(6, 1, 2, 1);
    folders->setSpacing(0);
    leftLayout->addWidget(mFolders);
    leftLayout->addWidget(mTree, 3);
    mReview = new ReviewPanel(&mModel);
    mReview->hide();
    leftLayout->addWidget(mReview, 3);
    leftLayout->addWidget(makePlacesPanel(), 1);
    mCommentPanel = new CommentPanel;
    leftLayout->addWidget(mCommentPanel, 1);
    leftLayout->addWidget(mAgentStatus);

    mSplitter = new SideSplitter(390);
    mSplitter->addWidget(left);
    mRight = new QStackedWidget;
    mRight->addWidget(mViewer);
    mSplitter->addWidget(mRight);
    mSplitter->setStretchFactor(1, 1);
    mSplitter->setSizes({390, 810});
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(mAskedBar);
#ifdef HAS_TERMINAL
    auto *upper = new QSplitter(Qt::Vertical);
    mTerminals = new TerminalPanel(&mModel);
    mTerminals->setTab(tabIdFor(stateFile));
    connect(mTerminals, &TerminalPanel::agentStarted, this, [this]() { mAllowAgents->setChecked(true); });
    mTerminals->setSplitter(upper);
    upper->addWidget(mSplitter);
    upper->addWidget(mTerminals);
    upper->setStretchFactor(0, 1);
    upper->setChildrenCollapsible(false);
    upper->handle(1)->setEnabled(false);
    layout->addWidget(upper, 1);
    connect(upper, &QSplitter::splitterMoved, this, &Workspace::saveSoon);
    connect(mTerminals, &TerminalPanel::changed, this, &Workspace::saveSoon);
    connect(mTerminals, &TerminalPanel::closed, this, [this]() { mViewer->view()->setFocus(); });
    connect(mTerminals, &TerminalPanel::fileWanted, this, &Workspace::showFile);
#else
    layout->addWidget(mSplitter, 1);
#endif

    connect(add, &QPushButton::clicked, this, &Workspace::chooseFolder);
    connect(mView, &QPushButton::clicked, this, &Workspace::showListMenu);
    connect(mFollow, &QPushButton::toggled, this, [this](bool on) {
        if (on) {
            goToNewest(false);
        } else {
            mFollowTimer.stop();
            mFollowRepo = nullptr;
        }
        save();
    });
    connect(mViewer, &Viewer::userMoved, this, &Workspace::userMoved);
    connect(mViewer, &Viewer::currentChanged, this, &Workspace::selectCurrent);
    connect(mViewer, &Viewer::currentChanged, this, [this]() {
        // The user has seen a single one when they go on. With more of them they can come back for the next.
        if (mPlaces.size() == 1 && !mPlaces[0].isSameFile(mViewer->current())) {
            clearPlaces();
        }
    });
    mPlacesTimer.setSingleShot(true);
    mPlacesTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&mPlacesTimer, &QTimer::timeout, this, &Workspace::clearPlaces);
    connect(mViewer, &Viewer::currentChanged, this, &Workspace::saveSoon);
    connect(mViewer, &Viewer::sessionChanged, this, &Workspace::saveSoon);
    connect(mSplitter, &QSplitter::splitterMoved, this, &Workspace::saveSoon);
    connect(mViewer, &Viewer::compareChanged, this, [this]() {
        updateFolders();
        save();
    });
    connect(mReview, &ReviewPanel::menuWanted, this, [this](const QString &path, const QPoint &pos) {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->setToolTipsVisible(true);
        addFolderActions(menu, mReview->repo(), path);
        menu->popup(pos);
    });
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

    mAgents = new Agents(tabIdFor(stateFile), this);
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
    connect(allow, &QPushButton::clicked, this, [this]() { mAllowAgents->setChecked(true); });
    connect(refuse, &QPushButton::clicked, mAskedBar, &QWidget::hide);
    connect(mAgents, &Agents::changed, this, &Workspace::updateAgents);
    connect(mAgents, &Agents::asked, this, [this](const QString &name) {
        mAsked->setText(tr("%1 wants to see what is open here and to show you places.").arg(name));
        mAskedBar->show();
        emit attention(false);
    });
    connect(mViewer, &Viewer::askClicked, this, &Workspace::ask);
    connect(mViewer, &Viewer::opened, this, &Workspace::hideDescription);
    connect(mReviewButton, &QPushButton::toggled, this, &Workspace::setReviewing);
    connect(mReview, &ReviewPanel::opened, this, [this](const Location &location) {
        userMoved();
        mViewer->open(location);
    });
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

    load();
#ifdef HAS_TERMINAL
    mTerminals->load(mSettings);
#endif
    mLoading = false;
    readSet(mSettings.value("openAll"_L1).toBool());
    loadSession();
    if (mSettings.value("reviewing"_L1).toBool()) {
        const QString path = mSettings.value("reviewed"_L1).toString();
        for (Repo *repo : mModel.repos()) {
            if (repo->path() == path) {
                mReview->setRepo(repo);
            }
        }
        setReviewing(true);
        mDescriptionWanted = mSettings.value("describing"_L1).toBool(); // When the branch is known
    }
    updateSymbols();
    updateFolders();
    updateAgents();
    // A click on a button does not take the keyboard, or the next space would press it again. The Tab key still goes there.
    for (auto *button : findChildren<QAbstractButton *>()) {
        if (button->focusPolicy() != Qt::NoFocus) {
            button->setFocusPolicy(Qt::TabFocus);
        }
    }
    setFocusProxy(mTree);
}

Workspace::~Workspace()
{
    disconnect(mTree->selectionModel(), nullptr, this, nullptr);
    delete mAgents;
    delete mDescription; // Saves itself while the repository is there
    delete mViewer;
    qDeleteAll(findChildren<Repo *>()); // This also stops git, so that the pools do not have to wait
}

void Workspace::makeMenu()
{
    Commands &menu = mCommands;
    menu.startGroup(tr("Find"));
    menu.add(u"search"_s, tr("Search Everywhere…"), Qt::CTRL | Qt::Key_P, [this]() { search(); });
    menu.add(u"find"_s, tr("Find in Text"), QKeySequence::Find, [this]() { mViewer->startFind(); });

    menu.startGroup(tr("Go To"));
    menu.addRow(u"history"_s, tr("Where You Were"), tr("Alt"),
                menu.make(tr("Back"), Qt::ALT | Qt::Key_Left, [this]() { mViewer->goBack(); }), nullptr,
                menu.make(tr("Forward"), Qt::ALT | Qt::Key_Right, [this]() { mViewer->goForward(); }));
    menu.addRow(u"file"_s, tr("Changed File"), tr("Ctrl"),
                menu.make(tr("Previous Changed File"), Qt::CTRL | Qt::Key_Up, [this]() { changeFile(-1); }), nullptr,
                menu.make(tr("Next Changed File"), Qt::CTRL | Qt::Key_Down, [this]() { changeFile(1); }));
    menu.addRow(u"page"_s, tr("Open File"), tr("Ctrl+Tab"),
                menu.make(tr("Previous File Tab"), Qt::CTRL | Qt::SHIFT | Qt::Key_Tab, [this]() { mViewer->changeTab(-1); }), nullptr,
                menu.make(tr("Next File Tab"), Qt::CTRL | Qt::Key_Tab, [this]() { mViewer->changeTab(1); }));
    menu.addRow(u"place"_s, tr("Place in the List"), tr("Alt"),
                menu.make(tr("Previous Place"), Qt::ALT | Qt::Key_Up, [this]() { changePlace(-1); }), nullptr,
                menu.make(tr("Next Place"), Qt::ALT | Qt::Key_Down, [this]() { changePlace(1); }));
    menu.add(u"leave"_s, tr("Back from the List"), Qt::ALT | Qt::Key_Home, [this]() { leavePlaces(); });

    menu.startGroup(tr("This File"));
    menu.add(u"page"_s, tr("Changes or Whole File"), Qt::CTRL | Qt::Key_D, [this]() { mViewer->toggleWholeFile(); });
    menu.add(u"comment"_s, tr("Comment on Selected Lines"), Qt::CTRL | Qt::Key_M, [this]() { mViewer->startComment(); });
    menu.add(u"pin"_s, tr("Keep Open"), Qt::CTRL | Qt::Key_K, [this]() { mViewer->open(mViewer->current(), Viewer::Keep); });
    menu.add(u"close"_s, tr("Close"), Qt::CTRL | Qt::Key_W, [this]() { mViewer->closeTab(); });

    menu.startGroup(tr("This Tab"));
    menu.add(u"agent"_s, tr("Ask an Agent…"), Qt::CTRL | Qt::Key_Return, [this]() { ask(); });
    menu.add(u"commits"_s, tr("Review Commits"), Qt::CTRL | Qt::Key_R, [this]() { mReviewButton->toggle(); });
#ifdef HAS_TERMINAL
    menu.add(u"terminal"_s, tr("Terminal"), Qt::Key_F12, [this]() { mTerminals->toggle(); });
#endif
    menu.add(u"eye"_s, tr("Follow Changes"), Qt::CTRL | Qt::Key_L, [this]() { mFollow->toggle(); });
    menu.add(u"list"_s, tr("Save as Repository Set…"), QKeySequence(), [this]() { saveSet(); });
    if (mSettings.contains("set"_L1)) {
        menu.add(u"edit"_s, tr("Edit %1").arg(QFileInfo(mSettings.value("set"_L1).toString()).fileName()), QKeySequence(), [this]() {
            emit pageWanted(mSetFile);
        });
    }
    menu.add(u"copy"_s, tr("Save a Copy…"), QKeySequence(), [this]() { saveCopy(); });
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

QWidget *Workspace::makePlacesPanel()
{
    mPlacesPanel = new QWidget;
    auto *layout = new QVBoxLayout(mPlacesPanel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    mPlacesTitle = new QLabel;
    mPlacesTitle->setTextFormat(Qt::PlainText);
    mPlacesTitle->setWordWrap(true);
    mPlacesTitle->setObjectName(u"placesTitle"_s);
    mPlacesList = new QListWidget;
    mPlacesList->setObjectName(u"places"_s);
    mPlacesList->setIconSize(QSize(10, 10));
    mPlacesList->setFrameShape(QFrame::NoFrame);
    mPlacesList->setWordWrap(true);
    mPlacesList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(4, 2, 4, 2);
    buttons->setSpacing(3);
    auto *back = new QPushButton(tr("Back"));
    back->setToolTip(tr("To where you were before this list (Alt+Home)"));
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

    connect(back, &QPushButton::clicked, this, &Workspace::leavePlaces);
    connect(previous, &QToolButton::clicked, this, [this]() { changePlace(-1); });
    connect(next, &QToolButton::clicked, this, [this]() { changePlace(1); });
    connect(close, &QPushButton::clicked, this, &Workspace::clearPlaces);
    connect(mPlacesList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < mPlaces.size()) {
            ActionLog::add(u"place"_s, {{u"number"_s, row + 1}, {u"of"_s, mPlaces.size()}});
            userMoved();
            placesUsed();
            mViewer->open(mPlaces[row]);
        }
    });
    // Also when it is the current one but the user went somewhere else
    connect(mPlacesList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        placesUsed();
        mViewer->open(mPlaces[mPlacesList->row(item)]);
    });
    return mPlacesPanel;
}

void Workspace::fillPlaces(const QString &title, const QList<Location> &places)
{
    mPlaces.clear(); // Nothing is opened while the list changes
    mPlacesList->clear();
    for (const Location &place : places) {
        QString text = u"%1. %2"_s.arg(mPlacesList->count() + 1)
                       .arg(!place.path.isEmpty() ? place.path.section(u'/', -1)
                            : place.commit.isEmpty() ? tr("All changes") : tr("Commit %1").arg(place.commit));
        if (place.firstLine > 0) {
            text += u":%1"_s.arg(place.firstLine);
        }
        text += u"  –  "_s + place.repo->name();
        if (!place.note.isEmpty() || !place.label.isEmpty()) {
            text += u'\n' + (place.note.isEmpty() ? place.label : place.note);
        }
        mPlacesList->addItem(new QListWidgetItem(colorIcon(place.repo->color()), text));
    }
    mPlaces = places;
    mPlacesTitle->setText(title);
    mPlacesPanel->show();
}

void Workspace::showPlaces(const QString &title, const QList<Location> &places)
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

    ActionLog::add(u"places"_s, {{u"title"_s, title}, {u"count"_s, places.size()}});
    fillPlaces(title, places);
    mPlacesList->setCurrentRow(0);
    emit attention(true);
}

void Workspace::clearPlaces()
{
    mPlaces.clear();
    mPlacesList->clear();
    mPlacesPanel->hide();
    mPlacesTimer.stop();
    mBefore = Location();
    saveSoon();
}

void Workspace::placesUsed(const QDateTime &when)
{
    mPlacesUsed = when;
    mPlacesTimer.start(int(qBound(qint64(0), placesMs - when.msecsTo(QDateTime::currentDateTime()), placesMs)));
}

void Workspace::changePlace(int step)
{
    const int row = mPlacesList->currentRow() + step;
    if (row >= 0 && row < mPlaces.size()) {
        mPlacesList->setCurrentRow(row);
    }
}

void Workspace::leavePlaces()
{
    if (mPlacesPanel->isHidden()) {
        return;
    }
    const Location before = mBefore;
    clearPlaces();
    mViewer->open(before);
    mFollow->setChecked(mFollowBefore);
}

void Workspace::ask()
{
    if (mRight->currentWidget() != mViewer) {
        mDescription->ask(this);
        return;
    }
    auto *dialog = new AskDialog(mAgents, mTerminals, mViewer, mPlaces, mWish, this);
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

bool Workspace::hasAgents() const
{
#ifdef HAS_TERMINAL
    const auto programs = mTerminals->programs();
    if (std::any_of(programs.cbegin(), programs.cend(), [](const TerminalPanel::Program &program) { return program.isAgent; })) {
        return true;
    }
#endif
    return !mAgents->waiting().isEmpty();
}

bool Workspace::isReviewing() const
{
    return mReviewButton->isChecked();
}

void Workspace::setReviewing(bool on)
{
    mReviewButton->setChecked(on); // Comes back here when it was not
    const QWidget *focus = QApplication::focusWidget();
    const bool wasInList = focus && (focus == mTree || mReview->isAncestorOf(focus));
    mReview->setVisible(on);
    mTree->setVisible(!on);
    mView->setVisible(!on);
    mFollow->setVisible(!on);
    setFocusProxy(on ? static_cast<QWidget *>(mReview) : mTree);
    if (wasInList) {
        setFocus();
    }
    if (on) {
        userMoved();
        Repo *shown = mViewer->current().repo;
        if (!mReview->repo() && shown) {
            mReview->setRepo(shown);
        }
        mReview->updateRepos();
        if (mReview->repo()) {
            mReview->repoUpdated(mReview->repo());
        }
    } else {
        hideDescription();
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

void Workspace::showDescription()
{
    const Repo *repo = mReview->repo();
    if (!repo || !repo->hasState()) {
        return;
    }
    const QString file = descriptionFile(repo);
    if (!mDescription || mDescription->path() != file) {
        QDir().mkpath(QFileInfo(file).path());
        QFile page(file);
        if (!page.exists() && page.open(QIODevice::WriteOnly)) {
            page.close();
        }
        if (mDescription) {
            mDescription->saveAll();
            delete mDescription;
        }
        const QString state = file.chopped(2) + u"repowatch"_s;
        QSettings settings(state, QSettings::IniFormat);
        if (!settings.contains("page"_L1)) {
            settings.setValue("page"_L1, file);
            settings.setValue("mode"_L1, int(PageTab::Both));
        }
        settings.sync();
        mDescription = new PageTab(state);
        mDescription->setDescription([this]() { return mReview->about(); });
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
    if (mDescription) {
        mDescription->zoomChanged();
    }
}

void Workspace::keepTerminals()
{
#ifdef HAS_TERMINAL
    mTerminals->keep(file());
#endif
}

bool Workspace::mayEnd()
{
#ifdef HAS_TERMINAL
    return mTerminals->mayEnd(tr("They end too. Go on?"));
#else
    return true;
#endif
}

void Workspace::showFile(const QString &path, int line)
{
    for (Repo *repo : mModel.repos()) {
        if (path.startsWith(repo->path() + u'/')) {
            Location location{repo, path.mid(repo->path().size() + 1), true};
            location.firstLine = location.lastLine = line;
            userMoved();
            mViewer->open(location);
            return;
        }
    }
    if (isMarkdown(path)) {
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

void Workspace::search()
{
    // What is selected, or what was searched before
    const QString selected = mViewer->view()->textCursor().selectedText().trimmed();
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
    mFollow->setChecked(mSettings.value("follow"_L1, true).toBool());
    mAllowPictures->setChecked(mSettings.value("pictures"_L1, false).toBool());
    mAllowAgents->setChecked(mSettings.value("agents"_L1, false).toBool());
    // New tabs start with what was chosen last
    const QSettings last(settingsFile(), QSettings::IniFormat);
    auto choice = [&](QLatin1StringView name, const QVariant &normal) { return mSettings.value(name, last.value(name, normal)); };
    mModel.setOrder({choice("sortByName"_L1, false).toBool(), qMax(0, choice("olderHours"_L1, ListOrder().olderHours).toInt())});
    mUntracked = choice("untracked"_L1, true).toBool();
    const int count = mSettings.beginReadArray("repositories"_L1);
    for (int i = 0; i < count; i++) {
        mSettings.setArrayIndex(i);
        const Compare compare{mSettings.value("wholeBranch"_L1, true).toBool(), mSettings.value("base"_L1).toString(),
                              mSettings.value("direct"_L1, false).toBool(), mUntracked, mSettings.value("folder"_L1).toString()};
        Repo *repo = addRepo(mSettings.value("path"_L1).toString(), compare, mSettings.value("expanded"_L1, true).toBool());
        repo->setColorIndex(mSettings.value("color"_L1, i).toInt());
        mModel.setOlderShown(repo, mSettings.value("olderShown"_L1, false).toBool());
    }
    mSettings.endArray();
}

// What is open in the window. The repositories are in the list already.
void Workspace::loadSession()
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

    QList<Location> places;
    int row = mSettings.value("place"_L1, -1).toInt();
    readList(u"places"_s, row, [&](const Location &location) { places.append(location); });
    const QDateTime used = mSettings.value("placesUsed"_L1).toDateTime();
    const bool isDone = !used.isValid() || used.msecsTo(QDateTime::currentDateTime()) >= placesMs;
    if (!places.isEmpty() && !isDone) {
        placesUsed(used);
        const QSignalBlocker blocker(mPlacesList); // The view is where the user was, which can be somewhere else
        fillPlaces(mSettings.value("placesTitle"_L1).toString(), places);
        mPlacesList->setCurrentRow(row);
        mSettings.beginGroup("before"_L1);
        mBefore = readLocation(mSettings, mModel.repos());
        mSettings.endGroup();
        mFollowBefore = mSettings.value("followBefore"_L1).toBool();
    }
    QList<Comment> comments;
    int none = -1;
    readList(u"comments"_s, none, [&](const Location &location) {
        comments.append({location, mSettings.value("code"_L1).toString(), mSettings.value("text"_L1).toString(),
                         mSettings.value("sent"_L1).toBool()});
    });
    mWish = mSettings.value("wish"_L1).toString();
    mSearchText = mSettings.value("search"_L1).toString();
    if (!session.tabs.isEmpty()) {
        mViewer->restore(session);
    }
    if (!comments.isEmpty()) {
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
    mTerminals->save(mSettings);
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

    writeList(u"places"_s, mPlaces);
    mSettings.setValue("place"_L1, mPlacesList->currentRow());
    mSettings.setValue("placesTitle"_L1, mPlacesTitle->text());
    mSettings.setValue("placesUsed"_L1, mPlacesUsed);
    mSettings.beginGroup("before"_L1);
    writeLocation(mSettings, mBefore);
    mSettings.endGroup();
    mSettings.setValue("followBefore"_L1, mFollowBefore);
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
    mSettings.setValue("reviewing"_L1, isReviewing());
    mSettings.setValue("reviewed"_L1, mReview->repo() ? mReview->repo()->path() : QString());
    mSettings.setValue("describing"_L1, mRight->currentWidget() != mViewer || mDescriptionWanted);
    mSettings.setValue("search"_L1, mSearchText);
    mSettings.sync();
}

void Workspace::saveSoon()
{
    if (!mLoading && !mSaveTimer.isActive()) {
        mSaveTimer.start();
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
    paused ? mAgeTimer.stop() : mAgeTimer.start();
}

void Workspace::refresh()
{
    for (Repo *repo : mModel.repos()) {
        repo->refresh();
    }
}

void Workspace::updateSymbols()
{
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
    mTerminals->colorsChanged();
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
    QString file = QFileDialog::getSaveFileName(this, tr("Save a Copy of This Tab"), QSettings(settingsFile(), QSettings::IniFormat).value("lastFolder"_L1).toString(),
                                                tr("%1 tabs (*.repowatch)").arg(QStringLiteral(APP_NAME)));
    if (file.isEmpty()) {
        return;
    }
    file += file.endsWith(".repowatch"_L1) ? QString() : u".repowatch"_s;
    saveAll();
    QFile::remove(file); // The dialog asked about it
    QFile copy(mSettings.fileName());
    if (!copy.copy(file)) {
        QMessageBox::warning(this, tr("Save a Copy of This Tab"), copy.errorString());
    }
}

void Workspace::saveSet()
{
    QString file = QFileDialog::getSaveFileName(this, tr("Save as Repository Set"), !mSetFile.isEmpty() ? mSetFile
                                                : QSettings(settingsFile(), QSettings::IniFormat).value("lastFolder"_L1).toString(), tr("Markdown (*.md)"), nullptr,
                                                QFileDialog::DontConfirmOverwrite);
    if (file.isEmpty()) {
        return;
    }
    file += file.endsWith(".md"_L1, Qt::CaseInsensitive) ? QString() : u".md"_s;
    if (QFileInfo::exists(file) && QMessageBox::question(this, tr("Save as Repository Set"),
            tr("%1 is there already. Add the repositories that are not in it? The rest of the file stays as it is.")
            .arg(QFileInfo(file).fileName())) != QMessageBox::Yes) {
        return;
    }
    QList<RepoSet::Entry> repos;
    for (const Repo *repo : mModel.repos()) {
        repos.append({repo->path(), repo->about()});
    }
    QString error;
    if (!addToRepoSet(file, repos, &error)) {
        QMessageBox::warning(this, tr("Save as Repository Set"), error);
    }
}

void Workspace::chooseFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Add Folder"), QSettings(settingsFile(), QSettings::IniFormat).value("lastFolder"_L1).toString());
    if (!folder.isEmpty()) {
        QSettings(settingsFile(), QSettings::IniFormat).setValue("lastFolder"_L1, QFileInfo(folder).path());
        addFolders({folder});
    }
}

void Workspace::readSet(bool all)
{
    mSetFile = mSettings.value("set"_L1).toString();
    if (mSetFile.isEmpty()) {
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
    auto *repo = new Repo(path, wanted, &mStatePool, this);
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
    if (isReviewing()) {
        mReview->updateRepos();
    }
    mTree->setExpanded(mModel.find(repo), expanded);
#ifdef HAS_TERMINAL
    if (!mLoading) { // The terminals are saved on their own
        mTerminals->addRepo(repo);
    }
#endif
    emit titleChanged();
    save();
    return repo;
}

void Workspace::addFolders(const QStringList &folders, bool offerMore)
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

void Workspace::offerRepos(const QString &text, const QList<Offer> &offers)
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

void Workspace::removeRepo(Repo *repo)
{
    mViewer->repoRemoved(repo);
    if (std::any_of(mPlaces.cbegin(), mPlaces.cend(), [&](const Location &place) { return place.repo == repo; })) {
        clearPlaces();
    }
    mUpdatingTree = true;
    mModel.removeRepo(repo);
    mUpdatingTree = false;
#ifdef HAS_TERMINAL
    mTerminals->removeRepo(repo);
#endif
    if (mReview->repo() == repo) {
        hideDescription();
    }
    mReview->updateRepos();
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

    if (isReviewing()) {
        mReview->repoUpdated(repo);
        if (repo == mReview->repo()) {
            const bool isOther = mRight->currentWidget() != mViewer && mDescription->path() != descriptionFile(repo);
            if (std::exchange(mDescriptionWanted, false) || isOther) { // isOther is when the branch was changed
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
}

void Workspace::selectCurrent()
{
    const Location location = mViewer->current();
    selectInTree(location.repo, location.commit.isEmpty() ? location.path : QString(), false);
    if (isReviewing() && mRight->currentWidget() == mViewer) {
        mReview->setCurrent(location);
    }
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
    QSettings last(settingsFile(), QSettings::IniFormat);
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
    QSettings(settingsFile(), QSettings::IniFormat).setValue("untracked"_L1, untracked);
    save();
}

void Workspace::addFolderActions(QMenu *menu, Repo *repo, const QString &path)
{
    const QString &now = repo->compare().folder;
    for (QString folder = path.section(u'/', 0, -2); !folder.isEmpty(); folder = folder.section(u'/', 0, -2)) {
        if (folder != now) {
            QAction *only = menu->addAction(tr("Only %1").arg(QString(folder).replace(u'&', "&&"_L1)), this,
                                            [this, folder, guarded = QPointer<Repo>(repo)]() {
                if (guarded) {
                    mViewer->setFolder(guarded, folder);
                }
            });
            only->setToolTip(tr("The list, all changes and the review only have what is in this folder"));
        }
    }
    if (path.isEmpty()) {
        QMenu *folders = menu->addMenu(tr("Only One Folder"));
        folders->menuAction()->setToolTip(tr("The list, all changes and the review only have what is in it"));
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
        text->setToolTip(tr("The list, all changes and the review only have what is in\n%1")
                         .arg(QDir::toNativeSeparators(repo->path() + u'/' + folder)));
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

void Workspace::showListMenu()
{
    auto *menu = new QMenu(this);
    menu->setObjectName(u"view"_s);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    addMenuTitle(menu, tr("Order"));
    auto *orders = new QActionGroup(menu);
    for (const bool byName : {false, true}) {
        QAction *order = addMenuChoice(orders, byName ? tr("File Name") : tr("Latest Change First"), mModel.order().byName == byName);
        connect(order, &QAction::triggered, this, [this, byName]() { setOrder({byName, mModel.order().olderHours}); });
    }
    menu->addActions(orders->actions());
    addAges(menu);
    addMenuTitle(menu, tr("Files"));
    QAction *untracked = menu->addAction(tr("Also Those That Git Does Not Track"));
    untracked->setToolTip(tr("New files that were never added to git. Those that git ignores are never listed."));
    untracked->setCheckable(true);
    untracked->setChecked(mUntracked);
    connect(untracked, &QAction::toggled, this, &Workspace::setUntracked);
    menu->popup(mView->mapToGlobal(QPoint(0, mView->height())));
}

void Workspace::showContextMenu(const QPoint &pos)
{
    const QModelIndex index = mTree->indexAt(pos);
    Repo *repo = mModel.repo(index);
    if (!repo) {
        return;
    }
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    if (mModel.olderCount(index) > 0) {
        addAges(menu);
    } else if (const FileChange *file = mModel.file(index)) {
        const QString path = repo->path() + u'/' + file->path;
        const Location location{repo, file->path};
        menu->addAction(tr("Open in a New Tab"), this, [this, location]() { mViewer->open(location, Viewer::Keep); });
        if (isMarkdown(path) && QFileInfo::exists(path)) {
            menu->addAction(tr("Open as Page"), this, [this, path]() { emit pageWanted(path); });
        }
        QAction *open = menu->addAction(tr("Open File"), this, [path]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
        open->setEnabled(QFileInfo::exists(path));
        menu->addAction(tr("Copy Path"), this, [path]() {
            QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
        });
        menu->addSeparator();
        addFolderActions(menu, repo, file->path);
    } else {
        const int row = index.row();
        QPointer<Repo> guarded(repo);
#ifdef HAS_TERMINAL
        menu->addAction(tr("Open Terminal"), this, [this, guarded]() {
            if (guarded) {
                mTerminals->openAt(guarded);
            }
        });
        for (const auto &[name, agent] : {std::pair(tr("Start Claude"), u"claude"_s), std::pair(tr("Start Codex"), u"codex"_s)}) {
            QAction *start = menu->addAction(name, this, [this, guarded, agent = agent]() {
                if (guarded) {
                    mTerminals->startAgent(agent, guarded->path(), guarded->path());
                }
            });
            start->setToolTip(tr("In a terminal, where it knows how to show you things in this window. Agents is turned on for it."));
        }
#endif
        menu->addAction(tr("Open Folder"), this, [path = repo->path()]() {
            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
        menu->addAction(tr("Copy Path"), this, [path = repo->path()]() {
            QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path));
        });
        menu->addAction(tr("Add Other Worktrees…"), this, [this, path = repo->path()]() { addFolders({path}); });
        addFolderActions(menu, repo, QString());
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
