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

#include "mainwindow.h"
#include "agentclient.h"
#include "askdialog.h"
#include "comments.h"
#include "diffview.h"
#include "reposet.h"
#include "searchdialog.h"
#include "startpage.h"
#include "theme.h"
#include "version.h"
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
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr int followMs = 1500;
constexpr int refreshWhenActiveMs = 10000;
constexpr int saveMs = 1000;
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
}

MainWindow::MainWindow(const QString &settingsFile, QWidget *parent)
    : QMainWindow(parent),
      mSettings(settingsFile.isEmpty() ? QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral(APP_NAME),
                                                   QStringLiteral(APP_NAME)).fileName() : settingsFile,
                QSettings::IniFormat),
      mSettingsFile(settingsFile), mProgramTime(QFileInfo(programPath()).lastModified())
{
    mStatePool.setMaxThreadCount(2);
    mStatePool.setExpiryTimeout(5000);
    mAddPool.setMaxThreadCount(1);
    mAddPool.setExpiryTimeout(5000);
    setWindowTitle(QStringLiteral(APP_NAME));
    setAcceptDrops(true);

    auto *add = new QPushButton(tr("Add…"));
    add->setToolTip(tr("Add a git repository or a worktree. A folder can be dropped on the window too."));
    auto *sets = new QPushButton(tr("Sets"));
    sets->setToolTip(tr("Repository sets: open repositories that belong together, or save these as a set"));
    auto *setsMenu = new QMenu(sets);
    setsMenu->setToolTipsVisible(true);
    sets->setMenu(setsMenu);
    mFollow = new QCheckBox(tr("Follow"));
    mFollow->setToolTip(tr("Go to the file that was just changed. This turns off when you select or scroll something."));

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
    auto *menu = new QToolButton;
    menu->setText(tr("☰"));
    menu->setToolTip(tr("Menu"));
    menu->setAutoRaise(true);
    menu->setPopupMode(QToolButton::InstantPopup);
    mMenu = new QMenu(this);
    menu->setMenu(mMenu);
    makeMenu();

    mAllowAgents = new QCheckBox(tr("Agents"));
    mAllowAgents->setToolTip(tr("Let agents on this computer see what is open here and show you places in this window"));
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

    mRestartBar = new QWidget;
    auto *restartLayout = new QHBoxLayout(mRestartBar);
    restartLayout->setContentsMargins(6, 2, 4, 2);
    mRestartBar->setObjectName(u"newer"_s);
    mRestartBar->setAttribute(Qt::WA_StyledBackground);
    auto *newer = new QLabel(tr("There is a newer %1").arg(QStringLiteral(APP_NAME)));
    newer->setToolTip(tr("The program was built or downloaded again since this window was opened"));
    auto *restartButton = new QPushButton(tr("Restart"));
    restartButton->setToolTip(tr("Everything that is open is there again after it"));
    restartLayout->addWidget(newer, 1);
    restartLayout->addWidget(restartButton);
    mRestartBar->hide();
    connect(restartButton, &QPushButton::clicked, this, &MainWindow::restart);

    mLeft = new QWidget;
    auto *leftLayout = new QVBoxLayout(mLeft);
    auto *leftBar = new QHBoxLayout;
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftBar->setContentsMargins(3, 2, 4, 2);
    leftBar->setSpacing(4);
    leftBar->addWidget(menu);
    leftBar->addWidget(add);
    leftBar->addWidget(sets);
    leftBar->addStretch();
    leftBar->addWidget(mAllowAgents);
    leftBar->addSpacing(6);
    leftBar->addWidget(mFollow);
    leftLayout->addLayout(leftBar);
    leftLayout->addWidget(mTree, 3);
    leftLayout->addWidget(makePlacesPanel(), 1);
    mCommentPanel = new CommentPanel;
    leftLayout->addWidget(mCommentPanel, 1);
    leftLayout->addWidget(mAgentStatus);

    mSplitter = new QSplitter;
    mSplitter->setHandleWidth(2);
    mSplitter->addWidget(mLeft);
    mStart = new StartPage;
    mRight = new QStackedWidget;
    mRight->addWidget(mViewer);
    mRight->addWidget(mStart);
    mSplitter->addWidget(mRight);
    mSplitter->setStretchFactor(1, 1);
    mSplitter->setChildrenCollapsible(false);
    mSplitter->setSizes({380, 820});
    auto *central = new QWidget;
    auto *centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->addWidget(mAskedBar);
    centralLayout->addWidget(mRestartBar);
    centralLayout->addWidget(mSplitter, 1);
    setCentralWidget(central);
    resize(1200, 750);

    connect(add, &QPushButton::clicked, this, &MainWindow::chooseFolder);
    connect(setsMenu, &QMenu::aboutToShow, this, [this, setsMenu]() {
        setsMenu->clear();
        mStart->fillMenu(setsMenu);
        setsMenu->addSeparator();
        setsMenu->addAction(tr("Open File…"), this, &MainWindow::chooseFile);
        setsMenu->addAction(tr("Save the List as Markdown…"), this, &MainWindow::saveSet)->setEnabled(!mModel.repos().isEmpty());
        if (!mSettingsFile.isEmpty()) {
            setsMenu->addAction(tr("Window Without a Set"), this, []() { QProcess::startDetached(programPath(), {u"--main"_s}); });
        }
        if (!mSetFile.isEmpty()) {
            setsMenu->addAction(tr("Edit %1").arg(QFileInfo(mSetFile).fileName()), this, [this]() {
                QDesktopServices::openUrl(QUrl::fromLocalFile(mSetFile));
            });
        }
        mStart->find(); // For the next time
    });
    connect(mStart, &StartPage::addWanted, this, &MainWindow::chooseFolder);
    connect(mStart, &StartPage::openWanted, this, &MainWindow::chooseFile);
    connect(mStart, &StartPage::chosen, this, &MainWindow::openFile);
    connect(mViewer, &Viewer::currentChanged, this, &MainWindow::showStart);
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
    connect(mViewer, &Viewer::currentChanged, this, &MainWindow::saveSoon);
    connect(mViewer, &Viewer::sessionChanged, this, &MainWindow::saveSoon);
    connect(mSplitter, &QSplitter::splitterMoved, this, &MainWindow::saveSoon);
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
    connect(&mAgeTimer, &QTimer::timeout, this, &MainWindow::checkProgram);
    mAgeTimer.start();

    mSaveTimer.setSingleShot(true);
    mSaveTimer.setInterval(saveMs);
    connect(&mSaveTimer, &QTimer::timeout, this, &MainWindow::saveSession);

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

    connect(mViewer, &Viewer::commentsChanged, this, [this]() {
        mCommentPanel->setComments(mViewer->comments());
        saveSoon();
    });
    connect(mCommentPanel, &CommentPanel::sendWanted, this, &MainWindow::ask);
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
    mLoading = false;
    readSet(mSettings.value("openAll"_L1).toBool());
    loadSession();
    showStart();
    mStart->setFolder(mSettings.value("workingFolder"_L1).toString());
    connect(mStart, &StartPage::folderChosen, this, [this](const QString &folder) {
        mSettings.setValue("workingFolder"_L1, folder);
    });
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
    mMenu->addAction(tr("Save a Copy of This Window…"), this, &MainWindow::saveCopy);
    mMenu->addSeparator();
    add(tr("Search Everywhere…"), Qt::CTRL | Qt::Key_P, [this]() { search(); });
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
    add(tr("Comment on Selected Lines"), Qt::CTRL | Qt::Key_M, [this]() { mViewer->startComment(); });
    add(tr("Ask an Agent…"), Qt::CTRL | Qt::Key_Return, [this]() { ask(); });
    add(tr("Next Place"), Qt::ALT | Qt::Key_Down, [this]() { changePlace(1); });
    add(tr("Previous Place"), Qt::ALT | Qt::Key_Up, [this]() { changePlace(-1); });
    add(tr("Back to Where You Were"), Qt::ALT | Qt::Key_Home, [this]() { leavePlaces(); });
    mMenu->addSeparator();
    add(tr("Follow"), Qt::CTRL | Qt::Key_L, [this]() { mFollow->toggle(); });
    QAction *numbers = mMenu->addAction(tr("Repository 1 to 9 in the list\tCtrl+1 to 9"));
    numbers->setEnabled(false);
    mMenu->addSeparator();
#ifdef Q_OS_LINUX
    mMenu->addAction(tr("Add to the Application Menu"), this, &MainWindow::addToMenu);
#endif
    QAction *light = mMenu->addAction(tr("Light Colors"), this, [this](bool on) {
        setLightWanted(on);
        applyTheme(on);
        mTree->viewport()->update();
        mViewer->colorsChanged();
    });
    light->setCheckable(true);
    light->setChecked(!colors().dark);
    mMenu->addAction(tr("Restart"), this, &MainWindow::restart);
    QAction *version = mMenu->addAction(QStringLiteral(APP_NAME) + u' ' + QString::fromLatin1(buildVersion()));
    version->setEnabled(false);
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

// So that it can be started like other programs, also when it is an AppImage or was built here
void MainWindow::addToMenu()
{
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString icon = data + u"/icons/hicolor/256x256/apps/repowatch.png"_s;
    const QString path = data + u"/applications/repowatch.desktop"_s;
    QDir().mkpath(QFileInfo(icon).path());
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    bool ok = QGuiApplication::windowIcon().pixmap(256).save(icon) && file.open(QIODevice::WriteOnly);
    if (ok) {
        // The rules for quoting in these files
        QString program = programPath();
        for (const QChar c : u"\\\"`$"_s) {
            program.replace(c, u"\\\\"_s + c);
        }
        program.replace(u'%', "%%"_L1);
        file.write(u"[Desktop Entry]\nType=Application\nName=%1\nComment=Shows the changes in git repositories while they "
                   "are made\nExec=\"%2\" %F\nIcon=%3\nTerminal=false\nCategories=Development;RevisionControl;\n"
                   "StartupWMClass=repowatch\n"_s.arg(QStringLiteral(APP_NAME), program, icon).toUtf8());
        ok = file.flush();
    }
    QMessageBox::information(this, tr("Application Menu"), ok ? tr("%1 is in the application menu now. Do this again if you "
                             "move the program.").arg(QStringLiteral(APP_NAME)) : tr("%1 could not be written.").arg(path));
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
    mPlacesTitle->setObjectName(u"placesTitle"_s);
    mPlacesList = new QListWidget;
    mPlacesList->setObjectName(u"places"_s);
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

void MainWindow::fillPlaces(const QString &title, const QList<Location> &places)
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

void MainWindow::showPlaces(const QString &title, const QList<Location> &places)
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

    fillPlaces(title, places);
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
    saveSoon();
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
    auto *dialog = new AskDialog(mAgents, mViewer, mPlaces, mWish, this);
    connect(dialog, &AskDialog::wishChanged, this, [this](const QString &wish) {
        mWish = wish;
        saveSoon();
    });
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

void MainWindow::search()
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
}

// What is open in the window. The repositories are in the list already.
void MainWindow::loadSession()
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
    if (!places.isEmpty()) {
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
void MainWindow::saveSession()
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
    mSettings.setValue("geometry"_L1, saveGeometry());
    mSettings.setValue("splitter"_L1, mSplitter->saveState());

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
    mSettings.setValue("search"_L1, mSearchText);
    mSettings.sync();
}

void MainWindow::saveSoon()
{
    if (!mLoading && !mSaveTimer.isActive()) {
        mSaveTimer.start();
    }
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
    saveSoon();
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    QMainWindow::moveEvent(event);
    saveSoon();
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    saveSoon();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    save();
    saveSession();
    QMainWindow::closeEvent(event);
}

void MainWindow::saveCopy()
{
    QString file = QFileDialog::getSaveFileName(this, tr("Save a Copy of This Window"), mSettings.value("lastFolder"_L1).toString(),
                                                tr("%1 windows (*.repowatch)").arg(QStringLiteral(APP_NAME)));
    if (file.isEmpty()) {
        return;
    }
    file += file.endsWith(".repowatch"_L1) ? QString() : u".repowatch"_s;
    save();
    saveSession();
    QFile::remove(file); // The dialog asked about it
    QFile copy(mSettings.fileName());
    if (!copy.copy(file)) {
        QMessageBox::warning(this, tr("Save a Copy of This Window"), copy.errorString());
    }
}

void MainWindow::saveSet()
{
    QString file = QFileDialog::getSaveFileName(this, tr("Save the List as Markdown"), !mSetFile.isEmpty() ? mSetFile
                                                : mSettings.value("lastFolder"_L1).toString(), tr("Markdown (*.md)"), nullptr,
                                                QFileDialog::DontConfirmOverwrite);
    if (file.isEmpty()) {
        return;
    }
    file += file.endsWith(".md"_L1, Qt::CaseInsensitive) ? QString() : u".md"_s;
    if (QFileInfo::exists(file) && QMessageBox::question(this, tr("Save the List as Markdown"),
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
        QMessageBox::warning(this, tr("Save the List as Markdown"), error);
    }
}

void MainWindow::chooseFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Add Folder"), mSettings.value("lastFolder"_L1).toString());
    if (!folder.isEmpty()) {
        mSettings.setValue("lastFolder"_L1, QFileInfo(folder).path());
        addFolders({folder});
    }
}

void MainWindow::showStart()
{
    const bool nothing = mModel.repos().isEmpty();
    mRight->setCurrentWidget(nothing ? static_cast<QWidget *>(mStart) : mViewer);
    mLeft->setVisible(!nothing);
}

void MainWindow::chooseFile()
{
    const QString file = QFileDialog::getOpenFileName(this, tr("Open"), mSettings.value("lastFolder"_L1).toString(),
                                                      tr("Sets of repositories and saved windows (*.md *.repowatch)"));
    if (!file.isEmpty()) {
        mSettings.setValue("lastFolder"_L1, QFileInfo(file).path());
        openFile(file);
    }
}

void MainWindow::openFile(const QString &file)
{
    if (file.endsWith(".md"_L1, Qt::CaseInsensitive) && readRepoSet(file).repos.isEmpty()) {
        QMessageBox::information(this, tr("Open"), tr("There are no repositories in %1. Each one is a list item with a link to "
                                 "its folder, such as\n\n- [firmware](../firmware): What it is").arg(QFileInfo(file).fileName()));
        return;
    }
    // The other one brings its window forward when it is open already
    if (!QProcess::startDetached(programPath(), {file})) {
        QMessageBox::warning(this, tr("Open"), tr("%1 could not be started").arg(programPath()));
    } else if (mModel.repos().isEmpty()) {
        close(); // Nothing is in this one
    }
}

void MainWindow::readSet(bool all)
{
    mSetFile = mSettings.value("set"_L1).toString();
    if (mSetFile.isEmpty()) {
        return;
    }
    mSettings.remove("openAll"_L1);
    if (!QFileInfo::exists(mSetFile)) {
        setWindowTitle(QFileInfo(mSetFile).completeBaseName() + u" – "_s + QStringLiteral(APP_NAME));
        return; // Go on with what was in it
    }
    const RepoSet set = readRepoSet(mSetFile);
    setWindowTitle((set.title.isEmpty() ? QFileInfo(mSetFile).completeBaseName() : set.title) + u" – "_s + QStringLiteral(APP_NAME));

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

QStringList MainWindow::restartArguments() const
{
    return mSettingsFile.isEmpty() ? QStringList{u"--main"_s} : QStringList{u"--settings"_s, QFileInfo(mSettingsFile).absoluteFilePath()};
}

void MainWindow::checkProgram()
{
    // Not while it is still being written
    const QDateTime time = QFileInfo(programPath()).lastModified();
    if (time.isValid() && time != mProgramTime && time.secsTo(QDateTime::currentDateTime()) >= 2) {
        mRestartBar->show();
    }
}

void MainWindow::restart()
{
    // Do not close this one when the new one does not even start
    QProcess test;
    test.start(programPath(), {u"--version"_s});
    if (!test.waitForFinished(5000) || test.exitStatus() != QProcess::NormalExit || test.exitCode() != 0) {
        QMessageBox::warning(this, tr("Restart"), tr("%1 does not start now. Maybe it is still being built.").arg(programPath()));
        return;
    }
    mWantsRestart = true;
    mAgents->sayRestart();
    close();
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
        checkProgram();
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
    event->setDropAction(Qt::LinkAction);
    event->accept();
    for (const QUrl &url : urls) {
        QFileInfo info(url.toLocalFile());
        if (info.suffix() == "repowatch"_L1 || (info.suffix() == "md"_L1 && !readRepoSet(info.filePath()).repos.isEmpty())) {
            openFile(info.filePath());
        } else {
            folders.append(info.isDir() ? info.filePath() : info.path());
        }
    }
    if (!folders.isEmpty()) {
        addFolders(folders);
    }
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
    showStart();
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
    showStart();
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
