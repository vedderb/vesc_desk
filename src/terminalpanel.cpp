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

#include "terminalpanel.h"
#include "agentchat.h"
#include "keptterminals.h"
#include "location.h"
#include "dialogs.h"
#include "filelink.h"
#include "menus.h"
#include "repo.h"
#include "repomodel.h"
#include "shell.h"
#include "symbols.h"
#include "tabbar.h"
#include "terminal.h"
#include "terminalhelp.h"
#include "theme.h"
#include "tools.h"
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QSettings>
#include <QShortcut>
#include <QStackedWidget>
#include <QToolButton>
#include <QThread>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace {

constexpr int programMs = 1000;

constexpr int agentStartMs = 30000;
constexpr int agentGoneMs = 3000;
constexpr int quietMs = 200;
constexpr int shellStartMs = 1000;
constexpr int longestCommand = 1000;

// What the user reads has to be what runs, and nothing can press a key
QString problemWith(const QString &command)
{
    const QList<uint> characters = command.toUcs4();
    if (command.trimmed().isEmpty()) {
        return u"There is no command"_s;
    } else if (characters.size() > longestCommand) {
        return u"The command is longer than %1 characters. Write a script that the user can read, and give the command for it."_s.arg(longestCommand);
    }
    const auto wrong = std::find_if(characters.cbegin(), characters.cend(), isInvisible);
    return wrong == characters.cend() ? QString()
           : u"The command has the character U+%1, which is not allowed. It has to be one line of visible text."_s
             .arg(QString::number(*wrong, 16).toUpper(), 4, QChar(u'0'));
}

} // namespace

TerminalPanel::TerminalPanel(const RepoModel *model, QWidget *parent) : LowerPanel(parent), mModel(model)
{
    mSummary = new QLabel;
    mSummary->setObjectName(u"hint"_s);
    mSummary->setTextFormat(Qt::PlainText);
    mSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // The window can be narrower than it
    mTabs = new TabBar;
    mTabs->setTabsClosable(true);
    mTabs->setMovable(true);
    mTabs->setDrawBase(false);
    mTabs->setExpanding(false);
    mTabs->setIconSize(QSize(10, 10));
    mTabs->setFocusPolicy(Qt::NoFocus);
    mAdd = new QToolButton;
    mAdd->setText(u"+"_s);
    mAdd->setToolTip(tr("Another terminal in the folder of this one (Ctrl+Shift+T)"));
    mAgent = new QToolButton;
    mAgent->setIcon(symbolIcon(u"agent"_s));
    mAgent->setAccessibleName(tr("Start an Agent"));
    mAgent->setToolTip(tr("Start Claude or Codex in the folder of this terminal, here or in a chat. It knows how to show you things in this window, and Agents is turned on for it."));
    mHelp = TerminalHelp::makeButton();
    mReset = new QToolButton;
    mReset->setText(tr("One per Repository"));
    mReset->setToolTip(tr("Close the other terminals, so that each repository has one. Chats stay as they are."));

    bar()->addWidget(mTabs);
    bar()->addWidget(mAdd);
    bar()->addWidget(mAgent);
    bar()->addWidget(mHelp);
    bar()->addWidget(mSummary, 1);
    bar()->addStretch();
    bar()->addWidget(keepWidth(mReset));

    connect(button(), &QToolButton::clicked, this, [this]() { setOpen(!isOpen()); });
    connect(this, &LowerPanel::resized, this, &TerminalPanel::changed);
    connect(this, &LowerPanel::draggedAway, this, [this]() { setOpen(false); });
    connect(mAdd, &QToolButton::clicked, this, &TerminalPanel::addBeside);
    connect(mAgent, &QToolButton::clicked, this, &TerminalPanel::showAgents);
    connect(mReset, &QToolButton::clicked, this, &TerminalPanel::reset);
    connect(mTabs, &QTabBar::currentChanged, this, &TerminalPanel::currentChanged);
    connect(mTabs, &QTabBar::tabBarClicked, this, [this]() {
        if (stack()->currentWidget()) {
            stack()->currentWidget()->setFocus();
        }
    });
    auto close = [this](int index) {
        if (index < 0 || index >= mPages.size()) {
            return;
        }
        const Terminal *terminal = mPages[index].terminal; // It can be at another place, or gone, when the user has answered
        const QString program = programIn(mPages[index]);
        if (program.isEmpty() || confirm(this, tr("Close the Terminal"), tr("%1 is still running in it. End it?").arg(program))) {
            remove(find(terminal));
        }
    };
    connect(mTabs, &QTabBar::tabCloseRequested, this, close);
    connect(mTabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        mPages.move(from, to);
        emit changed();
    });
    connect(new QShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_T, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated,
            this, &TerminalPanel::addBeside);
    connect(new QShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_W, stack(), nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated,
            this, [this, close]() { close(mTabs->currentIndex()); }); // Not while the user writes in a chat beside them

    mTimer.setInterval(programMs);
    mTimer.setTimerType(Qt::VeryCoarseTimer);
    connect(&mTimer, &QTimer::timeout, this, &TerminalPanel::updatePages);
    updatePages();
}

