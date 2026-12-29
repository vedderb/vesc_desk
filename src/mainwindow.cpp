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
#include "actionlog.h"
#include "agentclient.h"
#include "config.h"
#include "reposet.h"
#include "startpage.h"
#include "theme.h"
#include "version.h"
#include "workspace.h"
#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr int programMs = 20000;
constexpr int saveMs = 1000;
constexpr int refreshWhenActiveMs = 10000;

QSettings settings()
{
    return QSettings(settingsFile(), QSettings::IniFormat);
}
} // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), mProgramTime(QFileInfo(programPath()).lastModified())
{
    setWindowTitle(QStringLiteral(APP_NAME));
    setAcceptDrops(true);
    ActionLog::start();

    auto *menu = new QToolButton;
    menu->setText(tr("☰"));
    menu->setToolTip(tr("Menu, with all shortcuts"));
    menu->setPopupMode(QToolButton::InstantPopup);
    mMenu = new QMenu(this);
    menu->setMenu(mMenu);
    mTabs = new QTabBar;
    mTabs->setObjectName(u"workspaces"_s);
    mTabs->setDrawBase(false);
    mTabs->setExpanding(false);
    mTabs->setTabsClosable(true);
    mTabs->setFocusPolicy(Qt::NoFocus);
    mTabs->setElideMode(Qt::ElideRight);
    mTabs->addTab(tr("Home"));
    mTabs->setTabToolTip(0, tr("Open repositories (Ctrl+T)"));
    for (const QTabBar::ButtonPosition side : {QTabBar::LeftSide, QTabBar::RightSide}) {
        if (QWidget *button = mTabs->tabButton(0, side)) {
            button->hide();
            mTabs->setTabButton(0, side, nullptr); // It can not be closed
        }
    }

    mRestartBar = new QWidget;
    auto *restartLayout = new QHBoxLayout(mRestartBar);
    restartLayout->setContentsMargins(6, 0, 4, 0);
    mRestartBar->setObjectName(u"newer"_s);
    mRestartBar->setAttribute(Qt::WA_StyledBackground);
    auto *newer = new QLabel(tr("There is a newer %1").arg(QStringLiteral(APP_NAME)));
    newer->setToolTip(tr("The program was built or downloaded again since this window was opened"));
    auto *restartButton = new QPushButton(tr("Restart"));
    restartButton->setToolTip(tr("Everything that is open is there again after it"));
    restartLayout->addWidget(newer);
    restartLayout->addWidget(restartButton);
    mRestartBar->hide();

    mStart = new StartPage;
    mPages = new QStackedWidget;
    mPages->addWidget(mStart);

    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 0, 0, 0);
    bar->setSpacing(4);
    bar->addWidget(menu);
    bar->addWidget(mTabs, 1);
    bar->addWidget(mRestartBar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(mPages, 1);
    setCentralWidget(central);
    makeMenu();

    connect(restartButton, &QPushButton::clicked, this, &MainWindow::restart);
    connect(mTabs, &QTabBar::currentChanged, this, &MainWindow::tabChanged);
    connect(mTabs, &QTabBar::tabCloseRequested, this, &MainWindow::closeTab);
    connect(mStart, &StartPage::addWanted, this, &MainWindow::chooseFolder);
    connect(mStart, &StartPage::openWanted, this, &MainWindow::chooseFile);
    connect(mStart, &StartPage::chosen, this, &MainWindow::openFile);
    connect(mStart, &StartPage::folderChosen, this, [](const QString &folder) { settings().setValue("workingFolder"_L1, folder); });
    connect(&mProgramTimer, &QTimer::timeout, this, &MainWindow::checkProgram);
    mProgramTimer.setTimerType(Qt::VeryCoarseTimer);
    mProgramTimer.start(programMs);
    mGeometryTimer.setSingleShot(true);
    mGeometryTimer.setInterval(saveMs);
    connect(&mGeometryTimer, &QTimer::timeout, this, [this]() { settings().setValue("geometry"_L1, saveGeometry()); });

    const QSettings saved(settingsFile(), QSettings::IniFormat);
    resize(1200, 750);
    restoreGeometry(saved.value("geometry"_L1).toByteArray());
    const QStringList files = saved.value("tabs"_L1).toStringList();
    const QString front = saved.value("currentTab"_L1).toString();
    for (const QString &file : files) {
        if (QFileInfo::exists(file)) {
            Workspace *workspace = addTab(file);
            if (file == front) {
                setCurrent(workspace);
            }
        }
    }
    mLoading = false;
    mStart->setFolder(saved.value("workingFolder"_L1).toString());
    mSinceRefresh.start();
}

MainWindow::~MainWindow()
{
    mLoading = true; // The tabs stay in the settings
    qDeleteAll(mWorkspaces);
}

