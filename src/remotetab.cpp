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
#include "config.h"
#include "dialogs.h"
#include "shell.h"
#include "tabbar.h"
#include "terminal.h"
#include "theme.h"
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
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
    setObjectName(u"terminals"_s);
    setAttribute(Qt::WA_StyledBackground);
    setFocusPolicy(Qt::StrongFocus);
    auto makeTabs = []() {
        auto *tabs = new TabBar;
        tabs->setDrawBase(false);
        tabs->setExpanding(false);
        tabs->setFocusPolicy(Qt::NoFocus);
        return tabs;
    };
    mPlaces = makeTabs();
    mTabs = makeTabs();
    mAdd = new QToolButton;
    mAdd->setText(u"+"_s);
    mAdd->setToolTip(tr("Another terminal in the folder of this one (Ctrl+Shift+T)"));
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
    mStack = new QStackedWidget;

    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 0, 4, 0);
    bar->setSpacing(4);
    bar->addWidget(mTabs);
    bar->addWidget(mAdd);
    bar->addWidget(mState, 1);
    bar->addWidget(mConnect);
    auto *places = new QHBoxLayout;
    places->setContentsMargins(4, 0, 4, 0);
    places->addWidget(mPlaces);
    places->addStretch();
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(places);
    layout->addLayout(bar);
    layout->addWidget(mStack, 1);

    connect(mConnect, &QPushButton::clicked, this, [this]() { connectNow(true); });
    connect(mAdd, &QToolButton::clicked, this, &RemoteTab::add);
    connect(mTabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0) {
            select(mTabs->tabData(index).toInt());
        }
    });
    connect(mPlaces, &QTabBar::currentChanged, this, [this](int index) {
        const QString place = mPlaces->tabData(index).toString();
        for (const RemoteTerminal &terminal : std::as_const(mTerminals)) {
            if (terminal.tab == place) {
                select(terminal.id);
                return;
            }
        }
    });
    connect(new QShortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_T, this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut), &QShortcut::activated,
            this, &RemoteTab::add);
    mRetryTimer.setSingleShot(true);
    connect(&mRetryTimer, &QTimer::timeout, this, [this]() { connectNow(false); });
    mAliveTimer.setInterval(aliveMs);
    connect(&mAliveTimer, &QTimer::timeout, this, [this]() {
        if (mLink) {
            mLink->send(MessageLink::Alive);
        }
    });

    const QSettings state(mFile, QSettings::IniFormat);
    mWantedPlace = state.value("place"_L1).toString();
    mWantedNumber = state.value("terminal"_L1).toInt();
    fillTabs();
    mRetryTimer.start(0);
}

RemoteTab::~RemoteTab()
{
    delete std::exchange(mLink, nullptr);
    delete std::exchange(mSsh, nullptr); // Nothing comes from it while the terminals are removed
}

void RemoteTab::saveAll()
{
    QSettings state(mFile, QSettings::IniFormat);
    state.setValue("place"_L1, mWantedPlace);
    state.setValue("terminal"_L1, mWantedNumber);
}

void RemoteTab::colorsChanged()
{
    for (Terminal *terminal : std::as_const(mShown)) {
        terminal->colorsChanged();
    }
    fillTabs();
}

