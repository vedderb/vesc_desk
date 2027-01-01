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

#include "chatpanel.h"
#include "actionlog.h"
#include "chatpage.h"
#include "dialogs.h"
#include "filelink.h"
#include "location.h"
#include "menus.h"
#include "lowerpanel.h"
#include "partsplitter.h"
#include "remotechat.h"
#include "repo.h"
#include "repomodel.h"
#include "symbols.h"
#include "tabbar.h"
#include "theme.h"
#include <QActionGroup>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMenu>
#include <QSettings>
#include <QStackedWidget>
#include <QToolButton>
#include <QUrl>
#include <QUuid>

using namespace Qt::StringLiterals;

ChatPanel::ChatPanel(const RepoModel *model, const QString &tab, PartSplitter *splitter, bool isCopy)
    : mModel(model), mTab(tab), mSplitter(splitter), mIsCopy(isCopy)
{
    setObjectName(u"chats"_s);
    setAttribute(Qt::WA_StyledBackground);
    mButton = new QToolButton;
    mButton->setObjectName(u"chatButton"_s);
    mButton->setCheckable(true);
    mButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mButton->setToolTip(tr("Chat with Claude about what is in this tab, at the right side or below.\nA click also hides the chats. They go on then."));
    mTabs = new TabBar;
    mTabs->setTabsClosable(true);
    mTabs->setMovable(true);
    mTabs->setDrawBase(false);
    mTabs->setExpanding(false);
    mTabs->setIconSize(QSize(13, 13));
    mTabs->setFocusPolicy(Qt::NoFocus);
    mAdd = new QToolButton;
    mAdd->setText(u"+"_s);
    mAdd->setToolTip(tr("Another chat, in the folder of this one"));
    mSide = new QToolButton;
    mHide = new QToolButton;
    mHide->setToolTip(tr("Hide the chats. They go on, and the button Chat at the bottom shows them again."));
    mStack = new QStackedWidget;
    mStack->setMinimumHeight(1); // It slides with the terminals

    mBar = new QHBoxLayout;
    mBar->setContentsMargins(4, 0, 4, 0);
    mBar->setSpacing(4);
    mBar->addWidget(mTabs);
    mBar->addWidget(mAdd);
    mBar->addStretch();
    mBar->addWidget(mSide);
    mBar->addWidget(mHide);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(mBar);
    layout->addWidget(mStack, 1);
    hide();
    mSplitter->addWidget(this);

    connect(mButton, &QToolButton::clicked, this, [this]() { mOpen ? setOpen(false) : showPlaces(); });
    connect(mAdd, &QToolButton::clicked, this, &ChatPanel::showAgents);
    connect(mSide, &QToolButton::clicked, this, [this]() { setAtRight(!mAtRight); });
    connect(mHide, &QToolButton::clicked, this, [this]() { setOpen(false); });
    connect(mTabs, &QTabBar::currentChanged, this, &ChatPanel::currentChanged);
    connect(mTabs, &QTabBar::tabCloseRequested, this, &ChatPanel::close);
    connect(mTabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        mChats.move(from, to);
        emit changed();
    });
    connect(mSplitter, &PartSplitter::partChanged, this, &ChatPanel::changed);
    connect(mSplitter, &PartSplitter::draggedAway, this, [this](const QWidget *widget) {
        if (widget == this) {
            setOpen(false);
        } else {
            mSplitter->place(); // The files are always there
        }
    });
    setAtRight(true);
    showAgain();
    updateTabs();
}

ChatPanel::~ChatPanel()
{
    for (const Chat &chat : std::as_const(mChats)) { // All of them end at the same time
        disconnect(chat.page->chat(), nullptr, this, nullptr); // The tabs can be gone
        chat.page->chat()->close();
    }
}

// ---- The chats ----

int ChatPanel::find(const ChatPage *page) const
{
    const auto one = std::find_if(mChats.cbegin(), mChats.cend(), [page](const Chat &chat) { return chat.page == page; });
    return one == mChats.cend() ? -1 : int(one - mChats.cbegin());
}

