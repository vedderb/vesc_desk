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

#include "mainwindow.h"
#include "actionlog.h"
#include "agentclient.h"
#include "askdialog.h"
#include "config.h"
#include "mainmenu.h"
#include "dialogs.h"
#include "menus.h"
#include "pagetab.h"
#include "pdfpages.h"
#ifdef HAS_TERMINAL
#include "computers.h"
#include "nearby.h"
#include "remotehost.h"
#include "remotetab.h"
#endif
#include "reposet.h"
#include "startpage.h"
#include "symbols.h"
#include "tabbar.h"
#include "theme.h"
#include "toolsdialog.h"
#include "updatebar.h"
#include "version.h"
#include "workspace.h"
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabBar>
#include <QToolButton>
#include <QUrl>
#include <QWheelEvent>
#include <cmath>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr int programMs = 20000;
constexpr int saveMs = 1000;
constexpr int refreshWhenActiveMs = 10000;

// ---- The entry in the application menu of the desktop ----

QString menuFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/applications/vesc_desk.desktop"_s;
}

QString menuIcon()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/icons/hicolor/256x256/apps/vesc_desk.png"_s;
}

// With the rules for quoting in these files: first those for commands, and then every backslash is written twice
QString menuCommand()
{
    QString program = programPath();
    for (const QChar c : u"\\\"`$"_s) {
        program.replace(c, u'\\' + QString(c));
    }
    program.replace(u'\\', "\\\\"_L1);
    program.replace(u'%', "%%"_L1);
    return u"Exec=\"%1\" %F"_s.arg(program);
}

// Not when it is for the program in another place
bool isInMenu()
{
    QFile file(menuFile());
    return file.open(QIODevice::ReadOnly) && file.readAll().split('\n').contains(menuCommand().toUtf8());
}
} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), mZoom(textZoom()), mProgramTime(QFileInfo(programPath()).lastModified())
{
    styleWindow(this);
    setWindowTitle(QStringLiteral(APP_NAME));
    setAcceptDrops(true);
    ActionLog::start();

    auto *menu = new QToolButton;
    menu->setObjectName(u"menu"_s);
    menu->setFocusPolicy(Qt::TabFocus);
    menu->setText(tr("☰"));
    menu->setToolTip(tr("Menu, with all shortcuts"));
    connect(menu, &QToolButton::clicked, this, [this, menu]() { showMenu(menu->mapToGlobal(QPoint(0, menu->height() + 2))); });
    mAdd = new QToolButton;
    mAdd->setText(u"+"_s);
    mAdd->setObjectName(u"addTab"_s);
    mAdd->setFocusPolicy(Qt::TabFocus);
    mAdd->setToolTip(tr("New tab (Ctrl+T). Each one has its own repositories, which are there again after a restart"));
    connect(mAdd, &QToolButton::clicked, this, &MainWindow::showAddMenu);
    mTabs = new TabBar;
    mTabs->setObjectName(u"workspaces"_s);
    mTabs->setDrawBase(false);
    mTabs->setExpanding(false);
    mTabs->setTabsClosable(true);
    mTabs->setFocusPolicy(Qt::NoFocus);
    mTabs->setElideMode(Qt::ElideRight);
    mTabs->setMovable(true);
    mTabs->setFirstFixed();
    mTabs->addTab(symbolIcon(u"home"_s), tr("Home"));
    mTabs->setTabToolTip(0, tr("What was opened before, and how to start"));
    for (const QTabBar::ButtonPosition side : {QTabBar::LeftSide, QTabBar::RightSide}) {
        if (QWidget *button = mTabs->tabButton(0, side)) {
            button->hide();
            mTabs->setTabButton(0, side, nullptr); // It can not be closed
        }
    }

    mUpdates = new UpdateBar;
    mStart = new StartPage;
    mPages = new QStackedWidget;
    mPages->addWidget(mStart);

    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 0, 0, 0);
    bar->setSpacing(4);
    bar->addWidget(menu);
    bar->addWidget(mTabs);
    bar->addWidget(mAdd);
    bar->addStretch(1);
    bar->addWidget(mUpdates);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(mPages, 1);
    setCentralWidget(central);
    makeCommands();

    connect(mUpdates, &UpdateBar::restartWanted, this, &MainWindow::restart);
    connect(mTabs, &QTabBar::currentChanged, this, &MainWindow::tabChanged);
    connect(mTabs, &QTabBar::tabCloseRequested, this, [this](int index) { closeTab(index); });
    connect(mTabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        mOpen.move(from - 1, to - 1);
        saveTabs();
    });
    mTabs->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(mTabs, &QTabBar::customContextMenuRequested, this, &MainWindow::showTabMenu);
    connect(mTabs, &TabBar::renamed, this, [this](int index, const QString &name) {
        if (auto *workspace = qobject_cast<Workspace *>(mOpen.value(index - 1))) {
            workspace->rename(name);
        }
    });
    connect(mStart, &StartPage::addWanted, this, &MainWindow::chooseFolder);
    connect(mStart, &StartPage::openWanted, this, &MainWindow::chooseFile);
    connect(mStart, &StartPage::toolsWanted, this, &MainWindow::showTools);
    connect(mStart, &StartPage::chosen, this, [this](const QString &file) { openFile(file); });
