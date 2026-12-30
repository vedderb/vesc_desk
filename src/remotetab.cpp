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

#include "remotetab.h"
#include "chatpage.h"
#include "chatpanel.h"
#include "config.h"
#include "dialogs.h"
#include "remotechat.h"
#include "remotesource.h"
#include "shell.h"
#include "tabbar.h"
#include "terminal.h"
#include "theme.h"
#include "workspace.h"
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QSysInfo>
#include <QToolButton>
#include <QUrl>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace {

constexpr int aliveMs = 5000;
constexpr int firstRetryMs = 1000, longestRetryMs = 15000;
constexpr qsizetype largestMessage = 256 << 20; // The other program can have much history
constexpr qsizetype longestStart = 1 << 20;

// With its own settings, so that names, keys and ports from ~/.ssh/config work
QStringList sshCommand(const QString &address, bool canAsk)
{
    // SSH wants the port apart, and no brackets
    static const QRegularExpression withPort(u"^([^:]+@)?(?:\\[([^\\]]+)\\]|([^:]+))(?::(\\d+))?$"_s);
    const QRegularExpressionMatch match = withPort.match(address);
    const QString computer = match.hasMatch() ? match.captured(1) + match.captured(2) + match.captured(3) : address;
    QStringList command{u"ssh"_s, u"-T"_s, u"-a"_s, u"-x"_s};
    for (const QString &option : {u"ClearAllForwardings=yes"_s, u"ConnectTimeout=10"_s, u"ServerAliveInterval=3"_s, u"ServerAliveCountMax=2"_s,
                                  u"EscapeChar=none"_s, canAsk ? u"BatchMode=no"_s : u"BatchMode=yes"_s}) {
        command << u"-o"_s << option;
    }
    if (!match.captured(4).isEmpty()) {
        command << u"-p"_s << match.captured(4);
    }
    return command << u"--"_s << computer << u"exec ~/.local/share/repowatch/repowatch link"_s;
}

} // namespace

QString RemoteTab::newState(const QString &address)
{
    const QString file = u"%1/tabs/computer-%2.repowatch"_s.arg(configFolder(), QUuid::createUuid().toString(QUuid::Id128).left(12));
    QSettings(file, QSettings::IniFormat).setValue("address"_L1, address);
    return file;
}

// The file can come from anybody, and it is only a computer when it was made here
QString RemoteTab::addressIn(const QString &stateFile)
{
    const QString address = QFileInfo(stateFile).absoluteFilePath().startsWith(QDir::cleanPath(configFolder()) + u"/tabs/computer-"_s)
                                ? QSettings(stateFile, QSettings::IniFormat).value("address"_L1).toString() : QString();
    return isAddress(address) ? address : QString();
}

bool RemoteTab::isAddress(const QString &text)
{
    static const QRegularExpression address(u"\\A[\\w.][\\w.@:%\\[\\]-]*\\z"_s, QRegularExpression::UseUnicodePropertiesOption);
    return address.match(text).hasMatch();
}

