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
#include "chatpage.h"
#include "keptterminals.h"
#include "location.h"
#include "dialogs.h"
#include "menus.h"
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
#include <QRegularExpression>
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
    mAgent->setToolTip(tr("Start Claude or Codex in the folder of this terminal, in a chat or in a terminal. It knows how to show you things in this window,\nand Agents is turned on for it."));
    mReset = new QToolButton;
    mReset->setText(tr("One per Repository"));
    mReset->setToolTip(tr("Close the others, so that each repository has one terminal"));

    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 0, 4, 0);
    bar->setSpacing(4);
    bar->addWidget(mButton);
    bar->addWidget(mTabs);
    bar->addWidget(mAdd);
    bar->addWidget(mAgent);
    bar->addWidget(mSummary, 1);
    bar->addStretch();
    bar->addWidget(mReset);
    mStack = new QStackedWidget;
    mStack->setMinimumHeight(1); // It slides
    mStack->hide();
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(mStack, 1);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    connect(mButton, &QToolButton::clicked, this, [this]() { setOpen(!mOpen); });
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
        const QWidget *widget = mPages[index].widget(); // It can be at another place, or gone, when the user has answered
        const QString program = programIn(mPages[index]);
        const bool isChat = mPages[index].chat;
        if (program.isEmpty() || confirm(this, isChat ? tr("Close the Chat") : tr("Close the Terminal"),
                                         (isChat ? tr("%1 is still working. Stop it?") : tr("%1 is still running in it. End it?")).arg(program))) {
            remove(find(widget));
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
        if (!mOpen) {
            mStack->hide();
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
        page.chat ? page.chat->chat()->close() : page.shell->close();
    }
    for (const Page &page : std::as_const(mPages)) {
        delete page.shell; // Nothing comes from it while the terminals are removed
        delete page.chat;
    }
}

int TerminalPanel::barHeight() const
{
    return layout()->itemAt(0)->sizeHint().height();
}

// ---- The tabs ----

QWidget *TerminalPanel::Page::widget() const
{
    return chat ? static_cast<QWidget *>(chat) : terminal;
}

QString TerminalPanel::folderOf(const Page &page) const
{
    const QString folder = page.shell && page.shell->isStarted() ? page.shell->folder() : QString();
    return !folder.isEmpty() ? folder : page.folder.isEmpty() ? QDir::homePath() : page.folder;
}

int TerminalPanel::find(const QWidget *widget) const
{
    for (int i = 0; i < mPages.size(); i++) {
        if (mPages[i].widget() == widget) {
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
        openLink(mPages.value(find(terminal)), link);
    });
    connect(terminal, &Terminal::nextWanted, this, [this](int step) {
        mTabs->setCurrentIndex((mTabs->currentIndex() + step + mTabs->count()) % mTabs->count());
    });
    connect(terminal, &Terminal::used, this, [this, terminal]() {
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
    });
    // Agents use it when they are done or want something
    connect(terminal, &Terminal::bell, this, [this, terminal]() { point(terminal); });
    addPage(index, {terminal, shell, repo, folder, QString()});
}

void TerminalPanel::addPage(int index, const Page &page)
{
    mStack->addWidget(page.widget());
    mPages.insert(index, page);
    mTabs->insertTab(index, QString()); // Selects the first one
    updatePages();
    currentChanged();
}

void TerminalPanel::point(const QWidget *widget)
{
    if (!mOpen) {
        setStyleProperty(mButton, "marked", true);
    }
    if (find(widget) >= 0 && (!mOpen || mStack->currentWidget() != widget)) {
        mTabs->setTabTextColor(find(widget), colors().accentText);
    }
}