TerminalPanel::~TerminalPanel()
{
    for (const Page &page : std::as_const(mPages)) { // All of them end at the same time
        page.shell->close();
    }
    for (const Page &page : std::as_const(mPages)) {
        delete page.shell; // Nothing comes from it while the terminals are removed
    }
}

// ---- The tabs ----

QString TerminalPanel::folderOf(const Page &page) const
{
    const QString folder = page.shell->isStarted() ? page.shell->folder() : QString();
    return !folder.isEmpty() ? folder : page.folder.isEmpty() ? QDir::homePath() : page.folder;
}

int TerminalPanel::find(const QWidget *terminal) const
{
    for (int i = 0; i < mPages.size(); i++) {
        if (mPages[i].terminal == terminal) {
            return i;
        }
    }
    return -1;
}

Shell *TerminalPanel::makeShell(Terminal *terminal, const QProcessEnvironment &environment)
{
    auto *shell = new Shell(this);
    shell->setTab(mTab);
    shell->setEnvironment(environment);
    terminal->setIsInShell([shell]() { return shell->isInFront(); });
    connect(shell, &Shell::received, terminal, &Terminal::receive);
    connect(terminal, &Terminal::typed, shell, &Shell::write);
    connect(terminal, &Terminal::cellsChanged, shell, &Shell::setSize);
    connect(shell, &Shell::ended, this, [this, terminal, shell]() {
        const int index = find(terminal);
        if (index >= 0 && mPages[index].shell == shell) { // It can have a new one by then
            remove(index);
        }
    }, Qt::QueuedConnection);
    return shell;
}

bool TerminalPanel::isIdle(const Terminal *terminal) const
{
    const int index = find(terminal);
    return index >= 0 && mPages[index].shell->isIdle() && mPages[index].writtenBy.isEmpty() && mPages[index].toRun.isEmpty()
           && (mPages[index].session.agent.isEmpty() || mPages[index].resuming.hasExpired());
}

QString TerminalPanel::runningIn(const Terminal *terminal) const
{
    const int index = find(terminal);
    const QString inFront = index < 0 ? QString() : programIn(mPages[index]);
    return index < 0 || !inFront.isEmpty() ? inFront : mPages[index].shell->inBackground();
}

void TerminalPanel::renew(const Terminal *terminal, const QProcessEnvironment &environment)
{
    const int index = find(terminal);
    if (index < 0) {
        return;
    }
    Page &page = mPages[index];
    const QString folder = folderOf(page);
    delete page.shell;
    page.terminal->reset();
    page = Page{page.terminal, makeShell(page.terminal, environment), page.repo, folder, QString()};
    start(index);
    updatePages();
    emit changed();
}

void TerminalPanel::add(const QString &repo, const QString &folder, int at, const QProcessEnvironment &environment)
{
    const int index = at < 0 ? int(mPages.size()) : at;
    auto *terminal = new Terminal;
    Shell *shell = makeShell(terminal, environment);
    connect(terminal, &Terminal::linkClicked, this, [this, terminal](const QString &link) {
        openLink(terminal, link);
    });
    connect(terminal, &Terminal::nextWanted, this, [this](int step) {
        mTabs->setCurrentIndex((mTabs->currentIndex() + step + mTabs->count()) % mTabs->count());
    });
    connect(terminal, &Terminal::used, this, [this, terminal]() { noticeUse(terminal); });
    // Agents use it when they are done or want something
    connect(terminal, &Terminal::bell, this, [this, terminal]() { point(terminal); });
    stack()->addWidget(terminal);
    mPages.insert(index, {terminal, shell, repo, folder, QString()});
    mTabs->insertTab(index, QString()); // Selects the first one
    updatePages();
    currentChanged();
}