RemoteTab::RemoteTab(const QString &stateFile, QWidget *parent) : Tab(parent), mFile(stateFile), mId(QUuid::createUuid().toString(QUuid::Id128)),
      mAddress(addressIn(stateFile))
{
    setFocusPolicy(Qt::StrongFocus);
    auto makeTabs = []() {
        auto *tabs = new TabBar;
        tabs->setDrawBase(false);
        tabs->setExpanding(false);
        tabs->setFocusPolicy(Qt::NoFocus);
        return tabs;
    };
    mPlaceTabs = makeTabs();
    mState = new QLabel;
    mState->setObjectName(u"hint"_s);
    mState->setTextFormat(Qt::PlainText);
    mState->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    mState->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mConnect = new QPushButton(tr("Connect"));
    mConnect->setToolTip(tr("Connect with SSH, which can ask for your password"));
    QSizePolicy policy = mConnect->sizePolicy();
    policy.setRetainSizeWhenHidden(true); // Nothing moves
    mConnect->setSizePolicy(policy);
    auto *top = new QHBoxLayout;
    top->setContentsMargins(4, 0, 4, 0);
    top->setSpacing(4);
    top->addWidget(mPlaceTabs);
    top->addWidget(mState, 1);
    top->addWidget(mConnect);

    mButton = new QToolButton;
    mButton->setObjectName(u"terminalButton"_s);
    mButton->setText(tr("Terminal"));
    mButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    mButton->setArrowType(Qt::UpArrow);
    mButton->setToolTip(tr("Show or hide the terminals (F12). Programs in them go on when they are hidden."));
    mButtons = new QWidget;
    auto *buttons = new QHBoxLayout(mButtons);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(4);
    buttons->addWidget(mButton);
    mTabs = makeTabs();
    mTabs->setTabsClosable(true);
    mAdd = new QToolButton;
    mAdd->setText(u"+"_s);
    mAdd->setToolTip(tr("Another terminal in the folder of this one (Ctrl+Shift+T)"));
    mSummary = new QLabel;
    mSummary->setObjectName(u"hint"_s);
    mSummary->setTextFormat(Qt::PlainText);
    mSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 0, 4, 0);
    bar->setSpacing(4);
    bar->addWidget(mButtons);
    bar->addWidget(mTabs);
    bar->addWidget(mAdd);
    bar->addWidget(mSummary, 1);
    mStack = new QStackedWidget;
    mBottom = new QWidget;
    mBottom->setObjectName(u"terminals"_s);
    mBottom->setAttribute(Qt::WA_StyledBackground);
    auto *bottom = new QVBoxLayout(mBottom);
    bottom->setContentsMargins(0, 0, 0, 0);
    bottom->setSpacing(0);
    bottom->addLayout(bar);
    bottom->addWidget(mStack, 1);

    mWork = new QStackedWidget;
    mWork->addWidget(new QWidget); // While there is nothing yet
    mParts = new QSplitter(Qt::Vertical);
    mParts->addWidget(mWork);
    mParts->addWidget(mBottom);
    mParts->setStretchFactor(0, 1);
    mParts->setChildrenCollapsible(false);
    mAll = new QStackedWidget;
    mAll->addWidget(mParts);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top);
    layout->addWidget(mAll, 1);

    mSource = RemoteSource::make();
    connect(mButton, &QToolButton::clicked, this, [this]() { showTerminals(!mOpen); });
    connect(qApp, &QApplication::focusChanged, this, [this](const QWidget *, const QWidget *now) {
        if (now && mParts->isAncestorOf(now)) {
            mIsInTerminals = mBottom->isAncestorOf(now);
        }
    });
    connect(mConnect, &QPushButton::clicked, this, [this]() { connectNow(true); });
    connect(mAdd, &QToolButton::clicked, this, &RemoteTab::add);
    connect(mTabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0) {
            select(mTabs->tabData(index).toInt());
        }
    });
    connect(mTabs, &QTabBar::tabCloseRequested, this, &RemoteTab::closeTerminal);
    connect(mPlaceTabs, &QTabBar::currentChanged, this, [this](int index) { showPlace(mPlaceTabs->tabData(index).toString(), true); });
    connect(new QShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_T, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated,
            this, &RemoteTab::add);
    connect(new QShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_W, mBottom, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated,
            this, [this]() { closeTerminal(mTabs->currentIndex()); });
    mRetryTimer.setSingleShot(true);
    connect(&mRetryTimer, &QTimer::timeout, this, [this]() { connectNow(false); });
    mAliveTimer.setInterval(aliveMs);
    connect(&mAliveTimer, &QTimer::timeout, this, [this]() {
        if (mLink) {
            mLink->send(MessageLink::Alive);
        }
    });

    const QSettings state(mFile, QSettings::IniFormat);
    mPlace = state.value("place"_L1).toString();
    mWantedNumber = state.value("terminal"_L1).toInt();
    mSizes = state.value("sizes"_L1).toByteArray();
    showTerminals(state.value("terminals"_L1).toBool());
    fillTabs();
    mRetryTimer.start(0);
}

RemoteTab::~RemoteTab()
{
    mSource->setLink(nullptr);
    mSource->close();
    delete std::exchange(mLink, nullptr);
    delete std::exchange(mSsh, nullptr); // Nothing comes from it while the terminals are removed
    for (const Place &place : std::as_const(mPlaces)) {
        delete place.workspace;
    }
}

void RemoteTab::saveAll()
{
    QSettings state(mFile, QSettings::IniFormat);
    state.setValue("place"_L1, mPlace);
    const QList<RemoteTerminal> terminals = terminalsIn(mPlace);
    for (int i = 0; i < terminals.size(); i++) {
        mWantedNumber = terminals[i].id == mCurrent.value(mPlace) ? i : mWantedNumber;
    }
    state.setValue("terminal"_L1, mWantedNumber);
    state.setValue("terminals"_L1, mOpen);
    state.setValue("sizes"_L1, mOpen ? mParts->saveState() : mSizes);
    if (Workspace *tab = workspace()) {
        tab->saveAll();
        const QSettings own(tab->file(), QSettings::IniFormat);
        for (const QString &key : {u"splitter"_s, u"chatWidth"_s, u"chatOpen"_s}) {
            if (key != "chatOpen"_L1 || !tab->chats()->isEmpty()) {
                state.setValue(key, own.value(key));
            }
        }
    }
}

void RemoteTab::refresh()
{
    if (!mLink && mConnect->isVisible() && mRetryTimer.isActive()) {
        mRetryTimer.start(0); // The user is back, so they do not have to wait
    }
}

void RemoteTab::zoomChanged()
{
    for (const Place &place : std::as_const(mPlaces)) {
        if (place.workspace) {
            place.workspace->zoomChanged();
        }
    }
    showTerminals(mOpen); // The bar has another height
}