ChatPage *ChatPanel::add(const QString &agent, const QString &repo, const QString &folder, const QString &session, const QString &id)
{
    auto *copy = !mIsCopy ? nullptr : new RemoteChat(agent, folder);
    auto *page = new ChatPage(copy ? copy : new AgentChat(agent, folder, mTab));
    page->chat()->setSession(session);
    if (copy) {
        connect(copy, &RemoteChat::wanted, this, [this, id](MessageLink::Type type, const QByteArray &bytes) { emit sendWanted(id, type, bytes); });
    }
    connect(page->chat(), &AgentChat::attention, this, [this, page]() { point(page); });
    connect(page->chat(), &AgentChat::stateChanged, this, &ChatPanel::updateTabs);
    connect(page->chat(), &AgentChat::questionsChanged, this, &ChatPanel::updateTabs);
    connect(page, &ChatPage::changed, this, &ChatPanel::changed);
    connect(page, &ChatPage::fileWanted, this, &ChatPanel::openFile);
    connect(page, &ChatPage::linkClicked, this, [this, page](const QString &link) { openLink(mChats.value(find(page)), link); });
    connect(page, &ChatPage::terminalWanted, this, [this, repo, folder](const QString &task) { emit terminalWanted(task, repo, folder); });
    mChats.append({page, repo, folder, id});
    mStack->addWidget(page);
    mTabs->addTab(QString());
    updateTabs();
    return page;
}

void ChatPanel::start(const QString &agent, const QString &repo, const QString &folder)
{
    ActionLog::add(u"chat"_s, {{u"agent"_s, agent}});
    emit started();
    ChatPage *page = add(agent, repo, folder, QString(), QUuid::createUuid().toString(QUuid::Id128));
    mTabs->setCurrentIndex(find(page));
    setOpen(true);
    page->setFocus();
    emit changed();
}

void ChatPanel::close(int index)
{
    const Chat chat = mChats.value(index);
    if (chat.page && (!chat.page->isBusy() || confirm(this, tr("Close the Chat"), tr("%1 is still working. Stop it?").arg(chat.page->chat()->name())))) {
        remove(find(chat.page)); // It can be at another place when the user has answered
    }
}

void ChatPanel::remove(int index)
{
    if (index < 0) {
        return;
    }
    const bool hadFocus = isAncestorOf(window()->focusWidget());
    ChatPage *page = mChats.takeAt(index).page;
    mStack->removeWidget(page);
    page->deleteLater();
    mTabs->removeTab(index);
    updateTabs();
    if (mChats.isEmpty()) {
        setOpen(false, hadFocus); // It can be closed in another window, while the user is somewhere else
    } else {
        currentChanged();
        if (hadFocus) {
            mStack->currentWidget()->setFocus();
        }
    }
    emit changed();
}

void ChatPanel::removeRepo(const Repo *repo)
{
    for (int i = int(mChats.size()) - 1; i >= 0; i--) {
        if (mChats[i].repo == repo->path() && !mChats[i].page->isBusy()) {
            remove(i);
        }
    }
}

void ChatPanel::currentChanged()
{
    const int index = mTabs->currentIndex();
    if (index < 0 || index >= mChats.size()) {
        return;
    }
    mStack->setCurrentWidget(mChats[index].page);
    if (mOpen) {
        mTabs->setTabTextColor(index, QColor());
        mChats[index].page->start();
    }
    emit changed();
}

QString ChatPanel::nameOf(const Chat &chat) const
{
    const auto repos = mModel->repos();
    const auto repo = std::find_if(repos.cbegin(), repos.cend(), [&](const Repo *one) { return one->path() == chat.repo; });
    return repo == repos.cend() ? QFileInfo(chat.folder).fileName() : (*repo)->name();
}