#ifdef HAS_TERMINAL
    mHost = new RemoteHost(this);
    connect(mHost, &RemoteHost::programReplaced, mUpdates, &UpdateBar::offerRestart);
    connect(mHost, &RemoteHost::restartWanted, this, &MainWindow::restart);
    mNearby = new Nearby(this);
    connect(mStart, &StartPage::computerWanted, this, &MainWindow::chooseComputer);
    connect(mStart, &StartPage::computerChosen, this, &MainWindow::openComputer);
    connect(mStart, &StartPage::announceWanted, mNearby, &Nearby::setAnnounced);
    mComputers = new Computers(this);
    mComputers->connected = [this]() {
        QStringList addresses;
        for (const Tab *tab : std::as_const(mOpen)) {
            const auto *computer = qobject_cast<const RemoteTab *>(tab);
            if (computer && computer->isConnected()) {
                addresses.append(computer->title());
            }
        }
        return addresses;
    };
    connect(mStart, &StartPage::computerRemoved, mComputers, &Computers::remove);
    connect(mNearby, &Nearby::changed, this, &MainWindow::showComputers);
    connect(mComputers, &Computers::changed, this, &MainWindow::showComputers);
    if (RemoteHost::isPossible()) {
        connect(mStart, &StartPage::othersAllowed, mHost, &RemoteHost::setAllowed);
        auto show = [this]() { mStart->showOthers(mHost->isAllowed(), mHost->names()); };
        connect(mHost, &RemoteHost::changed, this, show);
        connect(mHost, &RemoteHost::changed, this, &MainWindow::updatePaused);
        show();
    }
#endif
    connect(mStart, &StartPage::folderChosen, this, [](const QString &folder) { settings().setValue("workingFolder"_L1, folder); });
    connect(&mProgramTimer, &QTimer::timeout, this, &MainWindow::checkProgram);
    mProgramTimer.setTimerType(Qt::VeryCoarseTimer);
    mProgramTimer.start(programMs);
    mLookTimer.setSingleShot(true);
    mLookTimer.setInterval(saveMs);
    connect(&mLookTimer, &QTimer::timeout, this, &MainWindow::saveLook);

    mZoomTimer.setSingleShot(true);
    connect(&mZoomTimer, &QTimer::timeout, this, [this]() {
        applyZoom(mZoom);
        mNormalSize->setIconText(u"%1 %"_s.arg(qRound(mZoom * 100)));
        for (Tab *tab : std::as_const(mOpen)) {
            tab->zoomChanged();
        }
        mLookTimer.start();
    });
    qApp->installEventFilter(this);

    const QSettings saved = settings();
    resize(1200, 750);
    restoreGeometry(saved.value("geometry"_L1).toByteArray());
    const QStringList files = saved.value("tabs"_L1).toStringList();
    const QString front = saved.value("currentTab"_L1).toString();
    for (const QString &file : files) {
        if (QFileInfo::exists(file)) {
            Tab *tab = addTab(file);
            if (file == front) {
                setCurrent(tab);
            }
        }
    }
    mLoading = false;
    mStart->setFolder(saved.value("workingFolder"_L1).toString());
#ifdef HAS_TERMINAL
    showComputers();
    lookForComputers();
#endif
    mSinceRefresh.start();
}

void MainWindow::keepTerminals()
{
    const auto all = workspaces();
    for (Workspace *workspace : all) {
        workspace->keepTerminals();
    }
#ifdef HAS_TERMINAL
    mHost->keepWindows();
#endif
}

MainWindow::~MainWindow()
{
    mLoading = true; // The tabs stay in the settings
    mTabs->disconnect(this);
    qDeleteAll(mOpen);
}