void TerminalPanel::noticeUse(const Terminal *terminal)
{
    const int index = find(terminal);
    if (index < 0) {
        return; // It is being removed
    }
    Page &page = mPages[index];
    page.isUsed = true;
    page.isTyped = true;
    if (!page.writtenBy.isEmpty()) {
        page.writtenBy.clear();
        updatePages();
    }
}

void TerminalPanel::noticeShown(const Terminal *terminal)
{
    const int index = find(terminal);
    if (index >= 0) {
        mPages[index].isUsed = true; // So no agent writes in it
    }
}

QList<TerminalPanel::Shared> TerminalPanel::shared() const
{
    QList<Shared> list;
    for (int i = 0; i < mPages.size(); i++) {
        list.append({mPages[i].terminal, mPages[i].shell, mTabs->tabText(i).replace("&&"_L1, "&"_L1), mPages[i].program, mPages[i].writtenBy,
                     mTabs->tabData(i).value<QColor>()});
    }
    return list;
}

void TerminalPanel::startShared(Terminal *terminal, const QProcessEnvironment &environment)
{
    const int index = find(terminal);
    if (index >= 0 && !mPages[index].shell->isStarted()) {
        mPages[index].shell->setEnvironment(environment);
        start(index);
    }
}

Terminal *TerminalPanel::addShared(const Terminal *terminal, const QProcessEnvironment &environment)
{
    const int index = find(terminal);
    if (index < 0) {
        return nullptr;
    }
    const Page page = mPages[index];
    add(page.repo, folderOf(page), index + 1, environment);
    emit changed();
    return mPages[index + 1].terminal;
}

void TerminalPanel::closeShared(const Terminal *terminal, const QString &program)
{
    const int index = find(terminal);
    const QString now = index < 0 ? QString() : programIn(mPages[index]);
    if (now.isEmpty() || now == program) {
        remove(index);
    }
}

void TerminalPanel::moveShared(const Terminal *terminal, const Terminal *before)
{
    const int from = find(terminal), to = before ? find(before) : int(mPages.size());
    if (from >= 0 && to >= 0) {
        mTabs->moveTab(from, from < to ? to - 1 : to); // Moves the page too
    }
}

Terminal *TerminalPanel::sharedFor(const QString &repo, const QProcessEnvironment &environment)
{
    if (mPages.isEmpty()) {
        reset();
    }
    const auto found = std::find_if(mPages.cbegin(), mPages.cend(), [&](const Page &page) { return repo.isEmpty() || page.repo == repo; });
    if (found != mPages.cend()) {
        return found->terminal;
    }
    return addIn(repo, repo, environment);
}

Terminal *TerminalPanel::addIn(const QString &repo, const QString &folder, const QProcessEnvironment &environment)
{
    add(repo, folder, -1, environment);
    emit changed();
    return mPages.last().terminal;
}

FileLink TerminalPanel::find(const Terminal *terminal, const QString &link) const
{
    const Page page = mPages.value(find(terminal));
    return page.terminal ? FileLink::find(link, {folderOf(page), page.repo}) : FileLink(); // Compilers name files from other folders too
}

void TerminalPanel::point(const Terminal *terminal)
{
    if (!isOpen()) {
        setStyleProperty(button(), "marked", true);
    }
    if (find(terminal) >= 0 && (!isOpen() || stack()->currentWidget() != terminal)) {
        mTabs->setTabTextColor(find(terminal), colors().accentText);
    }
}

void TerminalPanel::addBeside()
{
    const Page page = mPages.value(mTabs->currentIndex());
    if (page.terminal) {
        add(page.repo, folderOf(page), mTabs->currentIndex() + 1);
        mTabs->setCurrentIndex(mTabs->currentIndex() + 1);
        stack()->currentWidget()->setFocus();
        emit changed();
    } else {
        reset();
    }
}

void TerminalPanel::remove(int index)
{
    if (index < 0 || index >= mPages.size()) {
        return;
    }
    const bool hadFocus = mPages[index].terminal->hasFocus();
    const Page page = mPages.takeAt(index);
    delete page.shell;
    stack()->removeWidget(page.terminal);
    page.terminal->deleteLater(); // It can be what asked for this
    mTabs->removeTab(index);
    updatePages();
    if (mPages.isEmpty()) {
        setOpen(false);
    } else {
        currentChanged();
        if (hadFocus && !mPages[mTabs->currentIndex()].writtenBy.isEmpty()) {
            emit closed(); // The next Enter must not run what an agent wrote
        } else if (hadFocus) {
            stack()->currentWidget()->setFocus();
        }
    }
    emit changed();
}