void ChatPanel::updateTabs()
{
    bool asks = false, isWorking = false;
    for (int i = 0; i < mChats.size(); i++) {
        const Chat &chat = mChats[i];
        const AgentChat *agent = chat.page->chat();
        asks = asks || agent->isAsking();
        isWorking = isWorking || chat.page->isBusy();
        mTabs->setTabText(i, buttonText(agent->name() + u" · "_s + nameOf(chat)));
        QColor color;
        for (const Repo *repo : mModel->repos()) {
            if (repo->path() == chat.repo) {
                color = repo->color();
            }
        }
        mTabs->setTabIcon(i, symbolIcon(u"comment"_s, color)); // The terminals have a square
        const QString folder = QDir::toNativeSeparators(chat.folder);
        mTabs->setTabToolTip(i, plainTip(agent->title().isEmpty() ? folder : agent->title() + u'\n' + folder));
    }
    mButton->setText(mOpen || !(asks || isWorking) ? tr("Chat") : asks ? tr("Chat · asks you something") : tr("Chat · working"));
    mButton->setChecked(mOpen); // A click changes it before anything is done
}

void ChatPanel::point(const ChatPage *page)
{
    if (!mOpen) {
        setStyleProperty(mButton, "marked", true);
    }
    const int index = find(page);
    if (index >= 0 && (!mOpen || mStack->currentWidget() != page)) {
        mTabs->setTabTextColor(index, colors().accentText);
    }
}

void ChatPanel::showAgents()
{
    const Chat chat = mChats.value(mTabs->currentIndex());
    auto *menu = makeMenu(this);
    addMenuTitle(menu, tr("In %1").arg(nameOf(chat)));
    for (const QString &agent : {u"claude"_s, u"codex"_s}) {
        menu->addAction(tr("Chat with %1").arg(AgentChat::nameOf(agent)), this, [this, agent, chat]() { start(agent, chat.repo, chat.folder); });
    }
    popupBelow(menu, mAdd);
}

bool ChatPanel::send(ChatPage *page, const QString &text)
{
    const int index = find(page);
    if (index < 0 || !page->send(text)) {
        return false;
    }
    mTabs->setCurrentIndex(index);
    setOpen(true);
    page->setFocus();
    return true;
}

const ChatPanel::Chat *ChatPanel::find(const QString &id) const
{
    const auto one = std::find_if(mChats.cbegin(), mChats.cend(), [&](const Chat &chat) { return chat.id == id; });
    return one == mChats.cend() ? nullptr : &*one;
}

void ChatPanel::connected()
{
    for (const Chat &chat : std::as_const(mChats)) {
        if (auto *copy = qobject_cast<RemoteChat *>(chat.page->chat())) {
            copy->connected();
        }
    }
}

void ChatPanel::tryAgain()
{
    for (const Chat &chat : std::as_const(mChats)) {
        const AgentChat::State state = chat.page->chat()->state();
        if (state == AgentChat::Missing || state == AgentChat::LoggedOut) {
            chat.page->chat()->start();
        }
    }
}

QStringList ChatPanel::working() const
{
    QStringList names;
    for (const Chat &chat : mChats) {
        if (chat.page->isBusy()) {
            names.append(tr("%1 in %2").arg(chat.page->chat()->name(), nameOf(chat)));
        }
    }
    return names;
}

bool ChatPanel::mayRestart()
{
    const QStringList names = working();
    return names.isEmpty() || confirm(this, tr("Restart"), tr("Working in a chat: %1. A restart stops it, and the conversation goes on from there "
                                                              "when you write to it. Restart anyway?").arg(names.join(", "_L1)));
}

void ChatPanel::openLink(const Chat &chat, const QString &link)
{
    if (link.startsWith("http://"_L1) || link.startsWith("https://"_L1)) {
        QDesktopServices::openUrl(QUrl(link));
        return;
    }
    auto *copy = chat.page ? qobject_cast<RemoteChat *>(chat.page->chat()) : nullptr;
    if (copy) {
        copy->openLink(link); // Only the other computer knows the files
        return;
    }
    const FileLink file = FileLink::find(QUrl::fromPercentEncoding(link.toUtf8()), {chat.folder, chat.repo});
    if (!file.path.isEmpty()) {
        openFile(file.path, file.line);
    }
}