const Commands &RemoteTab::commands() const
{
    return workspace() ? workspace()->commands() : mCommands;
}

void RemoteTab::colorsChanged()
{
    for (Terminal *terminal : std::as_const(mShown)) {
        terminal->colorsChanged();
    }
    for (const Place &place : std::as_const(mPlaces)) {
        if (place.workspace) {
            place.workspace->colorsChanged();
        }
    }
    fillTabs();
}

void RemoteTab::focusInEvent(QFocusEvent *event)
{
    Tab::focusInEvent(event);
    if (mQuestions && mAll->currentWidget() == mQuestions) {
        mQuestions->setFocus();
    } else if (mIsInTerminals && current() && current()->isEnabled()) {
        giveKeyboard(current(), true);
    } else if (!mIsInTerminals && workspace() && workspace()->isEnabled()) {
        workspace()->setFocus();
    }
}

bool RemoteTab::hasKeyboard() const
{
    const QWidget *now = QApplication::focusWidget();
    return now && (now == this || isAncestorOf(now));
}

void RemoteTab::giveKeyboard(QWidget *widget, bool now)
{
    const bool isWritten = std::any_of(mTerminals.cbegin(), mTerminals.cend(), [&](const RemoteTerminal &one) {
        return !one.writtenBy.isEmpty() && mShown.value(one.id) == widget;
    });
    if (now) {
        (isWritten ? mAdd : widget)->setFocus(); // The next Enter must not run what an agent wrote
    } else if (QWidget *last = focusWidget()) {
        last->clearFocus(); // It is not in front any more when the user comes back to this tab
    }
}

// ---- The connection ----

void RemoteTab::showState(const QString &text, bool canConnect)
{
    mState->setText(text);
    mState->setToolTip(plainTip(text));
    mConnect->setVisible(canConnect);
    mAdd->setVisible(mOpen);
    mAdd->setEnabled(mLink);
}

void RemoteTab::connectNow(bool canAsk)
{
    mRetryTimer.stop();
    delete std::exchange(mSsh, nullptr);
    delete std::exchange(mQuestions, nullptr);
    mSaid.clear();
    mStart.clear();
    mError.clear();
    mCanAsk = canAsk;
    mSsh = new Shell(this);
    mQuestions = new Terminal;
    mAll->addWidget(mQuestions);
    connect(mSsh, &Shell::received, mQuestions, &Terminal::receive);
    connect(mQuestions, &Terminal::typed, mSsh, &Shell::write);
    connect(mQuestions, &Terminal::cellsChanged, mSsh, &Shell::setSize);
    connect(mSsh, &Shell::received, this, [this](const QByteArray &bytes) {
        constexpr qsizetype most = 20000;
        mSaid = (mSaid + bytes).right(most);
        if (mCanAsk && !mLink && mAll->currentWidget() != mQuestions) {
            const bool hadFocus = hasKeyboard();
            mAll->setCurrentWidget(mQuestions);
            giveKeyboard(mQuestions, hadFocus);
        }
    });
    connect(mSsh, &Shell::ended, this, [this, ssh = QPointer(mSsh)]() {
        if (ssh && ssh == mSsh) { // And not one that came after it
            ended();
        }
    }, Qt::QueuedConnection);
    showState(tr("Connecting to %1…").arg(mAddress), false);
    if (!mSsh->start(QDir::homePath(), mQuestions->cells(), sshCommand(mAddress, canAsk), true)) {
        mSaid = tr("SSH does not start: %1").arg(mSsh->error()).toUtf8();
        mQuestions->receive(mSaid);
        ended();
        return;
    }
    connect(mSsh->process(), &QProcess::readyReadStandardOutput, this, &RemoteTab::readStart);
    if (canAsk) {
        mQuestions->setFocus();
    }
}

void RemoteTab::readStart()
{
    if (mLink) {
        return;
    }
    QProcess *process = mSsh->process();
    const bool isThere = mStart.endsWith(linkStart);
    while (!mStart.endsWith(linkStart) && process->bytesAvailable() > 0 && mStart.size() < longestStart) {
        mStart += process->read(1); // The shell there can write something before it
    }
    if (!mStart.endsWith(linkStart)) {
        return;
    } else if (!isThere) {
        const QJsonObject request{{u"command"_s, u"link"_s}, {u"version"_s, linkVersion}, {u"name"_s, QSysInfo::machineHostName()},
                                  {u"id"_s, mId}};
        process->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    }
    if (!process->canReadLine()) {
        return;
    }
    const QJsonObject answer = QJsonDocument::fromJson(process->readLine()).object();
    if (!answer["ok"_L1].toBool()) {
        mError = answer["text"_L1].toString();
        process->closeWriteChannel(); // It ends then
        return;
    }
    mTries = 0;
    mLink = new MessageLink(process, largestMessage, this);
    connect(mLink, &MessageLink::received, this, &RemoteTab::handle);
    connect(mLink, &MessageLink::broken, process, &QProcess::kill);
    if (const QString run = answer["run"_L1].toString(); run != mRun) {
        removeTerminals();
        mRun = run;
    }
    const bool hadFocus = hasKeyboard();
    for (auto it = mShown.cbegin(); it != mShown.cend(); ++it) {
        it.value()->setEnabled(true);
        mLink->send(MessageLink::Watch, qint32(it.key()), it.value()->fittingCells());
    }
    for (Place &place : mPlaces) {
        place.isAsked = false; // What is there now counts
        place.peer.startAgain();
    }
    mSource->setLink(mLink);
    mAll->setCurrentWidget(mParts);
    mAliveTimer.start();
    showState(QString(), false);
    showPlace(mPlace);
    if (hadFocus) {
        setFocus();
    }
    mLink->read();
}