void TerminalPanel::addRepo(const Repo *repo)
{
    add(repo->path(), repo->path());
    emit changed();
}

void TerminalPanel::removeRepo(const Repo *repo)
{
    for (int i = int(mPages.size()) - 1; i >= 0; i--) {
        if (mPages[i].repo == repo->path() && mPages[i].shell->isInFront()) {
            remove(i);
        }
    }
}

bool TerminalPanel::isOnePerRepo() const
{
    QStringList repos, pages;
    for (const Repo *repo : mModel->repos()) {
        repos.append(repo->path());
    }
    for (const Page &page : mPages) {
        pages.append(page.repo);
    }
    repos.sort();
    pages.sort();
    return repos == pages;
}

void TerminalPanel::reset()
{
    QString running = closeOthers(QString());
    while (!running.isEmpty() && confirm(this, tr("One per Repository"), tr("This also ends what runs in the others: %1. Go on?").arg(running))) {
        running = closeOthers(running); // Something else can have been started before the user answered
    }
}

QString TerminalPanel::closeOthers(const QString &known, const std::function<bool(const Shell *shell)> &isGood)
{
    QHash<QString, const Page *> kept; // The first one of each repository stays as it is
    for (const Page &page : std::as_const(mPages)) {
        const Page *before = kept.value(page.repo);
        if (!before || (isGood && isGood(page.shell) && !isGood(before->shell))) {
            kept[page.repo] = &page;
        }
    }
    const QList<Repo *> repos = mModel->repos();
    QList<const QWidget *> others;
    QStringList running;
    for (const Page &page : std::as_const(mPages)) {
        const bool isIn = std::any_of(repos.cbegin(), repos.cend(), [&](const Repo *repo) { return repo->path() == page.repo; });
        const bool isKept = isIn && kept.value(page.repo) == &page;
        if (!isKept) {
            others.append(page.terminal);
        }
        const QString program = runningIn(page.terminal);
        if (!program.isEmpty() && (!isKept || (isGood && !isGood(page.shell)))) {
            running.append(program);
        }
    }
    const QString now = running.join(u", "_s);
    if (!now.isEmpty() && now != known) {
        return now;
    }
    for (const Repo *repo : repos) {
        if (!kept.contains(repo->path())) {
            add(repo->path(), repo->path());
        }
    }
    for (const QWidget *widget : std::as_const(others)) {
        remove(find(widget));
    }
    // In the order of the list
    int to = 0;
    for (const Repo *repo : mModel->repos()) {
        for (int i = to; i < mPages.size(); i++) {
            if (mPages[i].repo == repo->path()) {
                mTabs->moveTab(i, to++); // Moves the page too
                break;
            }
        }
    }
    emit changed();
    return QString();
}

void TerminalPanel::start(int index)
{
    Page &page = mPages[index];
    const bool isNew = !page.shell->isStarted();
    const QString command = page.toRun.isEmpty() ? resumeCommand(page.session) : page.toRun;
    if (isNew && !page.shell->start(page.folder, page.terminal->cells())) {
        page.terminal->receive(tr("The shell does not start: %1").arg(page.shell->error()).toUtf8());
    } else if (isNew && !command.isEmpty()) {
        page.toRun.clear();
        // As if the user wrote it, when the shell is there
        page.resuming.setRemainingTime(agentStartMs);
        page.isUsed = true;
        connect(page.shell, &Shell::received, page.shell, [shell = page.shell, command]() {
            QTimer::singleShot(50, shell, [shell, command]() { shell->write(command.toUtf8() + '\r'); });
        }, Qt::SingleShotConnection);
    }
    mTimer.start();
}

void TerminalPanel::currentChanged()
{
    const int index = mTabs->currentIndex();
    if (index < 0 || index >= mPages.size()) {
        return;
    }
    const bool hadFocus = stack()->currentWidget() && stack()->currentWidget()->hasFocus();
    stack()->setCurrentWidget(mPages[index].terminal);
    if (hadFocus) {
        mPages[index].terminal->setFocus();
    }
    if (isOpen()) {
        mTabs->setTabTextColor(index, QColor());
        start(index);
    }
    emit changed();
}