void ChatPanel::openFile(const QString &path, int line)
{
    const QString clean = QDir::cleanPath(path);
    const auto repos = mModel->repos();
    const bool isShownHere = std::any_of(repos.cbegin(), repos.cend(), [&](const Repo *repo) { return repo->contains(clean); });
    // The text of a link can say something else, and the program for the file can do more than show it
    if (isShownHere || mIsCopy || confirm(this, tr("Open a File"), tr("Open this file? It is not in a repository of this tab, so the program that the system has for it "
                                                           "is started.\n%1").arg(visibleText(QDir::toNativeSeparators(clean))))) {
        emit fileWanted(clean, line);
    }
}

// ---- Where it is ----

void ChatPanel::setOpen(bool open, bool giveFocus)
{
    open = open && !mChats.isEmpty();
    if (open != mOpen) {
        mOpen = open;
        setShown(open);
        setStyleProperty(mButton, "marked", false);
        if (open) {
            currentChanged();
        } else if (giveFocus) {
            emit closed();
        }
        emit changed();
    }
    updateTabs();
}

void ChatPanel::setShown(bool shown)
{
    if (mIsGuest) {
        mLower->showGuest(shown);
    } else {
        setVisible(shown && mAtRight);
        mSplitter->place();
    }
}

void ChatPanel::toggle()
{
    const bool isTypedIn = isAncestorOf(window()->focusWidget());
    setOpen(!mOpen || !isTypedIn);
    if (mOpen && mStack->currentWidget()) {
        mStack->currentWidget()->setFocus();
    }
}

void ChatPanel::showPlaces()
{
    mButton->setChecked(false); // Until it is open
    auto *menu = makeMenu(this);
    addMenuTitle(menu, tr("Show the chat"));
    auto *group = new QActionGroup(menu);
    for (const bool right : {true, false}) {
        QAction *action = addMenuChoice(group, right ? tr("At the Right Side") : tr("Below"), right == mAtRight);
        connect(action, &QAction::triggered, this, [this, right]() {
            setAtRight(right);
            emit openWanted();
        });
        menu->addAction(action);
    }
    const QSize size = menu->sizeHint();
    menu->popup(mButton->mapToGlobal(QPoint(mButton->width() - size.width(), -size.height())));
}

void ChatPanel::setAtRight(bool right)
{
    const bool hadFocus = isAncestorOf(window()->focusWidget());
    mAtRight = right;
    settle();
    mSide->setIcon(symbolIcon(right ? u"below"_s : u"at-right"_s));
    mSide->setToolTip(right ? tr("Put the chats below, beside the terminals") : tr("Put the chats at the right side of the files"));
    if (mOpen) {
        setShown(true);
        if (hadFocus) {
            mStack->currentWidget()->setFocus();
        }
        emit changed();
    }
}

void ChatPanel::settle()
{
    const bool isGuest = mLower && !mAtRight;
    if (isGuest == mIsGuest) {
        return;
    }
    mIsGuest = isGuest;
    if (mIsGuest) {
        mLower->setGuest(this, mBar);
    } else {
        leave();
    }
}

void ChatPanel::leave()
{
    mLower->setGuest(nullptr, nullptr);
    mSplitter->addWidget(this);
}

void ChatPanel::setLower(LowerPanel *lower)
{
    if (lower == mLower) {
        return;
    }
    if (mIsGuest) {
        mIsGuest = false;
        leave();
    }
    if (mLower) {
        mLower->disconnect(this);
    }
    mLower = lower;
    if (mLower) {
        connect(mLower, &LowerPanel::guestDraggedAway, this, [this]() { setOpen(false); });
    }
    settle();
    setShown(mOpen);
}

void ChatPanel::showAgain()
{
    mButton->setIcon(symbolIcon(u"comment"_s));
    mSide->setIcon(symbolIcon(mAtRight ? u"below"_s : u"at-right"_s));
    mHide->setIcon(symbolIcon(u"close"_s));
    mStack->setMinimumWidth(fontMetrics().averageCharWidth() * 42); // The row with the buttons needs that
    for (const Chat &chat : std::as_const(mChats)) {
        chat.page->showAgain();
    }
}

// ---- What is saved ----

