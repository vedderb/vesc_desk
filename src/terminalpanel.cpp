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

#include "terminalpanel.h"
#include "agentchat.h"
#include "keptterminals.h"
#include "location.h"
#include "dialogs.h"
#include "filelink.h"
#include "menus.h"
#include "partsplitter.h"
#include "repo.h"
#include "repomodel.h"
#include "shell.h"
#include "symbols.h"
#include "tabbar.h"
#include "terminal.h"
#include "theme.h"
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>
#include <QThread>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace {

constexpr int slideMs = 120;
constexpr int programMs = 1000;
constexpr double normalPart = 0.4; // Of the tab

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

// The style allows less than the text needs, but the tabs should get narrow and not this
QWidget *keepWidth(QWidget *button)
{
    auto *widget = new QWidget;
    widget->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto *layout = new QHBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addWidget(button);
    return widget;
}

} // namespace

TerminalPanel::TerminalPanel(const RepoModel *model, QWidget *parent) : QWidget(parent), mModel(model)
{
    setObjectName(u"terminals"_s);
    setAttribute(Qt::WA_StyledBackground);
    mButton = new QToolButton;
    mButton->setObjectName(u"terminalButton"_s);
    mButton->setText(tr("Terminal"));
    mButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mButton->setArrowType(Qt::UpArrow);
    mButton->setToolTip(tr("Show or hide the terminals (F12). Programs in them go on when they are hidden."));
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
    mAgent->setToolTip(tr("Start Claude or Codex in the folder of this terminal, here or in a chat. It knows how to show you things in this window,\nand Agents is turned on for it."));
    mReset = new QToolButton;
    mReset->setText(tr("One per Repository"));
    mReset->setToolTip(tr("Close the other terminals, so that each repository has one. Chats stay as they are."));

    mButtons = keepWidth(mButton);
    mBar = new QHBoxLayout;
    mBar->setContentsMargins(4, 0, 4, 0);
    mBar->setSpacing(4);
    mBar->addWidget(mButtons);
    mBar->addWidget(mTabs);
    mBar->addWidget(mAdd);
    mBar->addWidget(mAgent);
    mBar->addWidget(mSummary, 1);
    mBar->addStretch();
    mBar->addWidget(keepWidth(mReset));
    mStack = new QStackedWidget;
    mStack->setMinimumHeight(1); // It slides
    mStack->hide();
    mOwn = new QWidget;
    auto *own = new QVBoxLayout(mOwn);
    own->setContentsMargins(0, 0, 0, 0);
    own->setSpacing(0);
    own->addLayout(mBar);
    own->addWidget(mStack, 1);
    mParts = new PartSplitter(0.5);
    mParts->addWidget(mOwn);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(mParts);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    connect(mButton, &QToolButton::clicked, this, [this]() { setOpen(!mOpen); });
    connect(mParts, &PartSplitter::partChanged, this, &TerminalPanel::changed);
    connect(mParts, &PartSplitter::draggedAway, this, [this](const QWidget *widget) {
        if (widget == mOwn) {
            setOpen(false);
        } else {
            emit guestDraggedAway();
        }
    });
    connect(mAdd, &QToolButton::clicked, this, &TerminalPanel::addBeside);
    connect(mAgent, &QToolButton::clicked, this, &TerminalPanel::showAgents);
    connect(mReset, &QToolButton::clicked, this, &TerminalPanel::reset);
    connect(mTabs, &QTabBar::currentChanged, this, &TerminalPanel::currentChanged);
    connect(mTabs, &QTabBar::tabBarClicked, this, [this]() {
        if (mStack->currentWidget()) {
            mStack->currentWidget()->setFocus();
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
    auto shortcut = [this](const QKeySequence &keys, auto function) {
        connect(new QShortcut(keys, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated, this, function);
    };
    shortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_T, [this]() { addBeside(); });
    shortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_W, [this, close]() { close(mTabs->currentIndex()); });

    mSlide.setDuration(slideMs);
    mSlide.setEasingCurve(QEasingCurve::OutCubic);
    connect(&mSlide, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const int height = value.toInt(), all = mSplitter->height() - mSplitter->handleWidth();
        mSplitter->setSizes({all - height, height});
    });
    connect(&mSlide, &QVariantAnimation::finished, this, [this]() {
        if (!isUp()) {
            showParts();
            setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            mSplitter->handle(1)->setEnabled(false);
        }
    });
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

int TerminalPanel::barHeight() const
{
    return mBar->sizeHint().height();
}

// ---- The tabs ----

void TerminalPanel::addButton(QWidget *button)
{
    mButtons->layout()->addWidget(button);
}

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

void TerminalPanel::add(const QString &repo, const QString &folder, int at)
{
    const int index = at < 0 ? int(mPages.size()) : at;
    auto *terminal = new Terminal;
    auto *shell = new Shell(this);
    shell->setTab(mTab);
    terminal->setIsInShell([shell]() { return shell->isInFront(); });
    connect(shell, &Shell::received, terminal, &Terminal::receive);
    connect(terminal, &Terminal::typed, shell, &Shell::write);
    connect(terminal, &Terminal::cellsChanged, shell, &Shell::setSize);
    connect(shell, &Shell::ended, this, [this, terminal]() { remove(find(terminal)); }, Qt::QueuedConnection);
    connect(terminal, &Terminal::linkClicked, this, [this, terminal](const QString &link) {
        openLink(terminal, link);
    });
    connect(terminal, &Terminal::nextWanted, this, [this](int step) {
        mTabs->setCurrentIndex((mTabs->currentIndex() + step + mTabs->count()) % mTabs->count());
    });
    connect(terminal, &Terminal::used, this, [this, terminal]() { noticeUse(terminal); });
    // Agents use it when they are done or want something
    connect(terminal, &Terminal::bell, this, [this, terminal]() { point(terminal); });
    mStack->addWidget(terminal);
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
    if (!page.writtenBy.isEmpty()) {
        page.writtenBy.clear();
        updatePages();
    }
}

void TerminalPanel::noticeShown(const Terminal *terminal)
{
    if (const int index = find(terminal); index >= 0) {
        mPages[index].isUsed = true; // So no agent writes in it
    }
}

QList<TerminalPanel::Shared> TerminalPanel::shared() const
{
    QList<Shared> list;
    for (int i = 0; i < mPages.size(); i++) {
        list.append({mPages[i].terminal, mPages[i].shell, mTabs->tabText(i).replace("&&"_L1, "&"_L1), mPages[i].program, mPages[i].writtenBy});
    }
    return list;
}

void TerminalPanel::startShared(Terminal *terminal)
{
    if (const int index = find(terminal); index >= 0 && !mPages[index].shell->isStarted()) {
        start(index);
    }
}

Terminal *TerminalPanel::addShared(const Terminal *terminal)
{
    const int index = find(terminal);
    if (index < 0) {
        return nullptr;
    }
    const Page page = mPages[index];
    add(page.repo, folderOf(page), index + 1);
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

Terminal *TerminalPanel::sharedFor(const QString &repo)
{
    if (mPages.isEmpty()) {
        reset();
    }
    const auto found = std::find_if(mPages.cbegin(), mPages.cend(), [&](const Page &page) { return repo.isEmpty() || page.repo == repo; });
    if (found != mPages.cend()) {
        return found->terminal;
    }
    add(repo, repo);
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
    if (!mOpen) {
        setStyleProperty(mButton, "marked", true);
    }
    if (find(terminal) >= 0 && (!mOpen || mStack->currentWidget() != terminal)) {
        mTabs->setTabTextColor(find(terminal), colors().accentText);
    }
}

void TerminalPanel::addBeside()
{
    const Page page = mPages.value(mTabs->currentIndex());
    if (page.terminal) {
        add(page.repo, folderOf(page), mTabs->currentIndex() + 1);
        mTabs->setCurrentIndex(mTabs->currentIndex() + 1);
        mStack->currentWidget()->setFocus();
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
    mStack->removeWidget(page.terminal);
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
            mStack->currentWidget()->setFocus();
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
    // The first one of each repository stays as it is
    QList<const QWidget *> others;
    QStringList repos, running;
    for (const Repo *repo : mModel->repos()) {
        repos.append(repo->path());
    }
    for (int i = 0; i < mPages.size(); i++) {
        if (!repos.removeOne(mPages[i].repo)) {
            others.append(mPages[i].terminal);
            if (const QString program = programIn(mPages[i]); !program.isEmpty()) {
                running.append(program);
            }
        }
    }
    if (!running.isEmpty() && !confirm(this, tr("One per Repository"), tr("This also ends what runs in the others: %1. Go on?")
                                       .arg(running.join(", "_L1)))) {
        return;
    }
    // Some can have ended before the user answered
    for (const Repo *repo : mModel->repos()) {
        if (std::none_of(mPages.cbegin(), mPages.cend(), [&](const Page &page) {
                return page.repo == repo->path() && !others.contains(page.terminal);
            })) {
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
}

void TerminalPanel::start(int index)
{
    Page &page = mPages[index];
    const bool isNew = !page.shell->isStarted();
    if (isNew && !page.shell->start(page.folder, page.terminal->cells())) {
        page.terminal->receive(tr("The shell does not start: %1").arg(page.shell->error()).toUtf8());
    } else if (const QString command = page.toRun.isEmpty() ? resumeCommand(page.session) : page.toRun; isNew && !command.isEmpty()) {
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
    const bool hadFocus = mStack->currentWidget() && mStack->currentWidget()->hasFocus();
    mStack->setCurrentWidget(mPages[index].terminal);
    if (hadFocus) {
        mPages[index].terminal->setFocus();
    }
    if (mOpen) {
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
    bool isDifferent = false;
    QStringList summary;
    for (int i = 0; i < mPages.size(); i++) {
        Page &page = mPages[i];
        const QString agent = updateSession(page);
        const bool isWaiting = !page.shell->isStarted() && !page.session.agent.isEmpty();
        const QString program = agent.isEmpty() ? page.shell->running() : agent;
        isDifferent = isDifferent || program != page.program;
        page.program = program;
        QString name = QFileInfo(page.folder).fileName();
        QIcon icon;
        for (const Repo *repo : mModel->repos()) {
            if (repo->path() == page.repo) {
                name = repo->name();
                icon = colorIcon(repo->color());
            }
        }
        const QString shown = isWaiting ? page.session.agent : program;
        name += page.writtenBy.isEmpty() ? QString() : u" · "_s + tr("from %1").arg(page.writtenBy);
        const QString text = (shown.isEmpty() ? name : name + u" · "_s + shown).replace(u'&', "&&"_L1);
        if (mTabs->tabText(i) != text) {
            mTabs->setTabText(i, text);
            mTabs->setTabIcon(i, icon);
        }
        QStringList tip{QDir::toNativeSeparators(folderOf(page))};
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
    const QString writtenBy = mOpen ? mPages.value(mTabs->currentIndex()).writtenBy : QString();
    mSummary->setText(!writtenBy.isEmpty() ? tr("%1 wrote this command. It runs when you press Enter.").arg(writtenBy)
                      : mOpen ? QString() : summary.join(u",  "_s));
    mSummary->setToolTip(plainTip(mSummary->text()));
    mSummary->setVisible(!mSummary->text().isEmpty());
    mTabs->setVisible(mOpen);
    mAdd->setVisible(mOpen);
    mAgent->setVisible(mOpen);
    mReset->setVisible(mOpen && !isOnePerRepo());
    if (isDifferent) {
        emit programsChanged();
    }
}

// ---- Up and down ----

void TerminalPanel::setOpen(bool open, bool takeFocus)
{
    if (open == mOpen) {
        return;
    }
    const bool wasUp = isUp();
    mOpen = open;
    mButton->setArrowType(open ? Qt::DownArrow : Qt::UpArrow);
    setStyleProperty(mButton, "marked", false);
    if (open && mPages.isEmpty()) {
        reset();
    }
    updatePages();
    updateParts(wasUp);
    if (open) {
        currentChanged();
        if (takeFocus && isVisible() && mStack->currentWidget()) {
            mStack->currentWidget()->setFocus();
        }
    } else {
        emit closed();
        emit changed();
    }
}

void TerminalPanel::setGuest(QWidget *guest, QBoxLayout *bar)
{
    if (mGuest) {
        const bool wasUp = isUp();
        mSlide.stop();
        mGuestShown = false;
        mGuest->hide();
        mGuest->setParent(nullptr);
        mGuest = nullptr;
        showParts(); // Before its bar is gone
        if (wasUp && !isUp()) {
            updateParts(true);
        }
    }
    mGuestBar = bar;
    if (guest) {
        mGuest = guest;
        mGuest->hide();
        mParts->addWidget(mGuest);
    }
}

void TerminalPanel::showGuest(bool shown)
{
    if (mGuest && shown != mGuestShown) {
        const bool wasUp = isUp();
        mGuestShown = shown;
        updateParts(wasUp);
    }
}

// What is hidden last stays there until it is down
void TerminalPanel::updateParts(bool wasUp)
{
    if (isUp()) {
        showParts();
    }
    if (!mSplitter || (isUp() && wasUp)) {
        return;
    }
    const int all = mSplitter->height();
    const int from = height();
    if (isUp()) {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
        mSplitter->handle(1)->setEnabled(true);
        if (mHeight <= barHeight()) {
            mHeight = qRound(all * normalPart);
        }
    } else if (wasUp) {
        mHeight = mSlide.state() == QVariantAnimation::Running ? mHeight : from;
    }
    mSlide.stop();
    mSlide.setStartValue(from);
    mSlide.setEndValue(isUp() ? qMin(mHeight, all * 9 / 10) : barHeight());
    mSlide.setDuration(isVisible() ? slideMs : 0);
    mSlide.start();
}

void TerminalPanel::showParts()
{
    const bool onlyGuest = mGuestShown && !mOpen;
    QBoxLayout *bar = onlyGuest ? mGuestBar : mBar;
    if (bar->indexOf(mButtons) < 0) {
        bar->insertWidget(0, mButtons);
    }
    mStack->setVisible(mOpen);
    mOwn->setVisible(!onlyGuest);
    if (mGuest) {
        mGuest->setVisible(mGuestShown);
    }
    mParts->place();
}

void TerminalPanel::toggle()
{
    if (mOpen && mStack->currentWidget() && !mStack->isAncestorOf(window()->focusWidget())) {
        mStack->currentWidget()->setFocus();
    } else {
        setOpen(!mOpen);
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
            startAgent(agent, repo, folder);
        });
    }
    popupBelow(menu, mAgent);
}

Terminal *TerminalPanel::startAgent(const QString &agent, const QString &repo, const QString &folder)
{
    emit agentStarted();
    int index = findUntouched(folder);
    if (index < 0) {
        index = int(mPages.size());
        add(repo, folder);
    }
    Page &page = mPages[index];
    if (page.shell->isStarted()) {
        page.isUsed = true;
        page.shell->write(startCommand(agent).toUtf8() + '\r');
    } else {
        page.toRun = startCommand(agent);
    }
    mTabs->setCurrentIndex(index);
    setOpen(true);
    currentChanged();
    mStack->currentWidget()->setFocus();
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
    mStack->currentWidget()->setFocus();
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
            if (const KeptTerminal kept = takeKeptTerminal(settings.fileName(), i); kept.file >= 0) { // From before a restart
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
    mHeight = settings.value("terminalHeight"_L1, 0).toInt();
    mParts->setPart(settings.value("partBesideTerminals"_L1, 0.5).toDouble());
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
    settings.setValue("terminalOpen"_L1, mOpen);
    settings.setValue("terminalHeight"_L1, isUp() && isVisible() && mSlide.state() == QVariantAnimation::Stopped ? height() : mHeight);
    settings.setValue("terminal"_L1, mTabs->currentIndex());
    settings.setValue("partBesideTerminals"_L1, mParts->part());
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
        if (const QString name = programIn(mPages[i]); !name.isEmpty()) {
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
    if (const QString problem = problemWith(command); !problem.isEmpty()) {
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
    if (mStack->isAncestorOf(window()->focusWidget())) {
        mTabs->setTabTextColor(index, colors().accentText); // The user types in another one, which stays in front
        start(index);
    } else {
        mTabs->setCurrentIndex(index);
        setOpen(true, false);
    }

    // When the shell has written its prompt
    mWriting = new QTimer(this);
    mWriting->setSingleShot(true);
    mWritingDone = done;
    connect(mPages[index].shell, &Shell::received, mWriting, [timer = mWriting.data()]() { timer->start(quietMs); });
    connect(mWriting, &QTimer::timeout, this, [this, terminal, command, from, timer = mWriting.data()]() {
        timer->deleteLater();
        mWriting = nullptr;
        const auto done = std::exchange(mWritingDone, {});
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
    mWriting->start(isNew ? shellStartMs : quietMs);
}

void TerminalPanel::cancelCommand()
{
    if (mWriting) {
        delete mWriting;
        std::exchange(mWritingDone, {})(u"The user turned off the access for agents"_s);
    }
}

void TerminalPanel::updateInBackground()
{
    mInBackground.removeIf([](const auto &session) { return !runsInBackground(session.key()); });
}

bool TerminalPanel::mayEnd(const QString &question, const QStringList &chats)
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
    return text.isEmpty() || confirm(this, tr("Terminal"), text.join("\n\n"_L1));
}

void TerminalPanel::openLink(const Terminal *terminal, const QString &link)
{
    if (link.startsWith("http://"_L1) || link.startsWith("https://"_L1)) {
        QDesktopServices::openUrl(QUrl(link));
    } else if (const FileLink file = find(terminal, link); !file.path.isEmpty()) {
        emit fileWanted(file.path, file.line);
    }
}