QString TerminalPanel::updateSession(Page &page)
{
    if (!page.shell->isStarted()) {
        return QString();
    }
    const AgentSession now = page.shell->isInFront() ? AgentSession() : findAgent(page.shell->programInFront(), page.session);
    if (!now.agent.isEmpty()) {
        page.resuming.setRemainingTime(agentGoneMs);
    } else if (!page.resuming.hasExpired()) {
        return QString(); // It starts, or everything ends now and it was just the first
    }
    const bool isNewInBackground = now.agent == "claude"_L1 && !mInBackground.contains(now.id) && runsInBackground(now.id);
    if (isNewInBackground) {
        mInBackground.insert(now.id, QFileInfo(page.folder).fileName());
    }
    if (now != page.session || isNewInBackground) {
        page.session = now;
        emit changed(); // The computer can also just be turned off
    }
    return now.agent;
}

// The names of the tabs, with the programs that run in them
void TerminalPanel::updatePages()
{
    bool isDifferent = false, hasEnded = false;
    QStringList summary;
    for (int i = 0; i < mPages.size(); i++) {
        Page &page = mPages[i];
        const QString agent = updateSession(page);
        const bool isWaiting = !page.shell->isStarted() && !page.session.agent.isEmpty();
        const QString program = agent.isEmpty() ? page.shell->running() : agent;
        isDifferent = isDifferent || program != page.program;
        hasEnded = hasEnded || (page.isForTask && program.isEmpty() && !page.program.isEmpty());
        page.program = program;
        const QString folder = folderOf(page);
        const Repo *in = nullptr; // Not always the one that it was opened for
        for (const Repo *repo : mModel->repos()) {
            if (repo->contains(folder) && (!in || in->contains(repo->path()))) { // One can be in another one
                in = repo;
            }
        }
        const QString last = folder == QDir::homePath() ? u"~"_s : QDir(folder).isRoot() ? folder : QFileInfo(folder).fileName();
        QString name = !in ? last : folder == in->path() ? in->name() : in->name() + u'/' + last;
        const QString shown = isWaiting ? page.session.agent : program;
        name += page.writtenBy.isEmpty() ? QString() : u" · "_s + tr("from %1").arg(page.writtenBy);
        const QString text = buttonText(shown.isEmpty() ? name : name + u" · "_s + shown);
        const QColor color = in ? in->color() : QColor();
        if (mTabs->tabText(i) != text || mTabs->tabData(i).value<QColor>() != color) {
            mTabs->setTabText(i, text);
            mTabs->setTabData(i, color);
            mTabs->setTabIcon(i, in ? colorIcon(color) : QIcon());
        }
        QStringList tip{QDir::toNativeSeparators(folder)};
        if (isWaiting) {
            tip.append(tr("%1 goes on with its session when you open this").arg(shown));
        }
        mTabs->setTabToolTip(i, plainTip(tip.join(u'\n')));
        if (isWaiting) {
            summary.append(tr("%1 in %2 goes on when you open it").arg(shown, name));
        }
        if (!program.isEmpty()) {
            summary.append(tr("%1 in %2").arg(program, name));
        }
    }
    const QString writtenBy = isOpen() ? mPages.value(mTabs->currentIndex()).writtenBy : QString();
    mSummary->setText(!writtenBy.isEmpty() ? tr("%1 wrote this command. It runs when you press Enter.").arg(writtenBy)
                      : isOpen() ? QString() : summary.join(u",  "_s));
    mSummary->setToolTip(plainTip(mSummary->text()));
    mSummary->setVisible(!mSummary->text().isEmpty());
    mTabs->setVisible(isOpen());
    mAdd->setVisible(isOpen());
    mAgent->setVisible(isOpen());
    mHelp->setVisible(isOpen());
    mReset->setVisible(isOpen() && !isOnePerRepo());
    if (isDifferent) {
        emit programsChanged();
    }
    if (hasEnded) {
        emit taskEnded();
    }
}

// ---- Up and down ----

void TerminalPanel::setOpen(bool open, bool takeFocus)
{
    if (open == isOpen()) {
        return;
    }
    showTerminals(open);
    if (open && mPages.isEmpty()) {
        reset();
    }
    updatePages();
    updateParts();
    if (open) {
        currentChanged();
        if (takeFocus && isVisible() && stack()->currentWidget()) {
            stack()->currentWidget()->setFocus();
        }
    } else {
        emit closed();
        emit changed();
    }
}