void ChatPanel::load(QSettings &settings)
{
    // Before they had a panel of their own they were among the terminals
    const bool isOld = !settings.contains("chats/size"_L1);
    const int count = settings.beginReadArray(isOld ? "terminals"_L1 : "chats"_L1);
    for (int i = 0; i < count; i++) {
        settings.setArrayIndex(i);
        const QString agent = settings.value(isOld ? "chat"_L1 : "agent"_L1).toString();
        if (!AgentChat::nameOf(agent).isEmpty()) {
            const QString id = settings.value("id"_L1).toString();
            add(agent, settings.value("repository"_L1).toString(), settings.value("folder"_L1).toString(), settings.value("session"_L1).toString(),
                id.isEmpty() || find(id) ? QUuid::createUuid().toString(QUuid::Id128) : id)->setDraft(settings.value("draft"_L1).toString());
        }
    }
    settings.endArray();
    takeDrafts(settings);
    mSplitter->setPart(settings.value("chatWidth"_L1, mSplitter->part()).toDouble());
    setAtRight(settings.value("chatAtRight"_L1, true).toBool());
    mTabs->setCurrentIndex(qBound(0, settings.value("chat"_L1, 0).toInt(), qMax(0, mTabs->count() - 1)));
    setOpen(settings.value("chatOpen"_L1, isOld).toBool());
}

void ChatPanel::save(QSettings &settings) const
{
    settings.setValue("chatOpen"_L1, mOpen);
    settings.setValue("chatAtRight"_L1, mAtRight);
    settings.setValue("chatWidth"_L1, mSplitter->part());
    settings.setValue("chat"_L1, mTabs->currentIndex());
    settings.remove("chats"_L1);
    settings.beginWriteArray("chats"_L1, int(mChats.size()));
    for (int i = 0; i < mChats.size(); i++) {
        settings.setArrayIndex(i);
        settings.setValue("agent"_L1, mChats[i].page->chat()->agent());
        settings.setValue("repository"_L1, mChats[i].repo);
        settings.setValue("folder"_L1, mChats[i].folder);
        settings.setValue("session"_L1, mChats[i].page->chat()->session());
        settings.setValue("id"_L1, mChats[i].id);
    }
    settings.endArray();
    settings.remove("drafts"_L1);
    for (const Chat &chat : mChats) {
        if (!chat.page->draft().isEmpty()) {
            settings.setValue(u"drafts/"_s + chat.id, chat.page->draft());
        }
    }
}

void ChatPanel::takeDrafts(const QSettings &settings)
{
    for (const Chat &chat : std::as_const(mChats)) {
        const QString key = u"drafts/"_s + chat.id;
        const QString draft = settings.value(key).toString();
        if (settings.contains(key) && draft != chat.page->draft()) {
            chat.page->setDraft(draft);
        }
    }
}

void ChatPanel::take(QSettings &settings)
{
    QList<Chat> wanted;
    QStringList agents;
    const int count = settings.beginReadArray("chats"_L1);
    for (int i = 0; i < count; i++) {
        settings.setArrayIndex(i);
        const QString agent = settings.value("agent"_L1).toString();
        if (!AgentChat::nameOf(agent).isEmpty()) {
            wanted.append({nullptr, settings.value("repository"_L1).toString(), settings.value("folder"_L1).toString(), settings.value("id"_L1).toString()});
            agents.append(agent);
        }
    }
    settings.endArray();
    for (int i = int(mChats.size()) - 1; i >= 0; i--) {
        if (std::none_of(wanted.cbegin(), wanted.cend(), [&](const Chat &chat) { return chat.id == mChats[i].id; })) {
            remove(i);
        }
    }
    for (int i = 0; i < wanted.size(); i++) {
        if (!find(wanted[i].id)) {
            add(agents[i], wanted[i].repo, wanted[i].folder, QString(), wanted[i].id);
        }
        mTabs->moveTab(find(find(wanted[i].id)->page), i);
    }
    for (const Chat &chat : std::as_const(mChats)) {
        if (!settings.contains(u"drafts/"_s + chat.id) && !chat.page->draft().isEmpty()) {
            chat.page->setDraft(QString()); // It was sent
        }
    }
    takeDrafts(settings);
}
