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

#include "location.h"
#include "remotetab.h"
#include "chatpage.h"
#include "chatpanel.h"
#include "config.h"
#include "dialogs.h"
#include "askdialog.h"
#include "browsedialog.h"
#include "computers.h"
#include "mainmenu.h"
#include "menus.h"
#include "repomodel.h"
#include "lowerpanel.h"
#include "pagetab.h"
#include "remotechat.h"
#include "remotesource.h"
#include "shell.h"
#include "symbols.h"
#include "tabbar.h"
#include "terminal.h"
#include "terminalhelp.h"
#include "theme.h"
#include "workspace.h"
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDialog>
#include <QLabel>
#include <QMenu>
#include <QTimer>
#include <QMessageBox>
#include <QLocale>
#include <QFileInfo>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QSysInfo>
#include <QToolButton>
#include <QUrl>
#include <QUuid>
#include <array>

using namespace Qt::StringLiterals;

namespace {

constexpr int aliveMs = 5000;
constexpr int panelMs = 1500; // While the numbers are looked at
constexpr int noticeMs = 8000;
constexpr int firstRetryMs = 1000, longestRetryMs = 15000;
constexpr qsizetype largestMessage = 256 << 20; // The other program can have much history
constexpr qsizetype longestStart = 1 << 20;

} // namespace

QString RemoteTab::newState(const QString &address)
{
    const QString file = u"%1/tabs/computer-%2.vesc_desk"_s.arg(configFolder(), QUuid::createUuid().toString(QUuid::Id128).left(12));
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
        tabs->setMovable(true);
        return tabs;
    };
    mPlaceTabs = makeTabs();
    mPlaceTabs->setObjectName(u"places"_s); // As those of the window
    mPlaceTabs->setTabsClosable(true);
    mPlaceTabs->setElideMode(Qt::ElideRight);
    mPlaceTabs->setContextMenuPolicy(Qt::CustomContextMenu);
    mAddPlace = new QToolButton;
    mAddPlace->setText(u"+"_s);
    mAddPlace->setObjectName(u"addTab"_s);
    mAddPlace->setFocusPolicy(Qt::TabFocus);
    mAddPlace->setToolTip(tr("New tab with something on the other computer"));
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
    mUpdate = new QPushButton;
    mUpdate->hide();
    auto *top = new QHBoxLayout;
    top->setContentsMargins(4, 0, 4, 0);
    top->setSpacing(4);
    top->addWidget(mPlaceTabs);
    top->addWidget(mAddPlace);
    top->addWidget(mState, 1);
    top->addWidget(mUpdate);
    top->addWidget(mConnect);

    mLower = new LowerPanel;
    mStack = mLower->stack();
    mTabs = makeTabs();
    mTabs->setTabsClosable(true);
    mAdd = new QToolButton;
    mAdd->setText(u"+"_s);
    mAdd->setToolTip(tr("Another terminal in the folder of this one (Ctrl+Shift+T)"));
    mHelp = TerminalHelp::makeButton();
    mWindowsHelp = new QToolButton;
    mWindowsHelp->setIcon(symbolIcon(u"window"_s));
    mWindowsHelp->setAccessibleName(tr("Windows of Programs"));
    mWindowsHelp->hide();
    mSummary = new QLabel;
    mSummary->setObjectName(u"hint"_s);
    mSummary->setTextFormat(Qt::PlainText);
    mSummary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mLower->bar()->addWidget(mTabs);
    mLower->bar()->addWidget(mAdd);
    mLower->bar()->addWidget(mHelp);
    mLower->bar()->addWidget(mWindowsHelp);
    mLower->bar()->addWidget(mSummary, 1);
    mLower->bar()->addStretch();
    mOnePerRepo = new QToolButton;
    mOnePerRepo->setText(tr("One per Repository"));
    mOnePerRepo->setToolTip(tr("Each repository has one terminal then, where programs open their windows here. The others are closed. Chats stay as they are."));
    mLower->bar()->addWidget(LowerPanel::keepWidth(mOnePerRepo));

    mWork = new QStackedWidget;
    mWork->addWidget(new QWidget); // While there is nothing yet
    mParts = mLower->placeBelow(mWork);
    mAll = new QStackedWidget;
    mAll->addWidget(mParts);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top);
    layout->addWidget(mAll, 1);

    mSource = RemoteSource::make();
    connect(mSource.get(), &RemoteSource::programsChanged, this, [this]() {
        for (RepoTree *tree : findChildren<RepoTree *>()) {
            tree->viewport()->update();
        }
    });
    connect(mLower->button(), &QToolButton::clicked, this, [this]() { showTerminals(!mLower->isOpen()); });
    connect(mLower, &LowerPanel::draggedAway, this, [this]() { showTerminals(false); });
    connect(qApp, &QApplication::focusChanged, this, [this](const QWidget *, const QWidget *now) {
        if (now && mParts->isAncestorOf(now)) {
            mIsInTerminals = mLower->isAncestorOf(now) && !(workspace() && workspace()->chats()->isAncestorOf(now));
        }
    });
    connect(mUpdate, &QPushButton::clicked, this, &RemoteTab::updateProgram);
    connect(mConnect, &QPushButton::clicked, this, [this]() { connectNow(true); });
    connect(mAdd, &QToolButton::clicked, this, &RemoteTab::add);
    connect(mOnePerRepo, &QToolButton::clicked, this, [this]() {
        if (mLink) {
            mLink->send(MessageLink::OnePerRepo, mPlace, QString()); // It asks when something runs in them
        }
    });
    connect(mWindowsHelp, &QToolButton::clicked, this, &RemoteTab::showWindowsHelp);
    connect(mTabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0) {
            select(mTabs->tabData(index).toInt());
        }
    });
    connect(mTabs, &QTabBar::tabCloseRequested, this, &RemoteTab::closeTerminal);
    connect(mTabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        QList<RemoteTerminal> moved = terminalsIn(mPlace);
        mMovedTerminal = moved[from].id;
        moved.move(from, to);
        setOrder(moved);
    });
    connect(mTabs, &TabBar::dropped, this, &RemoteTab::moveTerminals);
    connect(mPlaceTabs, &QTabBar::currentChanged, this, [this](int index) { showPlace(mPlaceTabs->tabData(index).toString(), true); });
    connect(mPlaceTabs, &QTabBar::tabCloseRequested, this, [this](int index) { closePlace(mPlaceTabs->tabData(index).toString()); });
    connect(mPlaceTabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        mPlaces.move(from, to);
        mMoved = mPlaces[to].id;
    });
    connect(mPlaceTabs, &TabBar::dropped, this, &RemoteTab::movePlaces);
    connect(mPlaceTabs, &QTabBar::customContextMenuRequested, this, &RemoteTab::showPlaceMenu);
    connect(mPlaceTabs, &TabBar::renamed, this, [this](int, const QString &name) {
        if (mLink) {
            mLink->send(MessageLink::RenameTab, mRenamed, name); // It can be at another place by now
        }
    });
    connect(mAddPlace, &QToolButton::clicked, this, &RemoteTab::showAddMenu);
    mNoticeTimer.setSingleShot(true);
    mNoticeTimer.setInterval(noticeMs);
    connect(&mNoticeTimer, &QTimer::timeout, this, [this]() { notice(QString()); });
    connect(new QShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_T, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated,
            this, &RemoteTab::add);
    connect(new QShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_W, mStack, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated,
            this, [this]() { closeTerminal(mTabs->currentIndex()); });
    mProgramCommands.startGroup(tr("Programs from %1").arg(mAddress));
    QAction *smaller = mProgramCommands.make(tr("Smaller"), QKeySequence(), [this]() { stepProgramTextSize(-1); });
    mProgramText = mProgramCommands.make(tr("As on This Computer"), QKeySequence(), [this]() { setProgramTextSize(0); });
    QAction *larger = mProgramCommands.make(tr("Larger"), QKeySequence(), [this]() { stepProgramTextSize(1); });
    mProgramCommands.addRow(u"window"_s, tr("Text Size in Programs"),
                            tr("Of programs that run on the other computer and have their windows here. "
                               "Start them again to see it in all of them."), QString(), smaller, mProgramText, larger);
    mProgramText->setIconText(tr("%1 %").arg(programTextSize() > 0 ? programTextSize() : WindowClient::usualTextSize()));
    mProgramTextTimer.setSingleShot(true);
    mProgramTextTimer.setInterval(600);
    connect(&mProgramTextTimer, &QTimer::timeout, this, [this]() {
        if (mWindows) {
            mWindows->setTextSize(programTextSize());
        }
    });
    mRetryTimer.setSingleShot(true);
    connect(&mRetryTimer, &QTimer::timeout, this, [this]() { connectNow(false); });
    mAliveTimer.setInterval(aliveMs);
    mLoadTime.start();
    connect(&mAliveTimer, &QTimer::timeout, this, &RemoteTab::askAlive);

    const QSettings state(mFile, QSettings::IniFormat);
    mPlace = state.value("place"_L1).toString();
    mBrowsed = state.value("browsed"_L1).toString();
    mWantedNumber = state.value("terminal"_L1).toInt();
    mLower->loadSizes(state);
    showTerminals(state.value("terminals"_L1).toBool());
    fillTabs();
    mRetryTimer.start(0);
}