void TerminalPanel::toggle()
{
    if (isOpen() && stack()->currentWidget() && !stack()->isAncestorOf(window()->focusWidget())) {
        stack()->currentWidget()->setFocus();
    } else {
        setOpen(!isOpen());
    }
}

void TerminalPanel::showAgents()
{
    const Page page = mPages.value(mTabs->currentIndex());
    const QString folder = folderOf(page);
    auto *menu = makeMenu(this);
    addMenuTitle(menu, tr("Start in %1").arg(QFileInfo(folder).fileName()));
    for (const QString &agent : {u"claude"_s, u"codex"_s}) {
        menu->addAction(tr("Chat with %1").arg(AgentChat::nameOf(agent)), this, [this, agent, repo = page.repo, folder]() { emit chatWanted(agent, repo, folder); });
    }
    menu->addSeparator();
    for (const QString &agent : {u"claude"_s, u"codex"_s}) {
        menu->addAction(tr("%1 in a Terminal").arg(AgentChat::nameOf(agent)), this, [this, agent, repo = page.repo, folder]() {
            startTask(agent, repo, folder);
        });
    }
    popupBelow(menu, mAgent);
}

Terminal *TerminalPanel::startTask(const QString &name, const QString &repo, const QString &folder, const QProcessEnvironment &environment)
{
    const tools::Task task = tools::task(name);
    if (task.command.isEmpty() && task.about.isEmpty()) {
        return nullptr;
    } else if (task.isStart) {
        emit agentStarted();
    }
    const bool runs = task.about.isEmpty();
    int index = runs ? findUntouched(folder) : -1;
    if (index < 0) {
        index = int(mPages.size());
        add(repo, folder, -1, environment);
    }
    Page &page = mPages[index];
    page.isForTask = !task.isStart;
    if (!runs) { // The user decides about it. What it does is above the prompt.
        page.isUsed = true;
        page.terminal->receive("\x1b[1m" + task.about.toUtf8() + "\x1b[0m\r\n\r\n");
    } else if (page.shell->isStarted()) {
        page.isUsed = true;
        page.shell->write(task.command.toUtf8() + '\r');
    } else {
        page.shell->setEnvironment(environment);
        page.toRun = task.command;
    }
    if (!runs && !task.command.isEmpty()) {
        whenQuiet(index, true, [this, terminal = QPointer(page.terminal), command = task.command]() {
            const int now = terminal ? find(terminal) : -1;
            if (now >= 0 && !mPages[now].isTyped && mPages[now].shell->isStarted() && mPages[now].shell->isInFront()) {
                terminal->paste(command);
                mPages[now].writtenBy = QStringLiteral(APP_NAME);
                updatePages();
            }
        });
    }
    mTabs->setCurrentIndex(index);
    setOpen(true);
    currentChanged();
    stack()->currentWidget()->setFocus();
    return mPages[index].terminal;
}

void TerminalPanel::openAt(const Repo *repo)
{
    int index = 0;
    while (index < mPages.size() && mPages[index].repo != repo->path()) {
        index++;
    }
    if (index == mPages.size()) {
        add(repo->path(), repo->path());
    }
    mTabs->setCurrentIndex(index);
    setOpen(true);
    stack()->currentWidget()->setFocus();
}

void TerminalPanel::openIn(const QString &repo, const QString &folder)
{
    addIn(repo, folder);
    mTabs->setCurrentIndex(mTabs->count() - 1);
    setOpen(true);
    stack()->currentWidget()->setFocus();
}

void TerminalPanel::colorsChanged()
{
    mAgent->setIcon(symbolIcon(u"agent"_s));
    for (const Page &page : std::as_const(mPages)) {
        page.terminal->colorsChanged();
    }
}