void MainWindow::showTools()
{
    // In the terminals of a tab on this computer
    Workspace *tab = current();
    if (!tab || !tab->terminals()) {
        const QList<Workspace *> all = workspaces();
        const auto other = std::find_if(all.cbegin(), all.cend(), [](const Workspace *one) { return one->terminals() != nullptr; });
        tab = other == all.cend() ? nullptr : *other;
    }
    std::function<void(const QString &task)> run;
    if (tab) {
        run = [this, tab = QPointer(tab)](const QString &task) {
            if (tab) {
                setCurrent(tab);
                const Repo *repo = tab->model()->repos().value(0);
                tab->startTask(task, repo ? repo->path() : QString(), repo ? repo->path() : QDir::homePath());
            }
        };
    }
    auto *dialog = new ToolsDialog(this, run);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::lookForUpdates()
{
    mUpdates->updater()->start();
}

void MainWindow::makeCommands()
{
    mAddCommands.startGroup(tr("New Tab"));
    mAddCommands.add(u"plus"_s, tr("Repository or Folder…"),
                     tr("A git repository or worktree, or a folder with several of them, to see what changes in it"),
                     QKeySequence(), [this]() { chooseFolder(); });
    mAddCommands.add(u"list"_s, tr("Repository Set or Markdown…"),
                     tr("A Markdown page to read or edit. When it is a list of repositories they can be opened together. "
                        "A tab that was saved with Save a Copy is opened here too."),
                     QKeySequence(), [this]() { chooseFile(); });
#ifdef HAS_TERMINAL
    mAddCommands.add(u"terminal"_s, tr("Another Computer…"),
                     tr("What is open in VESC Desk on another computer, with its terminals and chats, over SSH"),
                     QKeySequence(), [this]() { chooseComputer(); });
#endif

    Commands &menu = mCommands;
    menu.startGroup(QStringLiteral(APP_NAME));
    menu.add(u"home"_s, tr("Home"), tr("The first tab, with what you opened before, other computers and the log"),
             QKeySequence(), [this]() { mTabs->setCurrentIndex(0); });
    menu.add(u"plus"_s, tr("New Tab…"), tr("Opens repositories, a page or another computer in a tab of its own"),
             Qt::CTRL | Qt::Key_T, [this]() { showAddMenu(); });
    auto step = [this](int step) { mTabs->setCurrentIndex((mTabs->currentIndex() + step + mTabs->count()) % mTabs->count()); };
    menu.addRow(u"tabs"_s, tr("Tab"), tr("Goes through the tabs at the top of the window"), tr("Ctrl+Page"),
                menu.make(tr("Previous Tab"), Qt::CTRL | Qt::Key_PageUp, [step]() { step(-1); }), nullptr,
                menu.make(tr("Next Tab"), Qt::CTRL | Qt::Key_PageDown, [step]() { step(1); }));
    QAction *smaller = menu.make(tr("Smaller Text"), Qt::CTRL | Qt::Key_Minus, [this]() { zoom(-1); });
    mNormalSize = menu.make(tr("Normal Text Size"), Qt::CTRL | Qt::Key_0, [this]() { zoom(0); });
    QAction *larger = menu.make(tr("Larger Text"), Qt::CTRL | Qt::Key_Plus, [this]() { zoom(1); });
    // The plus is where the equals sign is on some keyboards, which should not need Shift
    larger->setShortcuts({Qt::CTRL | Qt::Key_Plus, Qt::CTRL | Qt::Key_Equal});
    for (QAction *action : {smaller, mNormalSize, larger}) {
        action->setShortcutContext(Qt::ApplicationShortcut); // Also in dialogs
    }
    menu.addRow(u"text"_s, tr("Text Size"),
                tr("Of everything in the window. Ctrl and the mouse wheel changes it too."), QString(), smaller, mNormalSize, larger);
    QAction *light = menu.add(u"light"_s, tr("Light Colors"), tr("Dark text on a light background, instead of light text on a dark one"),
                              QKeySequence(), [this](bool on) {
        setLightWanted(on);
        applyTheme(on, mZoom);
        mTabs->setTabIcon(0, symbolIcon(u"home"_s));
        for (Tab *tab : std::as_const(mOpen)) {
            tab->colorsChanged();
            updateTab(tab);
        }
    });
    light->setCheckable(true);
    light->setChecked(!colors().dark);
#ifdef Q_OS_LINUX
    mMenuEntry = menu.add(u"apps"_s, QString(), QString(), QKeySequence(), [this]() { isInMenu() ? removeFromMenu() : addToMenu(); });
    updateMenuEntry();
#endif
    menu.add(u"plug"_s, tr("Install and Log In…"),
             tr("Claude, SSH and other programs: which are here, and the commands to install them and to log in"),
             QKeySequence(), [this]() { showTools(); });
    menu.add(u"update"_s, tr("Check for Updates"), tr("Asks GitHub whether there is a newer one.\nIt is only downloaded when you click Update."),
             QKeySequence(), [this]() { mUpdates->look(); });
    if (Updater::looksDaily()) {
        QAction *updates = menu.add(QString(), tr("Check Every Day"), QString(), QKeySequence(), [this](bool on) { mUpdates->updater()->setWanted(on); });
        updates->setCheckable(true);
        updates->setChecked(Updater::isWanted());
        const auto showState = [this, updates]() {
            updates->setToolTip(plainTip(tr("Asks GitHub once a day whether there is a newer one. It is only downloaded when you click Update.\n%1")
                                         .arg(mUpdates->updater()->state())));
        };
        connect(mUpdates->updater(), &Updater::checked, this, showState);
        showState();
    }
    menu.add(u"restart"_s, tr("Restart"),
             tr("Closes VESC Desk and starts it again with the same tabs, such as after a new version was built"),
             QKeySequence(), [this]() { restart(); });
}

void MainWindow::showMenu(const QPoint &corner)
{
    mNormalSize->setIconText(u"%1 %"_s.arg(qRound(mZoom * 100)));
    updateMenuEntry();
    const Tab *tab = currentTab();
    auto *menu = new MainMenu((tab ? tab->menu() : QList<Commands::Entry>()) + mCommands.entries(),
                              QStringLiteral(APP_NAME) + u' ' + QString::fromLatin1(buildVersion()), this);
    menu->popup(corner);
}

void MainWindow::showAddMenu()
{
    constexpr int most = 10;
    QList<Commands::Entry> entries = mAddCommands.entries();
    auto *found = new QObject(this);
    for (const RepoSetFile &set : mStart->sets().first(qMin(most, mStart->sets().size()))) {
        auto *action = new QAction(set.title, found);
        action->setToolTip(plainTip(QDir::toNativeSeparators(set.where)));
        connect(action, &QAction::triggered, this, [this, path = set.path]() { openFile(path); });
        entries.append({tr("Opened Before or Nearby"), u"tabs"_s, set.title, QString(), action});
    }
    auto *menu = new MainMenu(entries, QString(), this);
    connect(menu, &QObject::destroyed, found, &QObject::deleteLater);
    menu->popup(mAdd->mapToGlobal(QPoint(0, mAdd->height() + 2)));
}

Tab *MainWindow::currentTab() const
{
    return mOpen.value(mTabs->currentIndex() - 1);
}

Workspace *MainWindow::current() const
{
    return qobject_cast<Workspace *>(currentTab());
}

QList<Workspace *> MainWindow::workspaces() const
{
    QList<Workspace *> list;
    for (Tab *tab : mOpen) {
        if (auto *workspace = qobject_cast<Workspace *>(tab)) {
            list.append(workspace);
        }
    }
    return list;
}

void MainWindow::setCurrent(Tab *tab)
{
    mTabs->setCurrentIndex(int(mOpen.indexOf(tab)) + 1);
}

Tab *MainWindow::tabFor(const QString &id) const
{
    const auto found = std::find_if(mOpen.cbegin(), mOpen.cend(), [&](const Tab *tab) { return tabIdFor(tab->file()) == id; });
    return found == mOpen.cend() ? nullptr : *found;
}

Workspace *MainWindow::workspaceFor(const QString &id, const QString &folder) const
{
    QList<Workspace *> list = workspaces();
    if (Workspace *first = current()) {
        list.removeOne(first);
        list.prepend(first);
    }
    for (Workspace *workspace : std::as_const(list)) {
        if (!id.isEmpty()) {
            if (tabIdFor(workspace->file()) == id) {
                return workspace;
            }
            continue;
        }
        for (const Repo *repo : workspace->model()->repos()) {
            if (repo->contains(folder)) {
                return workspace;
            }
        }
    }
    return id.isEmpty() ? list.value(0) : nullptr;
}

Tab *MainWindow::addTab(const QString &stateFile)
{
    Tab *tab = nullptr;
#ifdef HAS_TERMINAL
    if (!RemoteTab::addressIn(stateFile).isEmpty()) {
        auto *computer = new RemoteTab(stateFile);
        connect(computer, &RemoteTab::programReplaced, mUpdates, &UpdateBar::offerRestart);
        tab = computer;
    } else
#endif
    if (PageTab::pageIn(stateFile).isEmpty()) {
        tab = new Workspace(stateFile);
    } else {
        auto *page = new PageTab(stateFile);
        connect(page, &PageTab::linkWanted, this, [this, page](const QString &file, const QString &anchor, bool newTab) {
            openLink(page, file, anchor, newTab);
        });
        connect(page, &PageTab::closeWanted, this, [this, page]() { closeTab(int(mOpen.indexOf(page)) + 1); });
        connect(page, &PageTab::askWanted, this, [this, page]() {
            QPointer<Workspace> workspace = agentsFor(page);
            if (const AskDialog *dialog = page->ask(workspace)) {
                connect(dialog, &AskDialog::sentToTerminal, this, [this, workspace]() { // The user presses Enter there
                    if (workspace) {
                        setCurrent(workspace);
                    }
                });
            }
        });
        tab = page;
    }
    mOpen.append(tab);
    mPages->addWidget(tab);
    mTabs->addTab(QString());
    updateTab(tab);
    connect(tab, &Tab::titleChanged, this, [this, tab]() { updateTab(tab); });
    connect(tab, &Tab::openWanted, this, [this](const QString &file) { openFile(file); });
    connect(tab, &Tab::pageWanted, this, [this](const QString &file) { openPage(file); });
    connect(tab, &Tab::attention, this, [this, tab](bool places) {
        // The user can be busy in another tab, and otherwise this is what they asked an agent for
        if (places && !isActiveWindow()) {
            setCurrent(tab);
        } else if (tab != currentTab()) {
            mMarked.insert(tab);
            updateTab(tab);
        }
        if (!isActiveWindow()) {
            QApplication::alert(this);
        }
    });
    saveTabs();
    return tab;
}

// The tab with an agent that can be asked about a page, if any. One that also has its repository is better
Workspace *MainWindow::agentsFor(const PageTab *page) const
{
    const QString path = page->isDescription() ? page->repo() : page->path();
    Workspace *best = nullptr;
    int most = -1;
    const QList<Workspace *> list = workspaces();
    for (Workspace *workspace : list) {
        const QList<Repo *> &repos = workspace->model()->repos();
        const bool hasFile = std::any_of(repos.cbegin(), repos.cend(), [&](const Repo *repo) { return repo->contains(path); });
        const int value = (workspace->hasAgents() ? 2 : 0) + (hasFile ? 1 : 0);
        if (value > most) {
            most = value;
            best = workspace;
        }
    }
    return best;
}

void MainWindow::updateTab(Tab *tab)
{
    const int index = int(mOpen.indexOf(tab)) + 1;
    if (index == 0) {
        return;
    }
    const bool marked = mMarked.contains(tab);
    mTabs->setTabText(index, (marked ? u"● "_s : QString()) + buttonText(tab->title()));
    const QIcon icon = tab->icon();
    if (icon.isNull() || tab->iconHelp().isEmpty()) {
        mTabs->removeIconButton(index);
        mTabs->setTabIcon(index, icon);
    } else {
        const bool isNew = !mTabs->tabButton(index, QTabBar::LeftSide);
        QToolButton *button = mTabs->iconButton(index);
        button->setIcon(icon);
        button->setToolTip(tab->iconHelp());
        button->setAccessibleName(tab->iconHelp());
        if (isNew) {
            mTabs->setTabIcon(index, QIcon()); // There is only one of them
            connect(button, &QToolButton::clicked, tab, [tab, button]() { tab->iconClicked(button); });
        }
    }
    mTabs->setTabTextColor(index, marked ? colors().noteLine : QColor());
    mTabs->setTabToolTip(index, plainTip(marked ? tr("An agent has something for you here") : QDir::toNativeSeparators(tab->place())
                         + (qobject_cast<Workspace *>(tab) ? u'\n' + tr("Right-click to rename the tab") : QString())));
    if (tab == currentTab()) {
        setWindowTitle(tab->title() + u" – "_s + QStringLiteral(APP_NAME));
    }
}

void MainWindow::tabChanged()
{
    Tab *tab = currentTab();
    mPages->setCurrentWidget(tab ? static_cast<QWidget *>(tab) : mStart);
    if (tab && !tab->isAncestorOf(QApplication::focusWidget())) { // Where the keyboard was in it before
        QWidget *last = tab->focusWidget();
        (last ? last : tab)->setFocus();
    }
    if (tab) {
        mMarked.remove(tab);
        updateTab(tab);
    } else {
        setWindowTitle(QStringLiteral(APP_NAME));
        mStart->find();
    }
#ifdef HAS_TERMINAL
    lookForComputers();
#endif
    if (!mLoading) {
        ActionLog::add(u"tab"_s, {{u"title"_s, tab ? tab->title() : u"Home"_s}});
    }
    saveTabs();
}

void MainWindow::showTabMenu(const QPoint &pos)
{
    const int index = mTabs->tabAt(pos);
    Tab *tab = mOpen.value(index - 1);
    if (!tab) {
        return; // Home
    }
    auto *menu = makeMenu(this);
    if (const auto *workspace = qobject_cast<Workspace *>(tab)) { // The name of a page is that of its file
        QAction *rename = menu->addAction(tr("Rename"), this, [this, workspace = QPointer(workspace)]() {
            if (workspace) {
                mTabs->rename(int(mOpen.indexOf(workspace.data())) + 1, workspace->title(), workspace->usualTitle());
            }
        });
        rename->setToolTip(tr("Only the name of the tab here. Folders and files keep theirs."));
    }
    menu->addAction(tr("Close"), this, [this, tab]() { closeTab(int(mOpen.indexOf(tab)) + 1); });
    menu->popup(mTabs->mapToGlobal(pos));
}

void MainWindow::moveTab(Tab *tab, Tab *before)
{
    const int from = int(mOpen.indexOf(tab)) + 1, to = before ? int(mOpen.indexOf(before)) + 1 : int(mOpen.size()) + 1;
    if (from > 0 && to > 0) {
        mTabs->moveTab(from, from < to ? to - 1 : to);
    }
}

void MainWindow::closeTab(int index, bool ask)
{
    Tab *tab = mOpen.value(index - 1);
    if (!tab || (ask && !tab->mayClose()) || !mOpen.contains(tab)) {
        return;
    }
    index = int(mOpen.indexOf(tab)) + 1; // The others could be moved and closed while the user was asked
    mOpen.removeAt(index - 1);
    mMarked.remove(tab);
    tab->saveAll();
    if (!qobject_cast<Workspace *>(tab)) {
        QFile::remove(tab->file()); // Pages are opened from their file, and repositories also from Home
    }
    mPages->removeWidget(tab);
    mTabs->removeTab(index);
    tab->deleteLater(); // It can be what asked for this
    tabChanged();
}

void MainWindow::open(const QStringList &paths)
{
    // From the command line, so there is no question about more of them
    QStringList folders;
    for (const QString &path : paths) {
        if (QFileInfo(path).isDir()) {
            folders.append(QFileInfo(path).absoluteFilePath());
        } else {
            openFile(path);
        }
    }
    if (!folders.isEmpty()) {
        openFolders(folders, false);
    }
}

const QList<RepoSetFile> &MainWindow::openedBefore() const
{
    return mStart->sets();
}

void MainWindow::openFolders(const QStringList &folders, bool offerMore)
{
    Workspace *workspace = tabForFolders(folders);
    setCurrent(workspace);
    if (workspace->model()->repos().isEmpty()) {
        workspace->addFolders(folders, offerMore);
    }
}

Workspace *MainWindow::tabForFolders(const QStringList &folders)
{
    const QString file = stateFileFor(folders.join(u'+'));
    const QList<Workspace *> all = workspaces();
    const auto found = std::find_if(all.cbegin(), all.cend(), [&](const Workspace *one) { return one->file() == file; });
    Workspace *workspace = found != all.cend() ? *found : nullptr;
    if (!workspace) {
        QStringList names;
        for (const QString &folder : folders) {
            // A folder in a repository opens all of it, so that is the name
            QDir repo(folder);
            while (!repo.exists(u".git"_s) && repo.cdUp()) {
            }
            names.append(repo.exists(u".git"_s) ? repo.dirName() : QFileInfo(folder).fileName());
        }
        names.removeDuplicates();
        QSettings state(file, QSettings::IniFormat);
        state.setValue("title"_L1, names.join(", "_L1));
        state.sync();
        workspace = qobject_cast<Workspace *>(addTab(file));
    }
    return workspace;
}

Tab *MainWindow::openFile(const QString &path, bool inFront)
{
    const bool isSet = isMarkdown(path);
    if (isSet && readRepoSet(path).repos.isEmpty()) {
        return openPage(path, inFront);
    }
    const QString file = stateFileFor(path);
    const QList<Workspace *> all = workspaces();
    for (Workspace *workspace : all) {
        if (workspace->file() == file) {
            if (inFront) {
                setCurrent(workspace);
            }
            workspace->readSet(true);
            return workspace;
        }
    }
    if (isSet) {
        QSettings state(file, QSettings::IniFormat);
        state.setValue("set"_L1, QFileInfo(path).absoluteFilePath());
        state.setValue("openAll"_L1, true);
    } else if (!QFileInfo(file).absoluteFilePath().startsWith(configFolder() + u"/tabs/"_s)) {
        // It can come from anybody, so agents are only allowed and started again, and terminals only opened, by the user
        QSettings state(file, QSettings::IniFormat);
        for (const QString &key : {u"agents"_s, u"pictures"_s, u"terminalOpen"_s, u"terminals"_s, u"terminalsInBackground"_s, u"chatOpen"_s, u"chats"_s, u"drafts"_s}) {
            state.remove(key);
        }
    }
    Tab *tab = addTab(file);
    if (inFront) {
        setCurrent(tab);
    }
    return tab;
}

void MainWindow::showComputers()
{
#ifdef HAS_TERMINAL
    QList<StartPage::Computer> known, others;
    const QStringList before = Computers::addresses();
    for (const QString &address : before) {
        known.append({address, address, mComputers->state(address)});
    }
    for (const Nearby::Computer &computer : mNearby->computers()) {
        const qsizetype i = before.indexOf(computer.address);
        if (i >= 0) {
            known[i].state = Computers::Open;
        } else {
            others.append({computer.address, computer.name, Computers::Open});
        }
    }
    mStart->showComputers(known, others);
#endif
}

void MainWindow::lookForComputers()
{
#ifdef HAS_TERMINAL
    const bool isHome = !currentTab() && !mLoading;
    mNearby->setLooking(isHome);
    mComputers->setLooking(isHome && isActiveWindow());
    if (isHome) {
        showComputers(); // A connection can have been made or lost
    }
#endif
}

void MainWindow::chooseComputer()
{
#ifdef HAS_TERMINAL
    const QStringList before = Computers::addresses();
    bool ok = false;
    const QString address = QInputDialog::getItem(this, tr("Another Computer"), tr("Its address for SSH, such as name@192.168.1.20 or a "
        "name from ~/.ssh/config.\nVESC Desk has to be open there, with Other Computers turned on at its Home tab."), before, 0, true, &ok).trimmed();
    if (ok && RemoteTab::isAddress(address)) {
        openComputer(address);
    } else if (ok && !address.isEmpty()) {
        warn(this, tr("Another Computer"), tr("%1 is not an address for SSH").arg(address));
    }
#endif
}

void MainWindow::openComputer(const QString &address)
{
#ifdef HAS_TERMINAL
    mComputers->add(address);
    for (Tab *tab : std::as_const(mOpen)) {
        auto *computer = qobject_cast<RemoteTab *>(tab);
        if (computer && computer->title() == address) {
            setCurrent(tab);
            return;
        }
    }
    const QString file = RemoteTab::newState(address);
    if (RemoteTab::addressIn(file).isEmpty()) {
        warn(this, tr("Another Computer"), tr("%1 can not be written").arg(QDir::toNativeSeparators(file)));
        return;
    }
    auto *tab = static_cast<RemoteTab *>(addTab(file));
    setCurrent(tab);
    tab->connectNow(true);
#else
    Q_UNUSED(address)
#endif
}

PageTab *MainWindow::openPage(const QString &file, bool inFront)
{
    const QString path = QFileInfo(file).absoluteFilePath();
    const auto found = std::find_if(mOpen.cbegin(), mOpen.cend(), [&](Tab *tab) {
        const auto *page = qobject_cast<PageTab *>(tab);
        return page && page->path() == path;
    });
    auto *page = qobject_cast<PageTab *>(found == mOpen.cend() ? addTab(PageTab::newState(path)) : *found);
    if (inFront && page) {
        setCurrent(page);
    }
    return page;
}

PageTab *MainWindow::openDescription(const Repo *repo)
{
    PageTab *page = openPage(Workspace::makeDescription(repo), false);
    if (!page->isDescription()) {
        page->setDescription(repo->path(), repo->state().branch);
        page->setMode(PageTab::Both);
    }
    return page;
}

// In the same tab as in a browser, unless another one has it
PageTab *MainWindow::openLink(PageTab *from, const QString &file, const QString &anchor, bool newTab, bool inFront)
{
    const bool isOpen = std::any_of(mOpen.cbegin(), mOpen.cend(), [&](Tab *tab) {
        const auto *page = qobject_cast<PageTab *>(tab);
        return page && page->path() == file;
    });
    if (!newTab && !isOpen) {
        from->go(file, anchor);
        return from;
    }
    PageTab *page = openPage(file, inFront);
    page->showAnchor(anchor);
    return page;
}

void MainWindow::chooseFolder()
{
    const QString folder = askForFolder(this, tr("Add Folder"));
    if (!folder.isEmpty()) {
        openFolders({folder});
    }
}

void MainWindow::chooseFile()
{
    const QString file = QFileDialog::getOpenFileName(this, tr("Open"), settings().value("lastFolder"_L1).toString(),
                                                      tr("Markdown and saved tabs (*.md *.markdown *.vesc_desk)"));
    if (!file.isEmpty()) {
        settings().setValue("lastFolder"_L1, QFileInfo(file).path());
        openFile(file);
    }
}

void MainWindow::saveTabs()
{
    if (mLoading) {
        return;
    }
    QStringList files;
    for (const Tab *tab : std::as_const(mOpen)) {
        files.append(tab->file());
    }
    QSettings saved = settings();
    saved.setValue("tabs"_L1, files);
    saved.setValue("currentTab"_L1, currentTab() ? currentTab()->file() : QString());
}

void MainWindow::saveLookSoon()
{
    if (!mLoading && !mLookTimer.isActive()) {
        mLookTimer.start();
    }
}

// So that it can be started like other programs, also when it is an AppImage or was built here
void MainWindow::addToMenu()
{
    const QString icon = menuIcon();
    const QString path = menuFile();
    QDir().mkpath(QFileInfo(icon).path());
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    bool ok = !programPath().contains(u'\n') && QGuiApplication::windowIcon().pixmap(256).save(icon) && file.open(QIODevice::WriteOnly);
    if (ok) {
        file.write(u"[Desktop Entry]\nType=Application\nName=%1\nComment=Shows the changes in git repositories while they "
                   "are made\n%2\nIcon=%3\nTerminal=false\nCategories=Development;RevisionControl;\n"
                   "StartupWMClass=vesc_desk\nMimeType=text/markdown;\n"_s.arg(QStringLiteral(APP_NAME), menuCommand(), icon).toUtf8());
        ok = file.flush();
    }
    if (!ok) {
        warn(this, tr("Application Menu"), tr("%1 could not be written.").arg(path));
        return;
    }
    QProcess::execute(u"update-desktop-database"_s, {QFileInfo(path).path()}); // Not every desktop has or needs it
    const bool isWanted = confirm(this, tr("Application Menu"), tr("%1 is in the application menu now. Do this again if "
        "you move the program.\n\nShould Markdown files open with it from now on, such as from the file manager?")
        .arg(QStringLiteral(APP_NAME)));
    if (isWanted && QProcess::execute(u"xdg-mime"_s, {u"default"_s, u"vesc_desk.desktop"_s, u"text/markdown"_s}) != 0) {
        warn(this, tr("Markdown"), tr("That did not work here. You can choose it in the file manager, where you "
                             "select with which program a file opens."));
    }
    updateMenuEntry();
}

void MainWindow::removeFromMenu()
{
    if (!QFile::remove(menuFile())) {
        warn(this, tr("Application Menu"), tr("%1 could not be removed.").arg(menuFile()));
        return;
    }
    QFile::remove(menuIcon());

    // Nothing takes back what xdg-mime wrote. Only the line for Markdown is changed, when it is this program.
    QFile defaults(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/mimeapps.list"_s);
    if (defaults.open(QIODevice::ReadOnly)) {
        const QByteArray before = defaults.readAll();
        QList<QByteArray> lines = before.split('\n');
        lines.removeIf([](const QByteArray &line) { return line.startsWith("text/markdown=") && line.trimmed().endsWith("=vesc_desk.desktop"); });
        for (QByteArray &line : lines) {
            if (line.startsWith("text/markdown=")) {
                line.replace("=vesc_desk.desktop;", "=").replace(";vesc_desk.desktop;", ";");
            }
        }
        const QByteArray after = lines.join('\n');
        QSaveFile file(defaults.fileName());
        if (after != before && (!file.open(QIODevice::WriteOnly) || file.write(after) != after.size() || !file.commit())) {
            warn(this, tr("Application Menu"), tr("%1 could not be written.").arg(file.fileName()));
        }
    }
    QProcess::execute(u"update-desktop-database"_s, {QFileInfo(menuFile()).path()});
    updateMenuEntry();
    showMessage(this, QMessageBox::Information, tr("Application Menu"), tr("%1 is not in the application menu any more, and Markdown files open with "
        "another program. The program itself and your tabs are still there.").arg(QStringLiteral(APP_NAME)));
}

void MainWindow::updateMenuEntry()
{
    if (mMenuEntry) {
        mMenuEntry->setText(isInMenu() ? tr("Remove from the Application Menu") : tr("Add to the Application Menu…"));
        mMenuEntry->setToolTip(isInMenu() ? tr("%1 is not listed with the other programs of the computer then, and does not open Markdown files "
                                               "from the file manager. The program itself and your tabs stay.").arg(QStringLiteral(APP_NAME))
                                          : tr("Lists %1 with the other programs of the computer, so that it can be started from there. "
                                               "It then asks if Markdown files should open with it too.").arg(QStringLiteral(APP_NAME)));
    }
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

void MainWindow::checkProgram()
{
    // Not while it is still being written
    const QDateTime time = QFileInfo(programPath()).lastModified();
    if (time.isValid() && time != mProgramTime && time.secsTo(QDateTime::currentDateTime()) >= 2) {
        mUpdates->offerRestart();
    }
}

void MainWindow::restart()
{
    // Do not close this one when the new one does not even start
    QProcess test;
    test.start(programPath(), {u"--version"_s});
    if (!test.waitForFinished(5000) || test.exitStatus() != QProcess::NormalExit || test.exitCode() != 0) {
        warn(this, tr("Restart"), tr("%1 does not start now. Maybe it is still being built.").arg(programPath()));
        return;
    }
    const QList<Tab *> open = mOpen; // Some can be closed while a question is shown
    if (!std::all_of(open.cbegin(), open.cend(), [this](Tab *tab) {
            auto *workspace = mOpen.contains(tab) ? qobject_cast<Workspace *>(tab) : nullptr;
            return workspace ? workspace->mayRestart() : !mOpen.contains(tab) || tab->mayEnd();
        })) {
        return;
    }
    mWantsRestart = true;
    for (Workspace *workspace : workspaces()) {
        workspace->agents()->sayRestart();
    }
    close();
}

void MainWindow::saveLook()
{
    settings().setValue("geometry"_L1, saveGeometry());
    setZoomWanted(mZoom);
}

void MainWindow::zoom(int steps)
{
    mZoom = steps == 0 ? 1 : std::clamp(std::round(mZoom * 10 + steps) / 10, smallestZoom, largestZoom);
    if (mZoom != textZoom()) {
        mZoomTimer.start(0);
    }
}

bool MainWindow::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::Wheel) {
        const auto *wheel = static_cast<QWheelEvent *>(event);
        if (wheel->modifiers() == Qt::ControlModifier) {
            const QWidget *below = childAt(mapFromGlobal(wheel->globalPosition()).toPoint());
            if (below && qobject_cast<PdfPages *>(below->parent())) {
                return false; // Which has a zoom of its own
            }
            constexpr int step = 120; // Touchpads and some mice send less at a time
            mWheel += wheel->angleDelta().y();
            if (const int steps = mWheel / step) {
                mWheel -= steps * step;
                zoom(steps);
            }
            return true;
        }
        mWheel = 0;
    }
    return QMainWindow::eventFilter(object, event);
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
#ifdef HAS_TERMINAL
    if (event->type() == QEvent::ActivationChange) {
        lookForComputers();
    }
#endif
    if (event->type() == QEvent::WindowStateChange) {
        updatePaused();
    } else if (event->type() == QEvent::ActivationChange && isActiveWindow() && !mLoading
               && mSinceRefresh.elapsed() > refreshWhenActiveMs) {
        checkProgram();
        mSinceRefresh.start();
        for (Tab *tab : std::as_const(mOpen)) {
            tab->refresh();
        }
    }
}

void MainWindow::updatePaused()
{
    bool isShown = !isMinimized();
#ifdef HAS_TERMINAL
    isShown = isShown || !mHost->names().isEmpty(); // On another computer
#endif
    for (Tab *tab : std::as_const(mOpen)) {
        tab->setPaused(!isShown);
    }
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    QMainWindow::moveEvent(event);
    saveLookSoon();
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    saveLookSoon();
}

// Programs that run in terminals end with the window
bool MainWindow::mayEnd()
{
    const QList<Tab *> tabs = mOpen; // Agents can open others while a question is shown, and the user can close one
    if (!std::all_of(tabs.cbegin(), tabs.cend(), [this](Tab *tab) { return !mOpen.contains(tab) || tab->mayEnd(); })) {
        return false;
    }
#ifdef HAS_TERMINAL
    const QStringList windows = mHost->windows();
    return windows.isEmpty() || confirm(this, tr("Windows of Programs"), tr("Still open: %1.\nThey were opened from another computer and end too, and what is not saved "
                                                                            "in them is lost. Go on?").arg(windows.join(", "_L1)));
#else
    return true;
#endif
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!mWantsRestart && !mayEnd()) {
        event->ignore();
        return;
    }
    saveLook();
    for (Tab *tab : std::as_const(mOpen)) {
        tab->saveAll();
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    if (!urls.isEmpty() && urls.first().isLocalFile()) {
        event->setDropAction(Qt::LinkAction); // Never move what is dropped
        event->accept();
    }
}

// Folders are added to the tab in front, or get a new one from Home
void MainWindow::dropEvent(QDropEvent *event)
{
    QStringList folders;
    const QList<QUrl> urls = event->mimeData()->urls();
    event->setDropAction(Qt::LinkAction);
    event->accept();
    Workspace *workspace = current();
    for (const QUrl &url : urls) {
        const QFileInfo info(url.toLocalFile());
        if (info.suffix() == "vesc_desk"_L1 || (info.isFile() && isMarkdown(info.filePath()))) {
            openFile(info.filePath());
        } else {
            folders.append(info.isDir() ? info.filePath() : info.path());
        }
    }
    if (!folders.isEmpty()) {
        if (workspace) {
            workspace->addFolders(folders);
        } else {
            openFolders(folders);
        }
    }
}