void MainWindow::makeMenu()
{
    auto add = [this](const QString &text, const QKeySequence &keys, auto function) {
        auto *action = new QAction(text, this);
        action->setShortcut(keys);
        connect(action, &QAction::triggered, this, [text]() { ActionLog::add(u"command"_s, {{u"name"_s, text}}); });
        connect(action, &QAction::triggered, this, function);
        addAction(action);
        mActions.append(action);
        return action;
    };
    add(tr("Home"), Qt::CTRL | Qt::Key_T, [this]() { mTabs->setCurrentIndex(0); });
    add(tr("Next Tab"), Qt::CTRL | Qt::Key_PageDown, [this]() { mTabs->setCurrentIndex((mTabs->currentIndex() + 1) % mTabs->count()); });
    add(tr("Previous Tab"), Qt::CTRL | Qt::Key_PageUp, [this]() {
        mTabs->setCurrentIndex((mTabs->currentIndex() + mTabs->count() - 1) % mTabs->count());
    });
    auto *separator = new QAction(this);
    separator->setSeparator(true);
    mActions.append(separator);
#ifdef Q_OS_LINUX
    add(tr("Add to the Application Menu"), QKeySequence(), [this]() { addToMenu(); });
#endif
    QAction *light = add(tr("Light Colors"), QKeySequence(), [this](bool on) {
        setLightWanted(on);
        applyTheme(on);
        for (Workspace *workspace : std::as_const(mWorkspaces)) {
            workspace->colorsChanged();
            updateTab(workspace);
        }
    });
    light->setCheckable(true);
    light->setChecked(!colors().dark);
    add(tr("Restart"), QKeySequence(), [this]() { restart(); });
    add(QStringLiteral(APP_NAME) + u' ' + QString::fromLatin1(buildVersion()), QKeySequence(), []() {})->setEnabled(false);

    connect(mMenu, &QMenu::aboutToShow, this, [this]() {
        mMenu->clear();
        if (const Workspace *workspace = current()) {
            mMenu->addActions(workspace->menuActions());
            mMenu->addSeparator();
        }
        mMenu->addActions(mActions);
    });
}

Workspace *MainWindow::current() const
{
    const int index = mTabs->currentIndex() - 1;
    return index >= 0 && index < mWorkspaces.size() ? mWorkspaces[index] : nullptr;
}

void MainWindow::setCurrent(Workspace *workspace)
{
    mTabs->setCurrentIndex(int(mWorkspaces.indexOf(workspace)) + 1);
}

Workspace *MainWindow::workspaceFor(const QString &id, const QString &folder) const
{
    QList<Workspace *> list = mWorkspaces;
    if (Workspace *first = current()) {
        list.removeOne(first);
        list.prepend(first);
    }
    for (Workspace *workspace : std::as_const(list)) {
        if (!id.isEmpty()) {
            if (tabIdFor(workspace->stateFile()) == id) {
                return workspace;
            }
            continue;
        }
        for (const Repo *repo : workspace->model()->repos()) {
            if (folder == repo->path() || folder.startsWith(repo->path() + u'/')) {
                return workspace;
            }
        }
    }
    return id.isEmpty() ? list.value(0) : nullptr;
}

Workspace *MainWindow::addTab(const QString &stateFile)
{
    auto *workspace = new Workspace(stateFile);
    mWorkspaces.append(workspace);
    mPages->addWidget(workspace);
    mTabs->addTab(QString());
    updateTab(workspace);
    connect(workspace, &Workspace::titleChanged, this, [this, workspace]() { updateTab(workspace); });
    connect(workspace, &Workspace::attention, this, [this, workspace](bool places) {
        // The user can be busy in another tab, and otherwise this is what they asked an agent for
        if (places && !isActiveWindow()) {
            setCurrent(workspace);
        } else if (workspace != current()) {
            mMarked.insert(workspace);
            updateTab(workspace);
        }
        if (!isActiveWindow()) {
            QApplication::alert(this);
        }
    });
    saveTabs();
    return workspace;
}

void MainWindow::updateTab(Workspace *workspace)
{
    const int index = int(mWorkspaces.indexOf(workspace)) + 1;
    if (index == 0) {
        return;
    }
    const bool marked = mMarked.contains(workspace);
    mTabs->setTabText(index, (marked ? u"● "_s : QString()) + workspace->title().replace(u'&', "&&"_L1));
    mTabs->setTabTextColor(index, marked ? colors().noteLine : QColor());
    mTabs->setTabToolTip(index, marked ? tr("An agent has something for you here") : QDir::toNativeSeparators(workspace->place()));
    if (workspace == current()) {
        setWindowTitle(workspace->title() + u" – "_s + QStringLiteral(APP_NAME));
    }
}

void MainWindow::tabChanged()
{
    Workspace *workspace = current();
    mPages->setCurrentWidget(workspace ? static_cast<QWidget *>(workspace) : mStart);
    if (workspace) {
        mMarked.remove(workspace);
        updateTab(workspace);
    } else {
        setWindowTitle(QStringLiteral(APP_NAME));
        mStart->find();
    }
    if (!mLoading) {
        ActionLog::add(u"tab"_s, {{u"title"_s, workspace ? workspace->title() : u"Home"_s}});
    }
    saveTabs();
}