void RemoteTab::ended()
{
    const bool wasConnected = mLink, wasInTerminals = mIsInTerminals;
    mSource->setLink(nullptr);
    delete std::exchange(mLink, nullptr);
    mAliveTimer.stop();
    const bool hadFocus = hasKeyboard();
    for (Place &place : mPlaces) {
        place.isThere = false;
        if (place.workspace) {
            place.workspace->setEnabled(false);
            place.workspace->agents()->disconnected();
        }
    }
    for (Terminal *terminal : std::as_const(mShown)) {
        terminal->setEnabled(false); // It is gray, and nothing that is typed gets lost on the way
    }
    mIsInTerminals = wasInTerminals;
    if (hadFocus) {
        setFocus();
    }
    // It would only fail again, and ask or be locked out in the end
    const bool needsUser = !wasConnected && (mSaid.contains("Permission denied") || mSaid.contains("Host key verification failed")
                                             || mSaid.contains("Too many authentication failures"));
    if (!wasConnected && !needsUser && mError.isEmpty() && mSsh && mSsh->process() && mSsh->process()->exitCode() == 127) {
        mError = tr("RepoWatch on %1 does not let other computers in. Turn that on at its Home tab.").arg(mAddress);
    }
    if (needsUser || (mCanAsk && !wasConnected)) {
        mAll->setCurrentWidget(mQuestions); // With what SSH said
        showState(!mError.isEmpty() ? mError : needsUser && !mCanAsk ? tr("%1 needs you to log in").arg(mAddress) : tr("Not connected"), true);
        return;
    }
    const int wait = qMin(firstRetryMs << qMin(mTries++, 10), longestRetryMs);
    showState(wasConnected ? tr("The connection to %1 is lost. Trying again…").arg(mAddress)
              : tr("%1 Trying again…").arg(mError.isEmpty() ? tr("%1 can not be reached.").arg(mAddress) : mError), true);
    mRetryTimer.start(wait);
}

void RemoteTab::handle(MessageLink::Type type, const QByteArray &bytes)
{
    qint32 id = 0;
    QByteArray part;
    if (type == MessageLink::Terminals) {
        if (QList<RemoteTerminal> terminals; readMessage(bytes, terminals)) {
            setTerminals(terminals);
        }
    } else if (type == MessageLink::Tabs) {
        QList<RemotePlace> places;
        if (QString front; readMessage(bytes, places, front)) {
            setPlaces(places, front);
        }
    } else if (type == MessageLink::State) {
        takeState(bytes);
    } else if (type == MessageLink::StateTaken) {
        quint32 number = 0;
        if (QString tab; readMessage(bytes, tab, number) && find(tab)) {
            find(tab)->peer.wasTaken(number);
        }
    } else if (type == MessageLink::Repository) {
        QString tab;
        RemoteState state;
        if (readMessage(bytes, tab, part) && readMessage(qUncompress(part), state) && find(tab) && find(tab)->workspace) {
            const QList<Repo *> repos = find(tab)->workspace->model()->repos();
            for (Repo *repo : repos) {
                if (repo->path() == state.path) {
                    repo->setAbout(state.about);
                    repo->take(state.compare, state.state);
                }
            }
        }
    } else if (type == MessageLink::ChatHead || type == MessageLink::ChatEntries || type == MessageLink::ChatQuestions || type == MessageLink::ChatTaken) {
        QString tab, chat;
        if (readMessage(bytes, tab, chat, part) && find(tab) && find(tab)->workspace) {
            const ChatPanel::Chat *found = find(tab)->workspace->chats()->find(chat);
            if (auto *copy = found ? qobject_cast<RemoteChat *>(found->page->chat()) : nullptr) {
                copy->take(type, part);
            }
        }
    } else if (type == MessageLink::AgentsNow) {
        QString tab;
        if (Agents::State state; readMessage(bytes, tab, state) && find(tab) && find(tab)->workspace) {
            find(tab)->workspace->takeAgents(state);
        }
    } else if (type == MessageLink::AgentTold) {
        QString tab;
        quint32 number = 0;
        if (bool isTaken = false; readMessage(bytes, tab, number, isTaken) && find(tab) && find(tab)->workspace) {
            find(tab)->workspace->agents()->sent(number, isTaken ? Agents::Taken : Agents::NotTaken);
        }
    } else if (type == MessageLink::Answer) {
        mSource->answered(bytes);
    } else if (type == MessageLink::File) {
        QString path;
        if (readMessage(bytes, path, id) && !path.isEmpty() && workspace()) {
            workspace()->showFile(path, id);
        }
    } else if (type == MessageLink::Added && readMessage(bytes, id)) {
        select(id, false);
    } else if (type == MessageLink::Size) {
        if (QSize cells; readMessage(bytes, id, cells) && mShown.contains(id)) {
            mShown[id]->setFixedCells(cells);
        }
    } else if ((type == MessageLink::Output || type == MessageLink::Screen) && readMessage(bytes, id, part) && mShown.contains(id)) {
        mLink->send(MessageLink::Taken, id, qint64(part.size()));
        if (type == MessageLink::Output) {
            mShown[id]->receive(part);
        } else if (!mShown[id]->restore(qUncompress(part))) {
            mShown[id]->receive(tr("This terminal can not be shown here. The two computers can have different versions of RepoWatch.").toUtf8());
        }
    }
}