ChatPage *TerminalPanel::addChat(const QString &agent, const QString &repo, const QString &folder, const QString &session)
{
    auto *chat = new ChatPage(agent, folder, mTab);
    chat->chat()->setSession(session);
    connect(chat->chat(), &AgentChat::attention, this, [this, chat]() { point(chat); });
    connect(chat->chat(), &AgentChat::stateChanged, this, &TerminalPanel::updatePages);
    connect(chat, &ChatPage::changed, this, &TerminalPanel::changed);
    connect(chat, &ChatPage::fileWanted, this, &TerminalPanel::fileWanted);
    connect(chat, &ChatPage::linkClicked, this, [this, chat](const QString &link) { openLink(mPages.value(find(chat)), link); });
    connect(chat, &ChatPage::terminalWanted, this, [this, agent, repo, folder]() { startAgent(agent, repo, folder); });
    Page page{nullptr, nullptr, repo, folder, QString()};
    page.chat = chat;
    addPage(int(mPages.size()), page);
    return chat;
}

void TerminalPanel::startChat(const QString &agent, const QString &repo, const QString &folder)
{
    emit agentStarted();
    ChatPage *chat = addChat(agent, repo, folder, QString());
    mTabs->setCurrentIndex(find(chat));
    setOpen(true);
    currentChanged();
    chat->setFocus();
    emit changed();
}

void TerminalPanel::addBeside()
{
    const Page page = mPages.value(mTabs->currentIndex());
    if (page.widget()) {
        add(page.repo, folderOf(page), mTabs->currentIndex() + 1);
        mTabs->setCurrentIndex(mTabs->currentIndex() + 1);
        mStack->currentWidget()->setFocus();
        emit changed();
    } else {
        reset();
    }
}

bool TerminalPanel::isTypedIn(const QWidget *page) const
{
    const QWidget *focus = window()->focusWidget();
    return page && focus && (focus == page || page->isAncestorOf(focus)); // It is in a part of a chat
}