RemoteTab::~RemoteTab()
{
    mSource->setLink(nullptr);
    mSource->close();
    const bool isWritten = std::any_of(mPlaces.cbegin(), mPlaces.cend(), [](const Place &place) { return place.page && place.page->isChanged(); });
    if (mLink && isWritten) { // The last words are still on their way
        constexpr int longestMs = 1000;
        mSsh->process()->closeWriteChannel();
        mSsh->process()->waitForFinished(longestMs);
    }
    removeLink();
    removeSsh(); // Nothing comes from it while the terminals are removed
    for (const Place &place : std::as_const(mPlaces)) {
        if (place.workspace) {
            place.workspace->chats()->setLower(nullptr);
        }
        delete place.tab();
    }
}

bool RemoteTab::mayClose()
{
    QStringList names;
    for (const Place &place : std::as_const(mPlaces)) {
        const QString text = u"page/text"_s;
        if (place.page && !place.isThere && place.page->isChanged() && place.page->shared().value(text) != place.peer.agreed().value(text)) {
            names.append(place.title);
        }
    }
    return names.isEmpty() || confirm(this, tr("Close"), tr("There is no connection to %1, and what you wrote last in %2 is not there yet. It is lost "
                                                             "when you close this. Close it?").arg(mAddress, names.join(", "_L1)));
}