// ---- The tabs ----

RemoteTab::Place *RemoteTab::find(const QString &id)
{
    const auto found = std::find_if(mPlaces.begin(), mPlaces.end(), [&](const Place &place) { return place.id == id; });
    return found == mPlaces.end() ? nullptr : &*found;
}

Workspace *RemoteTab::workspace() const
{
    const auto found = std::find_if(mPlaces.cbegin(), mPlaces.cend(), [this](const Place &place) { return place.id == mPlace; });
    return found == mPlaces.cend() ? nullptr : found->workspace;
}

void RemoteTab::setPlaces(const QList<RemotePlace> &places, const QString &front)
{
    QList<Place> before = std::exchange(mPlaces, {});
    for (const RemotePlace &place : places) {
        const auto same = std::find_if(before.begin(), before.end(), [&](const Place &one) { return one.id == place.id; });
        mPlaces.append(same == before.end() ? Place{place.id, {}, {}} : before.takeAt(same - before.begin()));
        mPlaces.last().title = place.title;
        mPlaces.last().place = place.place;
    }
    const bool hadFocus = hasKeyboard();
    for (const Place &closed : std::as_const(before)) {
        mCurrent.remove(closed.id);
        if (closed.workspace) {
            closed.workspace->hide();
            closed.workspace->chats()->button()->deleteLater(); // It is not in there
            closed.workspace->deleteLater(); // It can have a menu or a question open
        }
    }
    if (!find(mPlace)) {
        mWantedNumber = 0;
    }
    showPlace(find(mPlace) ? mPlace : find(front) ? front : mPlaces.isEmpty() ? QString() : mPlaces[0].id);
    if (hadFocus && !hasKeyboard()) {
        setFocus();
    }
    showHint();
}

void RemoteTab::showPlace(const QString &id, bool byUser)
{
    mPlace = id;
    Place *place = find(id);
    if (place && mLink && !place->isAsked) {
        place->isAsked = true;
        mLink->send(MessageLink::OpenTab, id);
    }
    const bool hadFocus = hasKeyboard();
    mWork->setCurrentWidget(place && place->workspace ? static_cast<QWidget *>(place->workspace) : mWork->widget(0));
    showButton();
    pickTerminal();
    fillTabs();
    if (byUser && hadFocus) {
        setFocus();
    }
}