void MainWindow::closeTab(int index)
{
    if (index < 1 || index > mWorkspaces.size()) {
        return;
    }
    Workspace *workspace = mWorkspaces.takeAt(index - 1);
    mMarked.remove(workspace);
    workspace->saveAll();
    mPages->removeWidget(workspace);
    mTabs->removeTab(index);
    delete workspace;
    tabChanged();
}

void MainWindow::open(const QStringList &paths)
{
    // From the command line, so there is no question about more of them
    QStringList folders;
    for (const QString &path : paths) {
        QFileInfo(path).isDir() ? folders.append(QFileInfo(path).absoluteFilePath()) : openFile(path);
    }
    if (!folders.isEmpty()) {
        openFolders(folders, false);
    }
}

void MainWindow::openFolders(const QStringList &folders, bool offerMore)
{
    const QString file = stateFileFor(folders.join(u'+'));
    const auto found = std::find_if(mWorkspaces.cbegin(), mWorkspaces.cend(), [&](const Workspace *one) {
        return one->stateFile() == file;
    });
    Workspace *workspace = found != mWorkspaces.cend() ? *found : nullptr;
    if (!workspace) {
        QStringList names;
        for (const QString &folder : folders) {
            names.append(QFileInfo(folder).fileName());
        }
        QSettings state(file, QSettings::IniFormat);
        state.setValue("title"_L1, names.join(", "_L1));
        state.sync();
        workspace = addTab(file);
    }
    setCurrent(workspace);
    if (workspace->model()->repos().isEmpty()) {
        workspace->addFolders(folders, offerMore);
    }
}

void MainWindow::openFile(const QString &path)
{
    const bool isSet = path.endsWith(".md"_L1, Qt::CaseInsensitive);
    if (isSet && readRepoSet(path).repos.isEmpty()) {
        QMessageBox::information(this, tr("Open"), tr("There are no repositories in %1. Each one is a list item with a link to "
                                 "its folder, such as\n\n- [firmware](../firmware): What it is").arg(QFileInfo(path).fileName()));
        return;
    }
    const QString file = stateFileFor(path);
    for (Workspace *workspace : std::as_const(mWorkspaces)) {
        if (workspace->stateFile() == file) {
            setCurrent(workspace);
            workspace->readSet(true);
            return;
        }
    }
    if (isSet) {
        QSettings state(file, QSettings::IniFormat);
        state.setValue("set"_L1, QFileInfo(path).absoluteFilePath());
        state.setValue("openAll"_L1, true);
    }
    setCurrent(addTab(file));
}

void MainWindow::chooseFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Add Folder"), settings().value("lastFolder"_L1).toString());
    if (!folder.isEmpty()) {
        settings().setValue("lastFolder"_L1, QFileInfo(folder).path());
        openFolders({folder});
    }
}

void MainWindow::chooseFile()
{
    const QString file = QFileDialog::getOpenFileName(this, tr("Open"), settings().value("lastFolder"_L1).toString(),
                                                      tr("Repository sets and saved tabs (*.md *.repowatch)"));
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
    for (const Workspace *workspace : std::as_const(mWorkspaces)) {
        files.append(workspace->stateFile());
    }
    QSettings saved(settingsFile(), QSettings::IniFormat);
    saved.setValue("tabs"_L1, files);
    saved.setValue("currentTab"_L1, current() ? current()->stateFile() : QString());
}

void MainWindow::saveGeometrySoon()
{
    if (!mLoading && !mGeometryTimer.isActive()) {
        mGeometryTimer.start();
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
    for (Workspace *workspace : std::as_const(mWorkspaces)) {
        workspace->agents()->sayRestart();
    }
    close();
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        for (Workspace *workspace : std::as_const(mWorkspaces)) {
            workspace->setPaused(isMinimized());
        }
    } else if (event->type() == QEvent::ActivationChange && isActiveWindow() && !mLoading
               && mSinceRefresh.elapsed() > refreshWhenActiveMs) {
        checkProgram();
        mSinceRefresh.start();
        for (Workspace *workspace : std::as_const(mWorkspaces)) {
            workspace->refresh();
        }
    }
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    QMainWindow::moveEvent(event);
    saveGeometrySoon();
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    saveGeometrySoon();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    settings().setValue("geometry"_L1, saveGeometry());
    for (Workspace *workspace : std::as_const(mWorkspaces)) {
        workspace->saveAll();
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
        if (info.suffix() == "repowatch"_L1 || (info.suffix() == "md"_L1 && !readRepoSet(info.filePath()).repos.isEmpty())) {
            openFile(info.filePath());
        } else {
            folders.append(info.isDir() ? info.filePath() : info.path());
        }
    }
    if (!folders.isEmpty()) {
        workspace ? workspace->addFolders(folders) : openFolders(folders);
    }
}