void TerminalPanel::remove(int index)
{
    if (index < 0 || index >= mPages.size()) {
        return;
    }
    const bool hadFocus = isTypedIn(mPages[index].widget());
    const Page page = mPages.takeAt(index);
    delete page.shell;
    mStack->removeWidget(page.widget());
    page.widget()->deleteLater(); // It can be what asked for this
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
        if (mPages[i].repo == repo->path() && (mPages[i].chat ? !mPages[i].chat->isBusy() : mPages[i].shell->isInFront())) {
            remove(i);
        }
    }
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
        if (!mPages[i].chat && !repos.removeOne(mPages[i].repo)) {
            others.append(mPages[i].widget());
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
                return page.terminal && page.repo == repo->path() && !others.contains(page.terminal);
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
            if (mPages[i].terminal && mPages[i].repo == repo->path()) {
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
    if (page.chat) {
        page.chat->start();
        return;
    }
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
    const bool hadFocus = isTypedIn(mStack->currentWidget());
    mStack->setCurrentWidget(mPages[index].widget());
    if (hadFocus) {
        mPages[index].widget()->setFocus();
    }
    if (mOpen) {
        mTabs->setTabTextColor(index, QColor());
        start(index);
    }
    emit changed();
}

QString TerminalPanel::updateSession(Page &page)
{
    if (page.chat || !page.shell->isStarted()) {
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
        const bool isWaiting = page.shell && !page.shell->isStarted() && !page.session.agent.isEmpty();
        const QString program = page.chat ? page.chat->chat()->name() : agent.isEmpty() ? page.shell->running() : agent;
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
        const QString shown = isWaiting ? page.session.agent : page.chat ? tr("%1 chat").arg(program) : program;
        name += page.writtenBy.isEmpty() ? QString() : u" · "_s + tr("from %1").arg(page.writtenBy);
        const QString text = (shown.isEmpty() ? name : name + u" · "_s + shown).replace(u'&', "&&"_L1);
        if (mTabs->tabText(i) != text) {
            mTabs->setTabText(i, text);
            mTabs->setTabIcon(i, icon);
        }
        QStringList tip{QDir::toNativeSeparators(folderOf(page))};
        if (page.chat && !page.chat->chat()->title().isEmpty()) {
            tip.prepend(page.chat->chat()->title());
        }
        if (isWaiting) {
            tip.append(tr("%1 goes on with its session when you open this").arg(shown));
        }
        mTabs->setTabToolTip(i, plainTip(tip.join(u'\n')));
        if (isWaiting) {
            summary.append(tr("%1 in %2 goes on when you open it").arg(shown, name));
        }
        if (page.chat && !page.chat->chat()->questions().isEmpty()) {
            summary.append(tr("%1 in %2 asks you something").arg(program, name));
        } else if (page.chat ? page.chat->isBusy() : !program.isEmpty()) {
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
    mReset->setVisible(mOpen);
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
    mOpen = open;
    mButton->setArrowType(open ? Qt::DownArrow : Qt::UpArrow);
    setStyleProperty(mButton, "marked", false);
    if (open && mPages.isEmpty()) {
        reset();
    }
    updatePages();
    if (!mSplitter) {
        return;
    }
    const int all = mSplitter->height();
    const int from = height();
    if (open) {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
        mStack->show();
        mSplitter->handle(1)->setEnabled(true);
        if (mHeight <= barHeight()) {
            mHeight = qRound(all * normalPart);
        }
    } else {
        mHeight = mSlide.state() == QVariantAnimation::Running ? mHeight : from;
    }
    mSlide.stop();
    mSlide.setStartValue(from);
    mSlide.setEndValue(open ? qMin(mHeight, all * 9 / 10) : barHeight());
    mSlide.setDuration(isVisible() ? slideMs : 0);
    mSlide.start();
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
        menu->addAction(tr("Chat with %1").arg(AgentChat::nameOf(agent)), this, [this, agent, repo = page.repo, folder]() { startChat(agent, repo, folder); });
    }
    menu->addSeparator();
    for (const QString &agent : {u"claude"_s, u"codex"_s}) {
        menu->addAction(tr("%1 in a Terminal").arg(AgentChat::nameOf(agent)), this, [this, agent, repo = page.repo, folder]() {
            startAgent(agent, repo, folder);
        });
    }
    popupBelow(menu, mAgent);
}

void TerminalPanel::startAgent(const QString &agent, const QString &repo, const QString &folder)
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
}

void TerminalPanel::openAt(const Repo *repo)
{
    int index = 0;
    while (index < mPages.size() && (!mPages[index].terminal || mPages[index].repo != repo->path())) {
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
        page.chat ? page.chat->showAgain() : page.terminal->colorsChanged();
    }
}

void TerminalPanel::zoomChanged()
{
    for (const Page &page : std::as_const(mPages)) {
        if (page.chat) {
            page.chat->showAgain(); // The terminals see it themselves
        }
    }
}

void TerminalPanel::load(QSettings &settings)
{
    if (settings.contains("terminals/size"_L1)) {
        const int count = settings.beginReadArray("terminals"_L1);
        for (int i = 0; i < count; i++) {
            settings.setArrayIndex(i);
            if (const QString agent = settings.value("chat"_L1).toString(); !AgentChat::nameOf(agent).isEmpty()) {
                addChat(agent, settings.value("repository"_L1).toString(), settings.value("folder"_L1).toString(), settings.value("session"_L1).toString())
                    ->setDraft(settings.value("draft"_L1).toString());
                continue;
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
    if (settings.value("terminalOpen"_L1, false).toBool()) {
        setOpen(true);
    }
}

void TerminalPanel::keep(const QString &tab)
{
    for (int i = 0; i < mPages.size(); i++) {
        const Page &page = mPages[i];
        if (page.chat) {
            continue; // It is started again, and the conversation is loaded
        }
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
    settings.setValue("terminalHeight"_L1, mOpen && isVisible() && mSlide.state() == QVariantAnimation::Stopped ? height() : mHeight);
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
        if (const ChatPage *chat = mPages[i].chat) {
            settings.setValue("chat"_L1, chat->chat()->agent());
            settings.setValue("session"_L1, chat->chat()->session());
            settings.setValue("draft"_L1, chat->draft());
        }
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
    if (page.chat) {
        return page.chat->isBusy() ? page.chat->chat()->name() : QString();
    }
    const QString name = page.shell->running();
    return !name.isEmpty() && isCodingAgent(page.program) ? page.program : name; // It can run in another program
}

QList<TerminalPanel::Program> TerminalPanel::programs() const
{
    QList<Program> list;
    for (int i = 0; i < mPages.size(); i++) {
        const QString text = mTabs->tabText(i).section(u" · "_s, 0, 0).replace("&&"_L1, "&"_L1);
        if (const ChatPage *chat = mPages[i].chat) {
            list.append({mPages[i].chat, chat->chat()->name(), text, true, chat->isBusy()});
        } else if (const QString name = programIn(mPages[i]); !name.isEmpty()) {
            list.append({mPages[i].terminal, name, text, isCodingAgent(name)});
        }
    }
    return list;
}

bool TerminalPanel::paste(QWidget *widget, const QString &text)
{
    if (const int index = find(widget); index >= 0 && mPages[index].chat) {
        if (!mPages[index].chat->send(text)) {
            return false;
        }
        mTabs->setCurrentIndex(index);
        setOpen(true);
        widget->setFocus();
        return true;
    }
    auto *terminal = qobject_cast<Terminal *>(widget);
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
    return page.terminal && !page.isUsed && page.session.agent.isEmpty() && (!page.shell->isStarted() || page.shell->isInFront());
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

bool TerminalPanel::mayEnd(const QString &question)
{
    updateInBackground();
    QStringList names;
    for (const Program &program : programs()) {
        if (program.isBusy) {
            names.append(tr("%1 in %2").arg(program.name, program.place));
        }
    }
    const bool resumes = std::any_of(mPages.cbegin(), mPages.cend(), [](const Page &page) {
        return page.chat ? page.chat->isBusy() : !page.program.isEmpty() && !resumeCommand(page.session).isEmpty();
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

bool TerminalPanel::mayRestart()
{
    QStringList names;
    for (const Page &page : std::as_const(mPages)) {
        if (page.chat && page.chat->isBusy()) {
            names.append(page.chat->chat()->name());
        }
    }
    return names.isEmpty() || confirm(this, tr("Restart"), tr("%1 is working in a chat. A restart stops it, and the conversation goes on from there "
                                                              "when you write to it. Restart anyway?").arg(names.join(", "_L1)));
}

void TerminalPanel::openLink(const Page &page, const QString &link)
{
    if (!page.widget()) {
        return;
    }
    if (link.startsWith("http://"_L1) || link.startsWith("https://"_L1)) {
        QDesktopServices::openUrl(QUrl(link));
        return;
    }
    // Such as src/net.cpp:120, and in Markdown also src/net.cpp#L120 and with a scheme
    static const QRegularExpression parts(u"^(?:file://)?(.*?)(?:(?::|#L)(\\d+))?(?:[:-]L?\\d+)?$"_s);
    const QRegularExpressionMatch match = parts.match(page.chat ? QUrl::fromPercentEncoding(link.toUtf8()) : link);
    QString name = match.captured(1);
    if (name.startsWith("~/"_L1)) {
        name.replace(0, 1, QDir::homePath());
    }
    // Compilers name files from other folders than the one of the shell
    for (const QString &folder : {folderOf(page), page.repo}) {
        const QString path = QDir::cleanPath(QDir(folder).absoluteFilePath(name));
        if (QFileInfo(path).isFile()) {
            const auto repos = mModel->repos();
            const bool isShownHere = std::any_of(repos.cbegin(), repos.cend(), [&](const Repo *repo) { return repo->contains(path); });
            // The text of the link can say something else
            if (!page.chat || isShownHere || confirm(this, tr("Open a File"), tr("Open this file? It is not in a repository of this tab.\n%1")
                                                     .arg(visibleText(QDir::toNativeSeparators(path))))) {
                emit fileWanted(path, match.captured(2).toInt());
            }
            return;
        }
    }
}