void RemoteTab::makeWorkspace(Place &place, const QVariantMap &state)
{
    const QString file = mFolder.filePath(u"%1.repowatch"_s.arg(++mFiles));
    {
        QSettings settings(file, QSettings::IniFormat);
        const QSettings own(mFile, QSettings::IniFormat);
        settings.setValue("splitter"_L1, own.value("splitter"_L1));
        settings.setValue("chatOpen"_L1, own.value("chatOpen"_L1, true)); // When there are any
        if (own.contains("chatWidth"_L1)) {
            settings.setValue("chatWidth"_L1, own.value("chatWidth"_L1));
        }
        for (auto it = state.cbegin(); it != state.cend(); ++it) {
            if (Workspace::isShared(it.key())) {
                settings.setValue(it.key(), it.value());
            }
        }
    }
    auto *workspace = new Workspace(file, nullptr, mSource);
    place.workspace = workspace;
    place.shared = new SharedTab(workspace, false);
    mWork->addWidget(workspace);
    connect(place.shared, &SharedTab::changed, this, [this, id = place.id](const QVariantMap &state) {
        if (Place *place = find(id); place && mLink && place->isThere) {
            mLink->sendLarge(MessageLink::State, place->peer.pack(id, state), id);
        }
    });
    connect(workspace, &Workspace::terminalWanted, this, [this, id = place.id](const QString &repo, const QString &agent, const QString &folder) {
        if (repo.isEmpty() && agent.isEmpty()) {
            toggleTerminals();
        } else {
            askForTerminal(MessageLink::OpenTerminal, id, repo, agent, folder);
        }
    });
    mButtons->layout()->addWidget(workspace->chats()->button());
    workspace->chats()->button()->hide(); // Until it is in front
    connect(workspace->chats(), &ChatPanel::sendWanted, this, [this, id = place.id](const QString &chat, MessageLink::Type type, const QByteArray &bytes) {
        if (Place *place = find(id); place && mLink && place->isThere) { // Or else it is sent when it is there again
            mLink->sendLarge(type, packMessage(id, chat, bytes));
        }
    });
    connect(workspace->agents(), &Agents::sendWanted, this, [this, id = place.id, agents = QPointer(workspace->agents())](quint32 number, const Agents::Waiting &to, const QString &text) {
        if (mLink) {
            mLink->sendLarge(MessageLink::ToAgent, packMessage(id, number, to.id, to.isInTerminal, text));
        } else if (agents) {
            agents->sent(number, Agents::NotTaken);
        }
    });
    auto refuse = [this]() { showState(tr("This file on %1 can not be opened from here yet").arg(mAddress), false); };
    connect(workspace, &Workspace::pageWanted, this, refuse);
    connect(workspace, &Workspace::openWanted, this, refuse);
}

void RemoteTab::takeState(const QByteArray &bytes)
{
    QString id;
    quint32 number = 0;
    quint32 taken = 0;
    QVariantMap state;
    Place *place = nullptr;
    if (!SharedPeer::read(bytes, id, number, taken, state) || !(place = find(id)) || !place->peer.isUpToDate(taken)) {
        return; // It does not have what was changed here since then. When that is there it answers.
    }
    const bool isFirst = !place->isThere;
    place->isThere = true;
    QVariantMap merged = state;
    if (place->workspace) {
        merged = place->peer.merge(number, state, place->workspace->shared());
        place->shared->take(merged);
        place->workspace->setEnabled(true);
    } else {
        place->peer.merge(number, state, {});
        makeWorkspace(*place, state);
    }
    if (merged != state) {
        mLink->sendLarge(MessageLink::State, place->peer.pack(id, merged), id);
    } else {
        mLink->send(MessageLink::StateTaken, id, number);
    }
    if (isFirst) {
        place->workspace->chats()->connected();
    }
    if (isFirst && id == mPlace) {
        const bool hadFocus = hasKeyboard();
        mWork->setCurrentWidget(place->workspace);
        showButton();
        if (hadFocus && !mIsInTerminals) {
            setFocus();
        }
    }
}

// ---- The terminals ----

void RemoteTab::removeTerminals()
{
    for (Terminal *terminal : std::as_const(mShown)) {
        terminal->disconnect(this);
        mStack->removeWidget(terminal);
        terminal->deleteLater();
    }
    mShown.clear();
    mMarked.clear();
    mTerminals.clear();
    mCurrent.clear();
}

QList<RemoteTerminal> RemoteTab::terminalsIn(const QString &tab) const
{
    QList<RemoteTerminal> list;
    std::copy_if(mTerminals.cbegin(), mTerminals.cend(), std::back_inserter(list), [&](const RemoteTerminal &one) { return one.tab == tab; });
    return list;
}

void RemoteTab::setTerminals(const QList<RemoteTerminal> &terminals)
{
    const bool hadFocus = hasKeyboard(), wasInTerminals = mIsInTerminals;
    int before = -1; // Where the current one was
    const QList<RemoteTerminal> old = terminalsIn(mPlace);
    for (int i = 0; i < old.size(); i++) {
        before = old[i].id == mCurrent.value(mPlace) ? i : before;
    }
    mTerminals = terminals;
    QSet<int> ids;
    for (const RemoteTerminal &terminal : terminals) {
        ids.insert(terminal.id);
    }
    mMarked.intersect(ids);
    mShown.removeIf([&](const auto &one) {
        if (ids.contains(one.key())) {
            return false;
        }
        mStack->removeWidget(one.value());
        one.value()->deleteLater();
        return true;
    });
    mCurrent.removeIf([&](const auto &one) { return !ids.contains(one.value()); });
    mIsInTerminals = wasInTerminals; // The one that was closed can have had the keyboard
    const bool isLast = mOpen && terminalsIn(mPlace).isEmpty() && !old.isEmpty();
    if (isLast) {
        showTerminals(false, false);
        mIsInTerminals = false;
    }
    pickTerminal(before);
    fillTabs();
    showHint();
    if (hadFocus && (isLast || !hasKeyboard())) {
        setFocus();
    }
}