void TerminalPanel::load(QSettings &settings)
{
    if (settings.contains("terminals/size"_L1)) {
        const int count = settings.beginReadArray("terminals"_L1);
        for (int i = 0; i < count; i++) {
            settings.setArrayIndex(i);
            if (settings.contains("chat"_L1)) {
                continue; // From before the chats had a panel of their own, which takes it
            }
            add(settings.value("repository"_L1).toString(), settings.value("folder"_L1).toString());
            const AgentSession session{settings.value("agent"_L1).toString(), settings.value("session"_L1).toString()};
            if (!resumeCommand(session).isEmpty()) {
                mPages.last().session = session;
            }
            const KeptTerminal kept = takeKeptTerminal(settings.fileName(), i);
            if (kept.file >= 0) { // From before a restart
                mPages.last().terminal->restore(kept.screen);
                mPages.last().shell->takeOver(kept);
                mPages.last().isUsed = true;
                mPages.last().writtenBy = settings.value("writtenBy"_L1).toString();
                mTimer.start();
            }
        }
        settings.endArray();
    } else {
        for (const Repo *repo : mModel->repos()) {
            add(repo->path(), repo->path());
        }
    }
    const QStringList background = settings.value("terminalsInBackground"_L1).toStringList();
    for (const QString &session : background) {
        mInBackground.insert(session.section(u' ', 0, 0), session.section(u' ', 1));
    }
    updatePages();
    mTabs->setCurrentIndex(qBound(0, settings.value("terminal"_L1, 0).toInt(), qMax(0, mTabs->count() - 1)));
    loadSizes(settings);
    if (settings.value("terminalOpen"_L1, false).toBool()) {
        setOpen(true);
    }
}

void TerminalPanel::keep(const QString &tab)
{
    for (int i = 0; i < mPages.size(); i++) {
        const Page &page = mPages[i];
        for (int tries = 0; tries < 20 && !page.terminal->isComplete(); tries++) { // The rest of it comes at once
            QThread::msleep(1);
            page.shell->read();
        }
        KeptTerminal kept = page.shell->release();
        if (kept.file >= 0) {
            kept.tab = tab;
            kept.index = i;
            kept.screen = page.terminal->save();
            keepTerminal(kept);
        }
    }
}

void TerminalPanel::save(QSettings &settings) const
{
    settings.setValue("terminalOpen"_L1, isOpen());
    saveSizes(settings);
    settings.setValue("terminal"_L1, mTabs->currentIndex());
    QStringList background;
    for (auto it = mInBackground.cbegin(); it != mInBackground.cend(); ++it) {
        background.append(it.key() + u' ' + it.value());
    }
    settings.setValue("terminalsInBackground"_L1, background);
    settings.remove("terminals"_L1);
    settings.beginWriteArray("terminals"_L1, int(mPages.size()));
    for (int i = 0; i < mPages.size(); i++) {
        settings.setArrayIndex(i);
        settings.setValue("repository"_L1, mPages[i].repo);
        settings.setValue("folder"_L1, folderOf(mPages[i]));
        if (!mPages[i].writtenBy.isEmpty()) {
            settings.setValue("writtenBy"_L1, mPages[i].writtenBy);
        }
        if (!mPages[i].session.agent.isEmpty()) {
            settings.setValue("agent"_L1, mPages[i].session.agent);
            settings.setValue("session"_L1, mPages[i].session.id);
        }
    }
    settings.endArray();
}

// ---- Programs ----

QString TerminalPanel::programIn(const Page &page) const
{
    const QString name = page.shell->running();
    return !name.isEmpty() && isCodingAgent(page.program) ? page.program : name; // It can run in another program
}

QList<TerminalPanel::Program> TerminalPanel::programs() const
{
    QList<Program> list;
    for (int i = 0; i < mPages.size(); i++) {
        const QString text = mTabs->tabText(i).section(u" · "_s, 0, 0).replace("&&"_L1, "&"_L1);
        const QString name = programIn(mPages[i]);
        if (!name.isEmpty()) {
            list.append({mPages[i].terminal, name, text, isCodingAgent(name)});
        }
    }
    return list;
}

bool TerminalPanel::paste(Terminal *terminal, const QString &text)
{
    // A shell would run it, and so would other programs. The agent can have ended since the user chose it.
    const int index = find(terminal);
    if (index < 0 || mPages[index].shell->isInFront()
        || findAgent(mPages[index].shell->programInFront(), mPages[index].session).agent.isEmpty()
        || (text.contains(u'\n') && !terminal->takesLines())) {
        return false;
    }
    mTabs->setCurrentIndex(index);
    setOpen(true);
    terminal->paste(text);
    terminal->setFocus();
    return true;
}

bool TerminalPanel::isUntouched(const Page &page) const
{
    return !page.isUsed && page.session.agent.isEmpty() && (!page.shell->isStarted() || page.shell->isInFront());
}

int TerminalPanel::findUntouched(const QString &folder, const QWidget *except) const
{
    for (int i = 0; i < mPages.size(); i++) {
        if (mPages[i].folder == folder && mPages[i].terminal != except && isUntouched(mPages[i])) {
            return i;
        }
    }
    return -1;
}