void RemoteTab::saveAll()
{
    for (const Place &place : std::as_const(mPlaces)) {
        if (place.shared) {
            place.shared->tellNow();
        }
    }
    QSettings state(mFile, QSettings::IniFormat);
    state.setValue("place"_L1, mPlace);
    state.setValue("browsed"_L1, mBrowsed);
    const QList<RemoteTerminal> terminals = terminalsIn(mPlace);
    for (int i = 0; i < terminals.size(); i++) {
        mWantedNumber = terminals[i].id == mCurrent.value(mPlace) ? i : mWantedNumber;
    }
    state.setValue("terminal"_L1, mWantedNumber);
    state.setValue("terminals"_L1, mLower->isOpen());
    mLower->saveSizes(state);
    if (Workspace *tab = workspace()) {
        tab->saveAll();
        const QSettings own(tab->file(), QSettings::IniFormat);
        for (const QString &key : {u"splitter"_s, u"chatWidth"_s, u"chatAtRight"_s, u"chatOpen"_s}) {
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
        if (place.tab()) {
            place.tab()->zoomChanged();
        }
    }
}

const Commands &RemoteTab::commands() const
{
    return front() ? front()->commands() : mCommands;
}

QList<Commands::Entry> RemoteTab::menu() const
{
    return Tab::menu() + (mWindows && mWindows->isReady() ? mProgramCommands.entries() : QList<Commands::Entry>());
}

void RemoteTab::colorsChanged()
{
    for (Terminal *terminal : std::as_const(mShown)) {
        terminal->colorsChanged();
    }
    for (const Place &place : std::as_const(mPlaces)) {
        if (place.tab()) {
            place.tab()->colorsChanged();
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
    } else if ((!mIsInTerminals || page()) && front() && front()->isEnabled()) {
        front()->setFocus();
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

QString RemoteTab::place() const
{
    return tr("VESC Desk on %1").arg(mAddress);
}

QString RemoteTab::iconHelp() const
{
    return tr("How busy %1 is: the processor and the memory. Click for more.").arg(mAddress);
}

void RemoteTab::iconClicked(const QWidget *button)
{
    constexpr int againMs = 500, longestMs = 4000;
    mLoadPanel = new LoadPanel(mAddress, window());
    mLoadPanel->setLoad(mLoad, mLoads);
    mLoadPanel->popup(button->mapToGlobal(QPoint(0, button->height() + 4)));
    askAlive();
    QTimer::singleShot(againMs, mLoadPanel, [this]() { askAlive(); }); // The first time there is nothing to compare with
    QTimer::singleShot(longestMs, mLoadPanel, [panel = mLoadPanel.data()]() { panel->showNoDetails(); });
}

// The other computer answers with how busy it is
void RemoteTab::askAlive()
{
    if (mLink) {
        mLink->send(MessageLink::Alive);
        if (mLoadPanel) {
            mLink->send(MessageLink::AskDetails);
        }
        mAliveTimer.start(mLoadPanel ? panelMs : aliveMs);
    }
}

void RemoteTab::showState(const QString &text, bool canConnect)
{
    mState->setText(text);
    mState->setToolTip(plainTip(text));
    mConnect->setVisible(canConnect);
    mAdd->setVisible(mLower->isOpen());
    mHelp->setVisible(mLower->isOpen());
    mAdd->setEnabled(mLink);
    mAddPlace->setEnabled(mLink);
}

void RemoteTab::notice(const QString &text)
{
    mNotice = text;
    if (text.isEmpty()) {
        mNoticeTimer.stop();
    } else {
        mNoticeTimer.start();
    }
    showHint();
}

void RemoteTab::connectNow(bool canAsk)
{
    if (mLink) {
        ended();
    }
    mRetryTimer.stop();
    removeSsh();
    Terminal *questions = mQuestions;
    mQuestions = nullptr;
    delete questions;
    mSaid.clear();
    mStart.clear();
    mError.clear();
    mCanAsk = canAsk;
    if (canAsk) { // The user is here
        mBrought.clear();
    }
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
    if (!mSsh->start(QDir::homePath(), mQuestions->cells(), sshCommand(mAddress, {canAsk ? u"BatchMode=no"_s : u"BatchMode=yes"_s}), true)) {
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
    if (mLink || (mCopy == Get && mCopying)) {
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
        process->write(QJsonDocument(request()).toJson(QJsonDocument::Compact) + '\n');
    }
    if (!process->canReadLine()) {
        return;
    }
    const QJsonObject answer = QJsonDocument::fromJson(process->readLine()).object();
    if (mCopy != NoCopy) {
        copyProgram(answer);
        return;
    }
    mOther = Program::from(answer["program"_L1].toObject());
    offerUpdate();
    if (!answer["ok"_L1].toBool()) {
        mError = mIsReplaced ? tr("VESC Desk is updated here. Restart it to connect to %1.").arg(mAddress) : answer["text"_L1].toString();
        process->closeWriteChannel(); // It ends then
        return;
    }
    mTries = 0;
    Computers::setHasKey(mAddress, mSaid.isEmpty()); // It asked nothing
    mLink = new MessageLink(process, largestMessage, this);
    connect(mLink, &MessageLink::received, this, &RemoteTab::handle);
    connect(mLink, &MessageLink::broken, process, &QProcess::kill);
    if (!mXpra) {
        mXpra = new Xpra(this);
    }
    mWindows = new WindowClient(mLink, mAddress.section(u'@', -1), mXpra, programTextSize(), this);
    connect(mWindows, &WindowClient::changed, this, &RemoteTab::updateWindows);
    updateWindows();
    const QString run = answer["run"_L1].toString();
    if (run != mRun) {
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
    for (Place &place : mPlaces) {
        if (place.tab()) {
            openPlace(place); // There can be something that was written in it
        }
    }
    if (hadFocus) {
        setFocus();
    }
    mLink->read();
}

QJsonObject RemoteTab::request() const
{
    QJsonObject request{{u"command"_s, u"link"_s}, {u"version"_s, linkVersion}, {u"name"_s, QSysInfo::machineHostName()}, {u"id"_s, mId},
                        {u"program"_s, program.now().toJson()}};
    if (mCopy == Get) {
        request.insert("getProgram"_L1, true);
    } else if (mCopy == Put) {
        request.insert("putProgram"_L1, QJsonObject{{u"size"_s, QFileInfo(program.file).size()}, {u"hash"_s, QString::fromLatin1(FileSender::hashOf(program.file).toHex())}});
    }
    return request;
}

// ---- The program ----

void RemoteTab::offerUpdate()
{
    const bool canGet = mOther.canReplace(program), canPut = program.now().canReplace(mOther);
    mUpdate->setText(canGet ? tr("Update Here") : tr("Update There"));
    mUpdate->setToolTip(plainTip(canGet ? tr("VESC Desk on %1 is newer than this one. Copy it from there.").arg(mAddress)
                                        : tr("VESC Desk on %1 is older than this one. Copy this one there.").arg(mAddress)));
    mUpdate->setVisible(canGet || canPut);
}

void RemoteTab::updateProgram()
{
    const bool isGet = mOther.canReplace(program);
    const Program here = program.now();
    if (!isGet && !here.canReplace(mOther)) {
        return;
    }
    const QString size = QLocale().formattedDataSize(isGet ? mOther.size : here.size, 0);
    const QString question = isGet ? tr("%1 has VESC Desk %2, and here is %3. Copy it from there (%4) and replace this file?\n\n%5\n\n"
                                        "It is used after a restart, which you can do when it suits you.")
                                     .arg(mAddress, mOther.version, here.version, size, here.file)
                                   : tr("%1 has VESC Desk %2, and here is %3. Copy this one there (%4) and replace it?\n\nVESC Desk there is started "
                                        "again after that. What runs in its terminals goes on.").arg(mAddress, mOther.version, here.version, size);
    const Copy wanted = isGet ? Get : Put;
    if (confirm(this, tr("Update VESC Desk"), question) && mCopy == NoCopy) {
        mCopy = wanted;
        connectNow(true);
        showState(tr("Connecting to %1…").arg(mAddress), false);
        mUpdate->hide();
    }
}

void RemoteTab::copyProgram(const QJsonObject &answer)
{
    const bool isGood = answer["ok"_L1].toBool();
    if (!isGood || mCopying) { // The last answer
        copyEnded(isGood ? QString() : answer["text"_L1].toString(tr("VESC Desk there does not know how to do that.")), answer["restarts"_L1].toBool(), answer["later"_L1].toBool());
        return;
    }
    QProcess *process = mSsh->process();
    const auto show = [this](int percent) { showState(tr("Copying VESC Desk… %1 %").arg(percent), false); };
    if (mCopy == Get) {
        Program newer = mOther;
        newer.size = answer["size"_L1].toInteger();
        auto *receiver = new ProgramReceiver(process, program, newer, QByteArray::fromHex(answer["hash"_L1].toString().toLatin1()));
        connect(receiver, &ProgramReceiver::progress, this, show);
        connect(receiver, &ProgramReceiver::ended, this, [this](const QString &error) { copyEnded(error); }, Qt::QueuedConnection);
        mCopying = receiver;
    } else {
        auto *sender = new FileSender(process, program.file);
        connect(sender, &FileSender::progress, this, show);
        mCopying = sender;
    }
}

void RemoteTab::copyEnded(const QString &error, bool restarts, bool later)
{
    const Copy copy = mCopy;
    mCopy = NoCopy;
    if (copy == NoCopy) {
        return;
    }
    if (error.isEmpty() && copy == Get) {
        mIsReplaced = true;
        emit programReplaced();
    }
    QTimer::singleShot(0, this, [this, copy, error, restarts, later]() { // It can come from the connection, which is ended now
        connectNow(false);
        if (!error.isEmpty()) {
            showMessage(this, QMessageBox::Warning, tr("Update VESC Desk"), tr("VESC Desk is not updated. %1").arg(error));
        } else if (copy == Put && !restarts) {
            showMessage(this, QMessageBox::Information, tr("Update VESC Desk"),
                        (later ? tr("VESC Desk on %1 is updated. A chat is working there or something is asked, so it starts again when that is done.")
                               : tr("VESC Desk on %1 is updated. It is used after a restart there, which was not done now as a chat is working or something is asked.")).arg(mAddress));
        }
    });
}

// These can still send signals while they are deleted, and what gets them looks at the pointers. So those are empty first.
void RemoteTab::removeLink()
{
    WindowClient *windows = mWindows;
    mWindows = nullptr;
    delete windows;
    MessageLink *link = mLink;
    mLink = nullptr;
    delete link;
}

void RemoteTab::removeSsh()
{
    auto *ssh = mSsh;
    mSsh = nullptr;
    delete ssh;
}

void RemoteTab::ended()
{
    const bool wasConnected = mLink, wasInTerminals = mIsInTerminals;
    mSource->setLink(nullptr);
    removeLink();
    updateWindows();
    mAliveTimer.stop();
    mLoad = {};
    mLoads.clear();
    if (mLoadPanel) {
        mLoadPanel->close();
    }
    emit titleChanged();
    mAskAbout.clear();
    mFolderToAdd.clear();
    mFolderTab.clear();
    mMoved.clear();
    mMovedTerminal = 0;
    const bool hadFocus = hasKeyboard();
    for (Place &place : mPlaces) {
        place.isThere = false;
        if (place.workspace) {
            place.workspace->setEnabled(false);
            place.workspace->chats()->setEnabled(false); // They can be below
            place.workspace->agents()->disconnected();
        } else if (place.page) {
            place.page->setEnabled(false);
        }
    }
    for (QDialog *dialog : findChildren<QDialog *>()) {
        dialog->setEnabled(true); // They would be gray too, and could not be answered
    }
    for (Terminal *terminal : std::as_const(mShown)) {
        terminal->setEnabled(false); // It is gray, and nothing that is typed gets lost on the way
    }
    mIsInTerminals = wasInTerminals;
    if (hadFocus) {
        setFocus();
    }
    if (mCopying) {
        copyEnded(tr("The connection was lost."));
        return;
    }
    // It would only fail again, and ask or be locked out in the end
    const bool needsUser = !wasConnected && (mSaid.contains("Permission denied") || mSaid.contains("Host key verification failed")
                                             || mSaid.contains("Too many authentication failures"));
    if (!wasConnected && !needsUser && mError.isEmpty() && mSsh && mSsh->process() && mSsh->process()->exitCode() == 127) {
        mError = tr("VESC Desk on %1 does not let other computers in. Turn that on at its Home tab.").arg(mAddress);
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
    if (mWindows->handle(type, bytes)) {
        return;
    } else if (type == MessageLink::Load) {
        if (readMessage(bytes, mLoad.processor, mLoad.memory, mLoad.allMemory)) {
            const qint64 now = mLoadTime.elapsed();
            mLoads.append({now, mLoad.processor, mLoad.allMemory > 0 ? int(100 * mLoad.memory / mLoad.allMemory) : 0});
            mLoads.removeIf([now](const LoadSample &sample) { return now - sample.time > loadHistoryMs; });
            if (mLoadPanel) {
                mLoadPanel->setLoad(mLoad, mLoads);
            }
            emit titleChanged();
        }
    } else if (type == MessageLink::Details) {
        LoadDetails details;
        if (mLoadPanel && readMessage(bytes, details)) {
            mLoadPanel->setDetails(details);
        }
    } else if (type == MessageLink::Program) {
        mSource->programTold(bytes);
    } else if (type == MessageLink::Terminals) {
        QList<RemoteTerminal> terminals;
        if (readMessage(bytes, terminals)) {
            setTerminals(terminals);
        }
    } else if (type == MessageLink::Tabs) {
        QList<RemotePlace> places;
        QString front;
        if (readMessage(bytes, places, front, mBefore)) {
            setPlaces(places, front);
        }
    } else if (type == MessageLink::State) {
        takeState(bytes);
    } else if (type == MessageLink::StateTaken) {
        quint32 number = 0;
        QString tab;
        if (readMessage(bytes, tab, number) && find(tab)) {
            find(tab)->peer.wasTaken(number);
        }
    } else if (type == MessageLink::Repository) {
        QString tab;
        RemoteState state;
        if (readMessage(bytes, tab, part) && readMessage(qUncompress(part), state) && workspaceIn(tab)) {
            const QList<Repo *> repos = workspaceIn(tab)->model()->repos();
            for (Repo *repo : repos) {
                if (repo->path() == state.path) {
                    repo->setAbout(state.about);
                    repo->take(state.compare, state.state);
                }
            }
        }
    } else if (type == MessageLink::ChatHead || type == MessageLink::ChatEntries || type == MessageLink::ChatQuestions || type == MessageLink::ChatTaken) {
        QString tab, chat;
        if (readMessage(bytes, tab, chat, part) && workspaceIn(tab)) {
            const ChatPanel::Chat *found = workspaceIn(tab)->chats()->find(chat);
            auto *copy = found ? qobject_cast<RemoteChat *>(found->page->chat()) : nullptr;
            if (copy) {
                copy->take(type, part);
            }
        }
    } else if (type == MessageLink::AgentsNow) {
        QString tab;
        Agents::State state;
        if (readMessage(bytes, tab, state) && workspaceIn(tab)) {
            workspaceIn(tab)->takeAgents(state);
        }
    } else if (type == MessageLink::AgentTold) {
        QString tab;
        quint32 number = 0;
        bool isTaken = false;
        if (readMessage(bytes, tab, number, isTaken) && workspaceIn(tab)) {
            workspaceIn(tab)->agents()->sent(number, isTaken ? Agents::Taken : Agents::NotTaken);
        }
    } else if (type == MessageLink::Opened) {
        QString tab, error;
        if (readMessage(bytes, tab, error)) {
            notice(error);
            if (find(tab)) {
                mFolderTab = tab;
                showPlace(tab, true);
                addFolder();
            } else {
                mFolderToAdd.clear();
            }
        }
    } else if (type == MessageLink::NotOnePerRepo) {
        if (readMessage(bytes, mNotOnePerRepo)) {
            fillTabs();
        }
    } else if (type == MessageLink::OnePerRepoAsked) {
        QString tab, running;
        if (readMessage(bytes, tab, running)) { // Later, as with the next one
            QMetaObject::invokeMethod(this, [this, tab, running]() {
                const QPointer<RemoteTab> self(this);
                if (confirm(this, mOnePerRepo->text(), tr("This ends what runs in terminals that are closed or get a new shell: %1. Go on?").arg(running)) && self && mLink) {
                    mLink->send(MessageLink::OnePerRepo, tab, running);
                }
            }, Qt::QueuedConnection);
        }
    } else if (type == MessageLink::CloseAsked) {
        QString tab, question;
        if (readMessage(bytes, tab, question)) { // Not from here, as nothing else would come until the user answers
            QMetaObject::invokeMethod(this, [this, tab, question]() {
                const QPointer<RemoteTab> self(this);
                if (confirm(this, tr("Close"), question) && self && mLink) {
                    mLink->send(MessageLink::CloseTab, tab, question);
                }
            }, Qt::QueuedConnection);
        }
    } else if (type == MessageLink::AskNow) {
        if (readMessage(bytes, mAskAbout, mAskIn)) {
            askAbout();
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
        QSize cells;
        if (readMessage(bytes, id, cells) && mShown.contains(id)) {
            mShown[id]->setFixedCells(cells);
        }
    } else if ((type == MessageLink::Output || type == MessageLink::Screen) && readMessage(bytes, id, part) && mShown.contains(id)) {
        mLink->send(MessageLink::Taken, id, qint64(part.size()));
        if (type == MessageLink::Output) {
            mShown[id]->receive(part);
        } else if (!mShown[id]->restore(qUncompress(part))) {
            mShown[id]->receive(tr("This terminal can not be shown here. The two computers can have different versions of VESC Desk.").toUtf8());
        }
    }
}

// ---- The tabs ----

Workspace *RemoteTab::workspaceIn(const QString &id)
{
    const Place *place = find(id);
    return place ? place->workspace : nullptr;
}

RemoteTab::Place *RemoteTab::find(const QString &id)
{
    const auto found = std::find_if(mPlaces.begin(), mPlaces.end(), [&](const Place &place) { return place.id == id; });
    return found == mPlaces.end() ? nullptr : &*found;
}

Tab *RemoteTab::Place::tab() const
{
    return workspace ? static_cast<Tab *>(workspace) : page;
}

Tab *RemoteTab::front() const
{
    const auto found = std::find_if(mPlaces.cbegin(), mPlaces.cend(), [this](const Place &place) { return place.id == mPlace; });
    return found == mPlaces.cend() ? nullptr : found->tab();
}

Workspace *RemoteTab::workspace() const
{
    return qobject_cast<Workspace *>(front());
}

PageTab *RemoteTab::page() const
{
    return qobject_cast<PageTab *>(front());
}

void RemoteTab::setPlaces(const QList<RemotePlace> &places, const QString &front)
{
    QHash<QString, qsizetype> order;
    for (const Place &place : std::as_const(mPlaces)) {
        order.insert(place.id, order.size());
    }
    QList<Place> before = mPlaces;
    mPlaces = {};
    const auto last = std::find_if(before.cbegin(), before.cend(), [this](const Place &place) { return place.id == mPlace; });
    const qsizetype lastIndex = last == before.cend() ? -1 : last - before.cbegin();
    for (const RemotePlace &place : places) {
        const auto same = std::find_if(before.begin(), before.end(), [&](const Place &one) { return one.id == place.id; });
        mPlaces.append(same == before.end() ? Place{place.id, {}, {}} : before.takeAt(same - before.begin()));
        mPlaces.last().title = place.title;
        mPlaces.last().place = place.place;
        mPlaces.last().isPage = place.isPage;
        mPlaces.last().usualTitle = place.usualTitle;
    }
    if (!mMoved.isEmpty()) { // The other one does not know it yet
        std::stable_sort(mPlaces.begin(), mPlaces.end(), [&](const Place &a, const Place &b) { return order.value(a.id, order.size()) < order.value(b.id, order.size()); });
    }
    const bool hadFocus = hasKeyboard();
    for (const Place &closed : std::as_const(before)) {
        mCurrent.remove(closed.id);
        if (closed.workspace) {
            closed.workspace->hide();
            closed.workspace->chats()->setLower(nullptr);
            closed.workspace->chats()->button()->deleteLater(); // It is not in there
            closed.workspace->deleteLater(); // It can have a menu or a question open
        } else if (closed.page) {
            closed.page->hide();
            closed.page->deleteLater();
        }
    }
    if (!find(mPlace)) {
        mWantedNumber = 0;
    }
    const bool isClosed = lastIndex >= 0 && !find(mPlace) && !mPlaces.isEmpty(); // Then the next one is shown, as in the window there
    showPlace(find(mPlace) ? mPlace : isClosed ? mPlaces[qMin(lastIndex, mPlaces.size() - 1)].id : find(front) ? front : mPlaces.isEmpty() ? QString() : mPlaces[0].id);
    if (hadFocus && !hasKeyboard()) {
        setFocus();
    }
    showHint();
}

void RemoteTab::showPlace(const QString &id, bool byUser)
{
    mPlace = id;
    Place *place = find(id);
    if (place) {
        openPlace(*place);
    }
    const bool hadFocus = hasKeyboard();
    mWork->setCurrentWidget(place && place->tab() ? place->tab() : mWork->widget(0));
    mLower->setVisible(!place || !place->isPage); // The terminals belong to the repositories
    placeChats();
    pickTerminal();
    fillTabs();
    bringWindows();
    if (byUser && hadFocus) {
        setFocus();
    }
}

void RemoteTab::openPlace(Place &place)
{
    if (mLink && !place.isAsked) {
        place.isAsked = true;
        mLink->send(MessageLink::OpenTab, place.id);
    }
}

// The user has seen what is not saved, or it was not looked at. Then it is shown when there is something.
void RemoteTab::closePlace(const QString &id)
{
    const Place *place = find(id);
    if (place && place->page && !place->isThere) {
        showPlace(id, true); // It is not known what is there now
    } else if (place && !place->isPage && mLink) {
        mLink->send(MessageLink::CloseTab, id, QString()); // It asks when something runs in it
    } else if (place && (!place->page || place->page->mayClose()) && mLink) {
        mLink->sendLarge(MessageLink::PageAction, packMessage(id, quint8(PageTab::Close), QUrl(), false));
    }
}

void RemoteTab::movePlaces()
{
    const QString id = mMoved;
    mMoved = QString();
    const Place *place = id.isEmpty() ? nullptr : find(id);
    if (place && mLink) {
        const qsizetype next = place - mPlaces.constData() + 1;
        mLink->send(MessageLink::MoveTab, id, next < mPlaces.size() ? mPlaces[next].id : QString());
    }
}

void RemoteTab::moveTerminals()
{
    const QList<RemoteTerminal> terminals = terminalsIn(mPlace);
    for (int i = 0; i < terminals.size() && mLink; i++) {
        if (terminals[i].id == mMovedTerminal) {
            const qint32 next = i + 1 < terminals.size() ? terminals[i + 1].id : 0;
            mLink->send(MessageLink::MoveTerminal, terminals[i].id, next);
        }
    }
    mMovedTerminal = 0;
}

void RemoteTab::showPlaceMenu(const QPoint &pos)
{
    const int index = mPlaceTabs->tabAt(pos);
    const Place *place = index < 0 ? nullptr : find(mPlaceTabs->tabData(index).toString());
    if (!place || !mLink) {
        return;
    }
    auto *menu = makeMenu(this);
    if (!place->isPage) { // The name of a page is that of its file or branch
        QAction *rename = menu->addAction(tr("Rename"), this, [this, index, id = place->id, title = place->title, usual = place->usualTitle]() {
            if (mPlaceTabs->tabData(index).toString() == id) {
                mPlaceTabs->rename(index, title, usual);
                mRenamed = id;
            }
        });
        rename->setToolTip(tr("Only the name of the tab. Folders and files keep theirs."));
    }
    menu->addAction(tr("Close"), this, [this, id = place->id]() { closePlace(id); });
    menu->popup(mPlaceTabs->mapToGlobal(pos));
}

void RemoteTab::showAddMenu()
{
    auto *owner = new QWidget(this); // Of the commands, until the menu is closed
    owner->hide();
    Commands commands(owner);
    commands.startGroup(tr("New Tab from %1").arg(mAddress));
    commands.add(u"plus"_s, tr("Repository, Folder or Markdown…"),
                 tr("Choose something on the other computer, and open it in a new tab here and there"),
                 QKeySequence(), [this]() {
        auto *dialog = new BrowseDialog(mSource, tr("New Tab from %1").arg(mAddress), mBrowsed, true, this);
        connect(dialog, &BrowseDialog::chosen, this, [this](const QString &path, const QString &in) {
            mBrowsed = in;
            open(path);
        });
        dialog->open();
    });
    commands.startGroup(tr("Opened Before or Nearby"));
    for (const RemotePlace &before : std::as_const(mBefore)) {
        commands.add(u"tabs"_s, before.title, plainTip(before.place), QKeySequence(), [this, path = before.id]() { open(path); });
    }
    auto *menu = new MainMenu(commands.entries(), QString(), this);
    connect(menu, &QObject::destroyed, owner, &QObject::deleteLater);
    menu->popup(mAddPlace->mapToGlobal(QPoint(0, mAddPlace->height() + 2)));
}

void RemoteTab::open(const QString &path)
{
    if (mLink) {
        mFolderToAdd = path;
        mLink->send(MessageLink::Open, path, false);
    }
}

void RemoteTab::addFolder()
{
    const Place *place = find(mFolderTab);
    if (place && place->isThere) {
        const QString folder = mFolderToAdd;
        mFolderToAdd = QString();
        mFolderTab.clear();
        if (place->workspace && !folder.isEmpty() && place->workspace->model()->repos().isEmpty()) {
            place->workspace->addFolders({folder});
        }
    }
}

void RemoteTab::share(Place &place)
{
    place.shared = new SharedTab(place.tab(), false);
    mWork->addWidget(place.tab());
    connect(place.shared, &SharedTab::changed, this, [this, id = place.id](const QVariantMap &state) {
        Place *place = find(id);
        if (place && mLink && place->isThere) {
            mLink->sendLarge(MessageLink::State, place->peer.pack(id, state), id);
        }
    });
}

void RemoteTab::makePage(Place &place, const QVariantMap &state)
{
    const QString file = mFolder.filePath(u"%1.vesc_desk"_s.arg(++mFiles));
    QSettings(file, QSettings::IniFormat).setValue("mode"_L1, state["mode"_L1]);
    place.page = new PageTab(file, nullptr, mSource);
    place.page->setShared(state);
    share(place);
    const auto act = [this, id = place.id](PageTab::Action action, const QUrl &link, bool newTab) {
        Place *place = find(id);
        if (place && mLink && place->isThere) {
            place->shared->tellNow(); // What was written until now comes first
            mLink->sendLarge(MessageLink::PageAction, packMessage(id, quint8(action), link, newTab));
        }
    };
    connect(place.page, &PageTab::actionWanted, this, act);
    connect(place.page, &PageTab::askWanted, this, [act]() { act(PageTab::Ask, QUrl(), false); });
    connect(place.page, &PageTab::closeWanted, this, [this, id = place.id]() { closePlace(id); });
}

// The dialog has the agents of that tab, which was maybe not looked at yet
void RemoteTab::askAbout()
{
    Place *in = find(mAskIn);
    if (!page() || mAskAbout != mPlace) {
        mAskAbout.clear(); // The user is somewhere else now
        return;
    } else if (in && !in->workspace) {
        openPlace(*in); // This comes again then
        return;
    }
    mAskAbout.clear();
    if (const AskDialog *dialog = page()->ask(in ? in->workspace : nullptr)) {
        connect(dialog, &AskDialog::sentToTerminal, this, [this, id = mAskIn]() { showPlace(id, true); }); // The user presses Enter there
    }
}

void RemoteTab::makeWorkspace(Place &place, const QVariantMap &state)
{
    const QString file = mFolder.filePath(u"%1.vesc_desk"_s.arg(++mFiles));
    {
        QSettings settings(file, QSettings::IniFormat);
        const QSettings own(mFile, QSettings::IniFormat);
        settings.setValue("splitter"_L1, own.value("splitter"_L1));
        settings.setValue("chatOpen"_L1, own.value("chatOpen"_L1, true)); // When there are any
        for (const QString &key : {u"chatWidth"_s, u"chatAtRight"_s}) {
            if (own.contains(key)) {
                settings.setValue(key, own.value(key));
            }
        }
        for (auto it = state.cbegin(); it != state.cend(); ++it) {
            if (Workspace::isShared(it.key())) {
                settings.setValue(it.key(), it.value());
            }
        }
    }
    auto *workspace = new Workspace(file, nullptr, mSource);
    place.workspace = workspace;
    share(place);
    connect(workspace, &Workspace::terminalWanted, this, [this, id = place.id](const QString &repo, const QString &agent, const QString &folder) {
        if (repo.isEmpty() && agent.isEmpty()) {
            toggleTerminals();
        } else {
            askForTerminal(MessageLink::OpenTerminal, id, repo, agent, folder);
        }
    });
    connect(workspace, &Workspace::programWanted, this, &RemoteTab::openInProgram);
    mLower->addButton(workspace->chats()->button());
    workspace->chats()->button()->hide(); // Until it is in front
    connect(workspace->chats(), &ChatPanel::sendWanted, this, [this, id = place.id](const QString &chat, MessageLink::Type type, const QByteArray &bytes) {
        Place *place = find(id);
        if (place && mLink && place->isThere) { // Or else it is sent when it is there again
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
    connect(workspace, &Workspace::descriptionWanted, this, [this, id = place.id](const QString &repo) {
        if (mLink) {
            mLink->send(MessageLink::OpenDescription, id, repo);
        }
    });
    connect(workspace, &Workspace::pageWanted, this, [this](const QString &file) {
        if (mLink) {
            mLink->send(MessageLink::Open, file, true);
        }
    });
}

void RemoteTab::takeState(const QByteArray &bytes)
{
    QString id;
    quint32 number = 0;
    quint32 taken = 0;
    QVariantMap state;
    Place *place = nullptr;
    if (!SharedPeer::read(bytes, id, number, taken, state) || !(place = find(id))) {
        return;
    } else if (place->isThere && place->shared && place->shared->isBeingUsed()) {
        place->shared->tellNow(); // Such as a file that was just opened here, while Follow went to another one there
    }
    if (!place->peer.isUpToDate(taken)) {
        return; // It does not have what was changed here since then. When that is there it answers.
    }
    place->peer.wasTaken(taken);
    const bool isFirst = !place->isThere;
    place->isThere = true;
    QVariantMap merged = state;
    if (Tab *tab = place->tab()) {
        merged = place->peer.merge(number, state, tab->shared());
        place->shared->take(merged);
        tab->setEnabled(true);
        if (place->workspace) {
            place->workspace->chats()->setEnabled(true);
        }
    } else {
        place->peer.merge(number, state, {});
        if (place->isPage) {
            makePage(*place, state);
        } else {
            makeWorkspace(*place, state);
        }
    }
    if (merged != state) {
        mLink->sendLarge(MessageLink::State, place->peer.pack(id, merged), id);
    } else {
        mLink->send(MessageLink::StateTaken, id, number);
    }
    if (isFirst && place->workspace) {
        place->workspace->chats()->connected();
        if (id == mAskIn && !mAskAbout.isEmpty()) {
            askAbout();
        }
    }
    if (isFirst && id == mPlace) {
        const bool hadFocus = hasKeyboard();
        mWork->setCurrentWidget(place->tab());
        placeChats();
        if (hadFocus && (!mIsInTerminals || place->isPage)) {
            setFocus();
        }
    }
    if (isFirst && id == mFolderTab) {
        addFolder();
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

void RemoteTab::setOrder(QList<RemoteTerminal> terminals)
{
    for (RemoteTerminal &one : mTerminals) {
        if (one.tab == mPlace) {
            one = terminals.takeFirst();
        }
    }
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
    if (mMovedTerminal != 0) { // The other one does not know it yet
        QHash<int, qsizetype> order;
        for (const RemoteTerminal &terminal : old) {
            order.insert(terminal.id, order.size());
        }
        QList<RemoteTerminal> now = terminalsIn(mPlace);
        std::stable_sort(now.begin(), now.end(), [&](const RemoteTerminal &a, const RemoteTerminal &b) {
            return order.value(a.id, order.size()) < order.value(b.id, order.size());
        });
        setOrder(now);
    }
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
    const bool isLast = mLower->isOpen() && terminalsIn(mPlace).isEmpty() && !old.isEmpty();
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
        const int wanted = at >= 0 ? at : mWantedNumber;
        if (at < 0) {
            mWantedNumber = 0;
        }
        mCurrent[mPlace] = terminals[qBound(0, wanted, int(terminals.size()) - 1)].id;
        showCurrent();
    } else if (mLower->isOpen() && mStack->currentWidget() != current()) {
        showCurrent();
    }
}

void RemoteTab::showTerminals(bool shown, bool byUser)
{
    const bool wasOpen = mLower->isOpen(), hadFocus = hasKeyboard();
    mLower->showTerminals(shown);
    mAdd->setVisible(shown);
    mHelp->setVisible(shown);
    fillTabs();
    bringWindows();
    showHint();
    mLower->updateParts();
    if (shown && !wasOpen) {
        if (mCurrent.contains(mPlace)) {
            showCurrent(byUser);
        } else {
            askForTerminal(MessageLink::OpenTerminal, mPlace, QString());
        }
    } else if (!shown && wasOpen && hadFocus && mIsInTerminals && workspace()) {
        workspace()->setFocus();
    }
}

void RemoteTab::toggleTerminals()
{
    if (mLower->isOpen() && current() && !mIsInTerminals) {
        current()->setFocus();
    } else {
        mIsInTerminals = true;
        showTerminals(!mLower->isOpen());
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
        if (mLower->isOpen() && terminal.id == mCurrent.value(mPlace) && !terminal.writtenBy.isEmpty()) {
            text = tr("%1 wrote this command. It runs when you press Enter.").arg(terminal.writtenBy);
        } else if (mLower->isOpen() && terminal.id == mCurrent.value(mPlace) && !terminal.hasWindows && mWindows && mWindows->isReady()) {
            text = tr("Programs in it open their windows on %1. One per Repository changes that.").arg(mAddress);
        }
    }
    mSummary->setText(mLower->isOpen() ? text : running.join(u", "_s));
    if (mLink) {
        showState(!mNotice.isEmpty() ? mNotice : mPlaces.isEmpty() ? tr("Nothing is open there") : QString(), false);
    }
}

void RemoteTab::fillTabs()
{
    struct Entry {
        QString text, tip;
        QVariant data;
        bool isMarked, isCurrent;
        QIcon icon = {};
    };
    auto fill = [](TabBar *bar, const QList<Entry> &entries) {
        const QSignalBlocker blocker(bar);
        while (bar->count() > entries.size()) {
            bar->removeTab(bar->count() - 1);
        }
        for (int i = 0; i < entries.size(); i++) {
            const QString text = buttonText(entries[i].text);
            if (i >= bar->count()) {
                bar->addTab(text);
            } else if (bar->tabText(i) != text) {
                bar->setTabText(i, text);
            }
            bar->setTabIcon(i, entries[i].icon);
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
        const bool isHere = terminal.hasWindows && mWindows && mWindows->isReady();
        const QIcon icon = isHere ? symbolIcon(u"window"_s, terminal.color) : terminal.color.isValid() ? colorIcon(terminal.color) : QIcon();
        terminals.append({terminal.name, isHere ? tr("Programs that you start in it open their windows here")
                                                : tr("Programs that you start in it open their windows on %1").arg(mAddress),
                          terminal.id, mMarked.contains(terminal.id), terminal.id == mCurrent.value(mPlace), icon});
    }
    fill(mPlaceTabs, places);
    fill(mTabs, terminals);
    mTabs->setVisible(mLower->isOpen() && !terminals.isEmpty());
    mOnePerRepo->setVisible(mLower->isOpen() && mLink && mNotOnePerRepo.contains(mPlace));
}

void RemoteTab::select(int id, bool byUser)
{
    const auto found = std::find_if(mTerminals.cbegin(), mTerminals.cend(), [&](const RemoteTerminal &one) { return one.id == id; });
    if (found == mTerminals.cend() || (id == mCurrent.value(mPlace) && mLower->isOpen())) {
        return;
    }
    mCurrent[found->tab] = id;
    if (found->tab != mPlace) {
        showPlace(found->tab, byUser);
    }
    mMarked.remove(id);
    // It comes a moment after the user asked for it, who can be writing somewhere else by then
    mIsInTerminals = byUser || mIsInTerminals || QApplication::focusWidget() == mAskedFrom;
    if (mLower->isOpen()) {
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
    if (!mLower->isOpen()) {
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
    return mLower->isOpen() ? mShown.value(mCurrent.value(mPlace)) : nullptr;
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
        if (!mLower->isOpen()) {
            setStyleProperty(mLower->button(), "marked", true);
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
    const QString running = terminal == mTerminals.cend() ? QString() : terminal->program;
    if (id && (running.isEmpty() || confirm(this, tr("Close the Terminal"), tr("%1 is still running in it. End it?").arg(running))) && mLink) {
        mLink->send(MessageLink::Close, qint32(id), running);
    }
}

// ---- Windows of programs ----

void RemoteTab::updateWindows()
{
    const bool isMissing = mWindows && !(mXpra->problem().isEmpty() && mWindows->problemThere().isEmpty());
    mWindowsHelp->setVisible(isMissing);
    fillTabs();
    bringWindows();
    showHint();
    mWindowsHelp->setToolTip(plainTip(tr("Programs with windows open them on %1. Click to see what is needed to have them here.").arg(mAddress)));
}

void RemoteTab::bringWindows()
{
    const Place *place = find(mPlace);
    if (mLink && mWindows && mWindows->isReady() && mLower->isOpen() && place && !place->isPage && !mBrought.contains(mPlace)) {
        mBrought.insert(mPlace);
        mLink->send(MessageLink::WindowsHere, mPlace);
    }
}

int RemoteTab::programTextSize() const
{
    const int percent = QSettings(mFile, QSettings::IniFormat).value("programText"_L1).toInt();
    return percent <= 0 ? 0 : std::clamp(percent, 50, 400);
}

void RemoteTab::setProgramTextSize(int percent)
{
    QSettings(mFile, QSettings::IniFormat).setValue("programText"_L1, percent);
    mProgramText->setIconText(tr("%1 %").arg(percent > 0 ? percent : WindowClient::usualTextSize()));
    mProgramTextTimer.start();
}

void RemoteTab::stepProgramTextSize(int step)
{
    constexpr std::array sizes{75, 100, 125, 150, 175, 200, 250, 300};
    const int now = programTextSize() > 0 ? programTextSize() : WindowClient::usualTextSize();
    if (step > 0) {
        const auto next = std::upper_bound(sizes.cbegin(), sizes.cend(), now);
        setProgramTextSize(next == sizes.cend() ? now : *next);
    } else {
        const auto next = std::lower_bound(sizes.cbegin(), sizes.cend(), now);
        setProgramTextSize(next == sizes.cbegin() ? now : *std::prev(next));
    }
}

void RemoteTab::openInProgram(const QString &path)
{
    if (mWindows && mWindows->isReady()) {
        mLink->send(MessageLink::OpenInProgram, path);
    } else {
        showWindowsHelp();
    }
}

void RemoteTab::showWindowsHelp()
{
    if (!mWindows) {
        return;
    }
    QMessageBox box(QMessageBox::Information, tr("Windows of Programs"), QString(), QMessageBox::Close, this);
    box.setTextFormat(Qt::PlainText);
    QString text = tr("Programs with windows that you start in a terminal open them on %1. To have them here, both computers need Xpra %2 or newer.")
                       .arg(mAddress).arg(Xpra::oldestVersion);
    bool needsPage = false;
    QList<std::pair<QPushButton *, QString>> copies; // With the computers that they are for
    auto add = [&](const QString &problem, const QString &computer, const QString &command) {
        if (problem.isEmpty()) {
            return;
        }
        text += u"\n\n"_s + tr("%1 on %2.").arg(problem, computer);
        needsPage = needsPage || command.isEmpty();
        if (!command.isEmpty()) {
            const QString name = buttonText(computer);
            QPushButton *copy = box.addButton(tr("Copy the Command for %1").arg(name), QMessageBox::ActionRole);
            copies.append({copy, name});
            disconnect(copy, &QPushButton::clicked, nullptr, nullptr); // The box stays open, as there can be two of them
            connect(copy, &QPushButton::clicked, copy, [copy, command, &copies]() {
                QGuiApplication::clipboard()->setText(command);
                for (const auto &[button, place] : std::as_const(copies)) { // Only one of them is in the clipboard
                    button->setMinimumWidth(button->width());
                    button->setText((button == copy ? tr("Copied for %1") : tr("Copy the Command for %1")).arg(place));
                }
            });
        }
    };
    add(mXpra->problem(), tr("this computer"), Xpra::installCommand());
    add(mWindows->problemThere(), mAddress, mWindows->commandThere());
    text += u"\n\n"_s + tr("Paste a command in a terminal on its computer. It adds the packages of xpra.org, installs Xpra from there and turns off the service "
                           "that comes with it, which would listen in your network. New terminals use it after that.");
    box.setText(text);
    if (needsPage) {
        QPushButton *page = box.addButton(tr("Open the Download Page"), QMessageBox::ActionRole);
        connect(page, &QPushButton::clicked, page, []() { QDesktopServices::openUrl(QUrl(Xpra::installPage())); });
    }
    box.exec();
}

// Those of the tab in front can be beside the terminals
void RemoteTab::placeChats()
{
    for (const Place &place : std::as_const(mPlaces)) {
        if (place.workspace && place.id != mPlace) {
            place.workspace->chats()->setLower(nullptr);
            place.workspace->chats()->button()->hide();
        }
    }
    if (const Workspace *front = workspace()) {
        front->chats()->setLower(mLower);
        front->chats()->button()->show();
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