void RemoteTab::pickTerminal(int at)
{
    const QList<RemoteTerminal> terminals = terminalsIn(mPlace);
    if (!mCurrent.contains(mPlace) && !terminals.isEmpty()) {
        const int wanted = at >= 0 ? at : std::exchange(mWantedNumber, 0);
        mCurrent[mPlace] = terminals[qBound(0, wanted, int(terminals.size()) - 1)].id;
        showCurrent();
    } else if (mOpen && mStack->currentWidget() != current()) {
        showCurrent();
    }
}

void RemoteTab::showTerminals(bool shown, bool byUser)
{
    const bool wasOpen = std::exchange(mOpen, shown), hadFocus = hasKeyboard();
    if (wasOpen && !shown) {
        mSizes = mParts->saveState();
    }
    mButton->setArrowType(shown ? Qt::DownArrow : Qt::UpArrow);
    setStyleProperty(mButton, "marked", false);
    mStack->setVisible(shown);
    mAdd->setVisible(shown);
    mBottom->setMaximumHeight(shown ? QWIDGETSIZE_MAX : mBottom->layout()->sizeHint().height());
    mParts->handle(1)->setEnabled(shown);
    if (shown && !wasOpen) {
        if (!mParts->restoreState(mSizes)) {
            const int part = mParts->height() * 2 / 5;
            mParts->setSizes({mParts->height() - part, part});
        }
        if (mCurrent.contains(mPlace)) {
            showCurrent(byUser);
        } else {
            askForTerminal(MessageLink::OpenTerminal, mPlace, QString());
        }
    } else if (!shown && wasOpen && hadFocus && mIsInTerminals && workspace()) {
        workspace()->setFocus();
    }
    fillTabs();
    showHint();
}

void RemoteTab::toggleTerminals()
{
    if (mOpen && current() && !mIsInTerminals) {
        current()->setFocus();
    } else {
        mIsInTerminals = true;
        showTerminals(!mOpen);
    }
}

void RemoteTab::showHint()
{
    QStringList running;
    QString text;
    const QList<RemoteTerminal> terminals = terminalsIn(mPlace);
    for (const RemoteTerminal &terminal : terminals) {
        if (!terminal.program.isEmpty()) {
            running.append(tr("%1 in %2").arg(terminal.program, terminal.name));
        }
        if (mOpen && terminal.id == mCurrent.value(mPlace) && !terminal.writtenBy.isEmpty()) {
            text = tr("%1 wrote this command. It runs when you press Enter.").arg(terminal.writtenBy);
        }
    }
    mSummary->setText(mOpen ? text : running.join(u", "_s));
    if (mLink) {
        showState(mPlaces.isEmpty() ? tr("No repositories are open there") : QString(), false);
    }
}

void RemoteTab::fillTabs()
{
    struct Entry {
        QString text, tip;
        QVariant data;
        bool isMarked, isCurrent;
    };
    auto fill = [](TabBar *bar, const QList<Entry> &entries) {
        const QSignalBlocker blocker(bar);
        while (bar->count() > entries.size()) {
            bar->removeTab(bar->count() - 1);
        }
        for (int i = 0; i < entries.size(); i++) {
            const QString text = QString(entries[i].text).replace(u'&', "&&"_L1);
            if (i >= bar->count()) {
                bar->addTab(text);
            } else if (bar->tabText(i) != text) {
                bar->setTabText(i, text);
            }
            bar->setTabData(i, entries[i].data);
            bar->setTabToolTip(i, plainTip(entries[i].tip));
            bar->setTabTextColor(i, entries[i].isMarked ? colors().accentText : QColor());
            if (entries[i].isCurrent) {
                bar->setCurrentIndex(i);
            }
        }
    };
    QList<Entry> places, terminals;
    for (const Place &place : std::as_const(mPlaces)) {
        const QList<RemoteTerminal> in = terminalsIn(place.id);
        const bool isMarked = std::any_of(in.cbegin(), in.cend(), [this](const RemoteTerminal &one) { return mMarked.contains(one.id); });
        places.append({place.title, place.place, place.id, isMarked, place.id == mPlace});
    }
    const QList<RemoteTerminal> list = terminalsIn(mPlace);
    for (const RemoteTerminal &terminal : list) {
        terminals.append({terminal.name, QString(), terminal.id, mMarked.contains(terminal.id), terminal.id == mCurrent.value(mPlace)});
    }
    fill(mPlaceTabs, places);
    fill(mTabs, terminals);
    mTabs->setVisible(mOpen && !terminals.isEmpty());
}

void RemoteTab::select(int id, bool byUser)
{
    const auto found = std::find_if(mTerminals.cbegin(), mTerminals.cend(), [&](const RemoteTerminal &one) { return one.id == id; });
    if (found == mTerminals.cend() || (id == mCurrent.value(mPlace) && mOpen)) {
        return;
    }
    mCurrent[found->tab] = id;
    if (found->tab != mPlace) {
        showPlace(found->tab, byUser);
    }
    mMarked.remove(id);
    // It comes a moment after the user asked for it, who can be writing somewhere else by then
    mIsInTerminals = byUser || mIsInTerminals || QApplication::focusWidget() == mAskedFrom;
    if (mOpen) {
        showCurrent(byUser);
        fillTabs();
        showHint();
    } else {
        showTerminals(true, byUser);
    }
}