void TerminalPanel::writeCommand(const QString &command, const QString &folder, const QString &from,
                                 const std::function<void(const QString &error)> &done)
{
    const QString problem = problemWith(command);
    if (!problem.isEmpty()) {
        done(problem);
        return;
    } else if (!QFileInfo(folder).isDir()) {
        done(u"The folder %1 does not exist"_s.arg(folder));
        return;
    } else if (mWriting || std::any_of(mPages.cbegin(), mPages.cend(), [](const Page &page) { return !page.writtenBy.isEmpty(); })) {
        done(u"There is a command already that the user did not run or remove yet. Only one can wait for them."_s);
        return;
    }

    int index = findUntouched(folder, window()->focusWidget()); // Where that is, the user can be about to type
    if (index < 0) {
        index = int(mPages.size());
        QString repo;
        for (const Repo *one : mModel->repos()) {
            if (one->contains(folder) && one->path().size() > repo.size()) {
                repo = one->path();
            }
        }
        add(repo, folder);
    }
    Terminal *terminal = mPages[index].terminal;
    const bool isNew = !mPages[index].shell->isStarted();
    if (stack()->isAncestorOf(window()->focusWidget())) {
        mTabs->setTabTextColor(index, colors().accentText); // The user types in another one, which stays in front
        start(index);
    } else {
        mTabs->setCurrentIndex(index);
        setOpen(true, false);
    }

    mWritingDone = done;
    mWriting = whenQuiet(index, isNew, [this, terminal, command, from]() {
        mWriting = nullptr;
        const auto done = mWritingDone;
        mWritingDone = {};
        const int now = find(terminal);
        if (now < 0) {
            done(u"The terminal was closed"_s);
            return;
        }
        Page &page = mPages[now];
        if (!isUntouched(page) || window()->focusWidget() == terminal || !page.shell->isStarted()) {
            done(u"The user or a program uses the terminal now, so nothing was written. Try again."_s);
            return;
        }
        terminal->paste(command.trimmed());
        page.writtenBy = from;
        updatePages();
        done(QString());
    });
}

QTimer *TerminalPanel::whenQuiet(int index, bool isNew, const std::function<void()> &then)
{
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(mPages[index].shell, &Shell::received, timer, [timer]() { timer->start(quietMs); });
    connect(timer, &QTimer::timeout, this, [timer, then]() {
        timer->deleteLater();
        then();
    });
    timer->start(isNew ? shellStartMs : quietMs);
    return timer;
}

void TerminalPanel::cancelCommand()
{
    if (mWriting) {
        delete mWriting;
        const auto done = mWritingDone;
        mWritingDone = {};
        done(u"The user turned off the access for agents"_s);
    }
}

void TerminalPanel::updateInBackground()
{
    mInBackground.removeIf([](const auto &session) { return !runsInBackground(session.key()); });
}

QString TerminalPanel::endQuestion(const QString &question, const QStringList &chats)
{
    updateInBackground();
    QStringList names = chats;
    for (const Program &program : programs()) {
        names.append(tr("%1 in %2").arg(program.name, program.place));
    }
    const bool resumes = !chats.isEmpty() || std::any_of(mPages.cbegin(), mPages.cend(), [](const Page &page) {
        return !page.program.isEmpty() && !resumeCommand(page.session).isEmpty();
    });
    QStringList text;
    if (!names.isEmpty()) {
        text.append(tr("Still running: %1.").arg(names.join(", "_L1)) + u'\n' + question
                    + (resumes ? u'\n' + tr("Claude and Codex go on with their session the next time.") : QString()));
    }
    if (!mInBackground.isEmpty()) {
        QStringList commands;
        for (auto it = mInBackground.cbegin(); it != mInBackground.cend(); ++it) {
            commands.append(tr("claude stop %1   (%2)").arg(it.key().left(8), it.value()));
        }
        text.append(tr("Claude was moved to the background and does not end with its terminal. To end it, write this in a terminal:")
                    + u'\n' + commands.join(u'\n') + (names.isEmpty() ? u'\n' + tr("Close anyway?") : QString()));
    }
    return text.join("\n\n"_L1);
}

void TerminalPanel::openLink(const Terminal *terminal, const QString &link)
{
    if (link.startsWith("http://"_L1) || link.startsWith("https://"_L1)) {
        QDesktopServices::openUrl(QUrl(link));
        return;
    }
    const FileLink file = find(terminal, link);
    if (!file.path.isEmpty()) {
        emit fileWanted(file.path, file.line);
    }
}