void RemoteTab::focusInEvent(QFocusEvent *event)
{
    Tab::focusInEvent(event);
    if (mQuestions && mStack->currentWidget() == mQuestions) {
        mQuestions->setFocus();
    } else if (current() && current()->isEnabled()) {
        giveKeyboard(current(), true);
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
    mAdd->setVisible(mLink && mCurrent);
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
    mStack->addWidget(mQuestions);
    connect(mSsh, &Shell::received, mQuestions, &Terminal::receive);
    connect(mQuestions, &Terminal::typed, mSsh, &Shell::write);
    connect(mQuestions, &Terminal::cellsChanged, mSsh, &Shell::setSize);
    connect(mSsh, &Shell::received, this, [this](const QByteArray &bytes) {
        constexpr qsizetype most = 20000;
        mSaid = (mSaid + bytes).right(most);
        if (mCanAsk && !mLink && mStack->currentWidget() != mQuestions) {
            const bool hadFocus = hasKeyboard();
            mStack->setCurrentWidget(mQuestions);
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
    mAliveTimer.start();
    showState(QString(), false);
    showCurrent();
    if (hadFocus) {
        setFocus();
    }
    mLink->read();
}

void RemoteTab::ended()
{
    const bool wasConnected = mLink;
    delete std::exchange(mLink, nullptr);
    mAliveTimer.stop();
    const bool hadFocus = hasKeyboard();
    for (Terminal *terminal : std::as_const(mShown)) {
        terminal->setEnabled(false); // It is gray, and nothing that is typed gets lost on the way
    }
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
        mStack->setCurrentWidget(mQuestions); // With what SSH said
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
    } else if (type == MessageLink::Added && readMessage(bytes, id)) {
        select(id);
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
    mCurrent = 0;
}

void RemoteTab::setTerminals(const QList<RemoteTerminal> &terminals)
{
    int before = -1; // Where the current one was
    for (int i = 0; i < mTerminals.size(); i++) {
        before = mTerminals[i].id == mCurrent ? i : before;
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
    if (!ids.contains(mCurrent)) {
        mCurrent = 0;
        int number = 0;
        for (const RemoteTerminal &terminal : terminals) { // What was shown the last time
            if (before < 0 && terminal.tab == mWantedPlace && number++ == mWantedNumber) {
                mCurrent = terminal.id;
            }
        }
        if (!mCurrent && !terminals.isEmpty()) {
            mCurrent = terminals[qBound(0, before, int(terminals.size()) - 1)].id;
        }
        showCurrent();
    }
    fillTabs();
    showHint();
}

void RemoteTab::showHint()
{
    QString text = mTerminals.isEmpty() ? tr("No terminals are open there") : QString();
    for (const RemoteTerminal &terminal : std::as_const(mTerminals)) {
        if (terminal.id == mCurrent && !terminal.writtenBy.isEmpty()) {
            text = tr("%1 wrote this command. It runs when you press Enter.").arg(terminal.writtenBy);
        }
    }
    showState(text, false);
}

void RemoteTab::fillTabs()
{
    struct Entry {
        QString text;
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
            bar->setTabTextColor(i, entries[i].isMarked ? colors().accentText : QColor());
            if (entries[i].isCurrent) {
                bar->setCurrentIndex(i);
            }
        }
    };
    QString place;
    for (const RemoteTerminal &terminal : std::as_const(mTerminals)) {
        place = terminal.id == mCurrent ? terminal.tab : place;
    }
    QList<Entry> places, terminals;
    for (const RemoteTerminal &terminal : std::as_const(mTerminals)) {
        const bool isMarked = mMarked.contains(terminal.id);
        const auto found = std::find_if(places.begin(), places.end(), [&](const Entry &entry) { return entry.data == terminal.tab; });
        if (found == places.end()) {
            places.append({terminal.tab, terminal.tab, isMarked, terminal.tab == place});
        } else {
            found->isMarked = found->isMarked || isMarked;
        }
        if (terminal.tab == place) {
            terminals.append({terminal.name, terminal.id, isMarked, terminal.id == mCurrent});
        }
    }
    fill(mPlaces, places);
    fill(mTabs, terminals);
    mPlaces->setVisible(places.size() > 1);
    mTabs->setVisible(!terminals.isEmpty());
}

void RemoteTab::select(int id)
{
    if (id == mCurrent || std::none_of(mTerminals.cbegin(), mTerminals.cend(), [&](const RemoteTerminal &one) { return one.id == id; })) {
        return;
    }
    mCurrent = id;
    mMarked.remove(id);
    showCurrent(true);
    fillTabs();
    if (mLink) {
        showHint();
    }
}

void RemoteTab::showCurrent(bool byUser)
{
    const auto found = std::find_if(mTerminals.cbegin(), mTerminals.cend(), [this](const RemoteTerminal &one) { return one.id == mCurrent; });
    if (found == mTerminals.cend()) {
        return;
    }
    mWantedPlace = found->tab;
    mWantedNumber = int(std::count_if(mTerminals.cbegin(), found, [&](const RemoteTerminal &one) { return one.tab == mWantedPlace; }));
    const bool hadFocus = hasKeyboard();
    Terminal *terminal = mShown.contains(mCurrent) ? mShown[mCurrent] : makeTerminal(mCurrent);
    mStack->setCurrentWidget(terminal);
    if (byUser && hadFocus) {
        terminal->setFocus();
    } else {
        giveKeyboard(terminal, hadFocus);
    }
}

Terminal *RemoteTab::current() const
{
    return mShown.value(mCurrent);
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
    connect(terminal, &Terminal::linkClicked, this, [this](const QString &link) {
        if (link.startsWith("http://"_L1) || link.startsWith("https://"_L1)) {
            QDesktopServices::openUrl(QUrl(link));
        } else {
            showState(tr("Files on %1 can not be opened from here yet").arg(mAddress), false);
        }
    });
    connect(terminal, &Terminal::bell, this, [this, id]() {
        if (id != mCurrent) {
            mMarked.insert(id);
            fillTabs();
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
    if (mLink && mCurrent) {
        mLink->send(MessageLink::Add, qint32(mCurrent));
    }
}