void RemoteTab::showCurrent(bool byUser)
{
    const int id = mCurrent.value(mPlace);
    if (!mOpen) {
        return; // Its shell starts when it is seen
    } else if (id == 0) {
        mStack->setCurrentIndex(-1);
        return;
    }
    const bool hadFocus = hasKeyboard() && (byUser || mIsInTerminals);
    Terminal *terminal = mShown.contains(id) ? mShown[id] : makeTerminal(id);
    mStack->setCurrentWidget(terminal);
    mMarked.remove(id);
    if (byUser && hadFocus) {
        terminal->setFocus();
    } else if (mIsInTerminals || byUser) {
        giveKeyboard(terminal, hadFocus);
    }
}

Terminal *RemoteTab::current() const
{
    return mOpen ? mShown.value(mCurrent.value(mPlace)) : nullptr;
}

Terminal *RemoteTab::makeTerminal(int id)
{
    auto *terminal = new Terminal;
    terminal->setIsCopy();
    terminal->setIsInShell([this, id]() {
        return std::any_of(mTerminals.cbegin(), mTerminals.cend(), [&](const RemoteTerminal &one) { return one.id == id && one.program.isEmpty(); });
    });
    mStack->addWidget(terminal);
    mShown.insert(id, terminal);
    auto send = [this, id, terminal](bool isUse, const QByteArray &bytes) {
        if (mLink) {
            mLink->send(MessageLink::Typed, qint32(id), terminal->fittingCells(), isUse, bytes);
        }
    };
    connect(terminal, &Terminal::used, this, [send]() { send(true, QByteArray()); }); // This window decides the size then
    connect(terminal, &Terminal::typed, this, [send](const QByteArray &bytes) { send(false, bytes); });
    connect(terminal, &Terminal::fittingChanged, this, [this, id](QSize cells) {
        if (mLink) {
            mLink->send(MessageLink::Room, qint32(id), cells);
        }
    });
    connect(terminal, &Terminal::resetWanted, this, [this, id]() {
        if (mLink) {
            mLink->send(MessageLink::Reset, qint32(id));
        }
    });
    connect(terminal, &Terminal::nextWanted, this, &RemoteTab::step);
    connect(terminal, &Terminal::linkClicked, this, [this, id](const QString &link) {
        if (link.startsWith("http://"_L1) || link.startsWith("https://"_L1)) {
            QDesktopServices::openUrl(QUrl(link));
        } else if (mLink) {
            mLink->send(MessageLink::Link, qint32(id), link);
        }
    });
    connect(terminal, &Terminal::bell, this, [this, id]() {
        if (!current() || mShown.value(id) != current()) {
            mMarked.insert(id);
            fillTabs();
        }
        if (!mOpen) {
            setStyleProperty(mButton, "marked", true);
        }
        emit attention(false);
    });
    if (mLink) {
        mLink->send(MessageLink::Watch, qint32(id), terminal->fittingCells());
    }
    return terminal;
}

void RemoteTab::step(int by)
{
    if (mTabs->count() > 0) {
        mTabs->setCurrentIndex((mTabs->currentIndex() + by + mTabs->count()) % mTabs->count());
    }
}

void RemoteTab::add()
{
    askForTerminal(mCurrent.contains(mPlace) ? MessageLink::Add : MessageLink::OpenTerminal, mPlace, QString());
}

void RemoteTab::closeTerminal(int index)
{
    const int id = index < 0 ? 0 : mTabs->tabData(index).toInt();
    const auto terminal = std::find_if(mTerminals.cbegin(), mTerminals.cend(), [&](const RemoteTerminal &one) { return one.id == id; });
    const QString program = terminal == mTerminals.cend() ? QString() : terminal->program;
    if (id && (program.isEmpty() || confirm(this, tr("Close the Terminal"), tr("%1 is still running in it. End it?").arg(program))) && mLink) {
        mLink->send(MessageLink::Close, qint32(id), program);
    }
}

void RemoteTab::showButton()
{
    for (const Place &place : std::as_const(mPlaces)) {
        if (place.workspace) {
            place.workspace->chats()->button()->setVisible(place.id == mPlace);
        }
    }
}

void RemoteTab::askForTerminal(MessageLink::Type type, const QString &tab, const QString &repo, const QString &agent, const QString &folder)
{
    mAskedFrom = QApplication::focusWidget();
    if (mLink && type == MessageLink::Add) {
        mLink->send(type, qint32(mCurrent[tab]));
    } else if (mLink && !tab.isEmpty()) {
        mLink->send(type, tab, repo, agent, folder);
    }
}
