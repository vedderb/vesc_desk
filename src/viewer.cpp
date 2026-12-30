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

#include "viewer.h"
#include "actionlog.h"
#include "comments.h"
#include "config.h"
#include "dialogs.h"
#include "diffpanes.h"
#include "symbols.h"
#include "tabbar.h"
#include "repomodel.h"
#include "theme.h"
#include "placelabel.h"
#include "reposet.h"
#include <QActionGroup>
#include <QCheckBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr int maxHistory = 100;
}

Viewer::Viewer(QWidget *parent) : QWidget(parent)
{
    mPool.setMaxThreadCount(1);
    mPool.setExpiryTimeout(5000);
    setObjectName(u"page"_s);
    setAttribute(Qt::WA_StyledBackground);

    mTabBar = new TabBar;
    mTabBar->setDocumentMode(true);
    mTabBar->setExpanding(false);
    mTabBar->setMovable(true);
    mTabBar->setTabsClosable(true);
    mTabBar->setElideMode(Qt::ElideMiddle);
    mTabBar->setDrawBase(false);
    mTabBar->setFocusPolicy(Qt::NoFocus);
    mTabBar->setContextMenuPolicy(Qt::CustomContextMenu);
    mTabBar->setIconSize(QSize(10, 10));
    mTabBar->hide();

    auto makeArrow = [this](Qt::ArrowType arrow, const QString &tip) {
        auto *button = new QToolButton;
        button->setArrowType(arrow);
        button->setAutoRaise(true);
        button->setToolTip(tip);
        connect(button, &QToolButton::clicked, this, [tip]() { ActionLog::add(u"command"_s, {{u"name"_s, tip}}); });
        return button;
    };
    mBack = makeArrow(Qt::LeftArrow, tr("Back (Alt+Left)"));
    mForward = makeArrow(Qt::RightArrow, tr("Forward (Alt+Right)"));

    mPlace = new PlaceLabel;
    mWholeFile = new QCheckBox(tr("Whole File"));
    mWholeFile->setToolTip(tr("The file as it is and not only its changes, with a green line at what is new or changed (Ctrl+D)"));
    mWholeFile->setFocusPolicy(Qt::NoFocus);
    mPage = new QPushButton(tr("Page"));
    mPage->setToolTip(tr("Opens this Markdown file in a tab, to read it as a page or to edit it"));
    mPage->setFocusPolicy(Qt::NoFocus);
    connect(mPage, &QPushButton::clicked, this, [this]() { emit pageWanted(current().repo->path() + u'/' + current().path); });
    mFolder = new QPushButton;
    mFolder->setObjectName(u"folder"_s);
    mFolder->setToolTip(tr("Click to see only one folder of the repository. The lists and all changes then only have what is in it.\n"
                           "For a folder further down, right-click a file that is in it."));
    mFolder->setFocusPolicy(Qt::NoFocus);
    connect(mFolder, &QPushButton::clicked, this, [this]() {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        addFolders(menu, current().repo);
        menu->popup(mFolder->mapToGlobal(QPoint(0, mFolder->height())));
    });
    mBase = new QPushButton;
    mBase->setToolTip(tr("The branch that is checked out here, and what it is compared with. Click to compare with the last commit or "
                         "with another branch. Nothing is checked out."));
    mBase->setFocusPolicy(Qt::NoFocus);
    mSidesButton = new QPushButton;
    mSidesButton->setObjectName(u"sides"_s);
    mSidesButton->setCheckable(true); // Only to show that it is on
    mSidesButton->setAccessibleName(tr("Side by Side"));
    mSidesButton->setToolTip(tr("Show the text as it was before beside the one that is there now, or both in one text.\n"
                                "Ctrl+Shift+D switches between one text and side by side."));
    mSidesButton->setFocusPolicy(Qt::NoFocus);
    mPanes = new DiffPanes;
    mView = mPanes->now();

    mCommentBox = new CommentBox(this);

    mFindBar = new QWidget;
    auto *findLayout = new QHBoxLayout(mFindBar);
    findLayout->setContentsMargins(4, 2, 4, 2);
    mFindText = new QLineEdit;
    mFindText->setPlaceholderText(tr("Find"));
    mFindText->setClearButtonEnabled(true);
    auto *previous = makeArrow(Qt::UpArrow, tr("Previous (Shift+Enter)"));
    auto *next = makeArrow(Qt::DownArrow, tr("Next (Enter)"));
    findLayout->addWidget(mFindText);
    findLayout->addWidget(previous);
    findLayout->addWidget(next);
    mFindBar->hide();

    auto *ask = new QPushButton(tr("Ask…"));
    ask->setToolTip(tr("Write to an agent what you want, and send it with what is open or selected (Ctrl+Return)"));
    ask->setFocusPolicy(Qt::NoFocus);
    connect(ask, &QPushButton::clicked, this, &Viewer::askClicked);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(3, 2, 4, 2);
    bar->setSpacing(3);
    bar->addWidget(mBack);
    bar->addWidget(mForward);
    bar->addSpacing(3);
    bar->addWidget(mPlace, 1);
    bar->addWidget(mPage);
    bar->addSpacing(3);
    bar->addWidget(mWholeFile);
    bar->addSpacing(3);
    bar->addWidget(mSidesButton);
    bar->addWidget(mFolder);
    bar->addWidget(mBase);
    bar->addWidget(ask);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(mTabBar);
    layout->addLayout(bar);
    layout->addWidget(mPanes, 1);
    layout->addWidget(mFindBar);

    connect(mTabBar, &QTabBar::currentChanged, this, [this](int index) {
        if (!mUpdatingTabs && index >= 0) {
            emit userMoved();
            open(mTabs[index].location, mTabs[index].kept ? Keep : Preview);
        }
    });
    connect(mTabBar, &QTabBar::tabMoved, this, [this](int from, int to) {
        if (!mUpdatingTabs) {
            mTabs.move(from, to);
            mCurrent = mTabBar->currentIndex();
            emit sessionChanged();
        }
    });
    connect(mTabBar, &QTabBar::tabCloseRequested, this, &Viewer::closeTab);
    connect(mTabBar, &QTabBar::tabBarDoubleClicked, this, [this](int index) {
        if (index >= 0) {
            mTabs[index].kept = true;
            updateTabs();
        }
    });
    connect(mTabBar, &QTabBar::customContextMenuRequested, this, [this](const QPoint &pos) {
        const int index = mTabBar->tabAt(pos);
        if (index < 0) {
            return;
        }
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        const Location location = mTabs[index].location;
        QAction *keep = menu->addAction(tr("Keep Open"), this, [this, location]() { open(location, Keep); });
        keep->setEnabled(!mTabs[index].kept);
        menu->addAction(tr("Close"), this, [this, location]() { // It can be at another place when the user chooses it
            const auto same = std::find_if(mTabs.cbegin(), mTabs.cend(), [&](const Tab &tab) { return tab.location.isSameFile(location); });
            if (same != mTabs.cend()) {
                closeTab(int(same - mTabs.cbegin()));
            }
        });
        menu->addAction(tr("Close Others"), this, [this, location]() {
            if (!location.repo) {
                return;
            }
            open(location, Keep);
            mTabs = {mTabs[mCurrent]};
            mCurrent = 0;
            updateTabs();
        });
        menu->popup(mTabBar->mapToGlobal(pos));
    });

    connect(mView->verticalScrollBar(), &QScrollBar::valueChanged, this, &Viewer::sessionChanged);
    connect(mFindText, &QLineEdit::textChanged, this, &Viewer::sessionChanged);

    connect(mBack, &QToolButton::clicked, this, &Viewer::goBack);
    connect(mForward, &QToolButton::clicked, this, &Viewer::goForward);
    connect(mPanes, &DiffPanes::backPressed, this, &Viewer::goBack);
    connect(mPanes, &DiffPanes::forwardPressed, this, &Viewer::goForward);
    connect(mPanes, &DiffPanes::userMoved, this, &Viewer::userMoved);
    connect(mWholeFile, &QCheckBox::clicked, this, &Viewer::toggleWholeFile);
    connect(mSidesButton, &QPushButton::clicked, this, &Viewer::showSides);
    connect(mBase, &QPushButton::clicked, this, &Viewer::showBases);

    connect(mPanes, &DiffPanes::commentWanted, this, &Viewer::startComment);
    connect(mPanes, &DiffPanes::viewMoved, this, [this]() {
        if (mCommentBox->isVisible() && mEdited < 0) {
            const DiffView *view = selectedView();
            mCommentBox->place(view->selection().rect.translated(view->mapTo(this, QPoint())));
        }
    });
    connect(mCommentBox, &CommentBox::done, this, [this]() {
        if (mEdited >= 0 && mEdited < mComments.size()) {
            mComments[mEdited] = mCommentBox->comment();
        } else {
            mComments.append(mCommentBox->comment());
            ActionLog::add(u"comment"_s, {{u"file"_s, mComments.last().location.path}, {u"line"_s, mComments.last().location.firstLine}});
        }
        mEdited = -1;
        setComments(mComments);
        mView->setFocus();
    });
    connect(mCommentBox, &CommentBox::closed, this, [this]() {
        mEdited = -1;
        mView->setFocus();
    });

    connect(mFindText, &QLineEdit::returnPressed, this, [this]() {
        find(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier);
    });
    connect(previous, &QToolButton::clicked, this, [this]() { find(true); });
    connect(next, &QToolButton::clicked, this, [this]() { find(false); });
    auto *escape = new QShortcut(Qt::Key_Escape, mFindText);
    escape->setContext(Qt::WidgetShortcut);
    connect(escape, &QShortcut::activated, this, [this]() {
        mFindBar->hide();
        mView->setFocus();
    });

    mSlow.setSingleShot(true);
    mSlow.setInterval(300);
    connect(&mSlow, &QTimer::timeout, this, [this]() {
        mPanes->clearDiff(tr("Reading…"));
        mTargetInView = -1;
    });
    updateSymbols();
    updateHeader();
}

Viewer::~Viewer()
{
    if (mCancel) {
        *mCancel = true;
    }
}

Location Viewer::current() const
{
    Location location = mCurrent >= 0 ? mTabs[mCurrent].location : Location();
    if (location.repo && mTargetInView == mTarget) {
        location.top = mView->verticalScrollBar()->value();
    }
    return location;
}

QList<Location> Viewer::openTabs() const
{
    QList<Location> list;
    for (const Tab &tab : mTabs) {
        list.append(tab.location);
    }
    return list;
}

QList<Location> Viewer::keptTabs() const
{
    QList<Location> list;
    for (const Tab &tab : mTabs) {
        if (tab.kept) {
            list.append(tab.location);
        }
    }
    return list;
}

Viewer::Session Viewer::session() const
{
    Session session{mTabs, mCurrent, mHistory, mHistoryIndex, mFindText->text(), !mFindBar->isHidden()};
    if (mCurrent >= 0) {
        session.tabs[mCurrent].location = current();
        if (mHistoryIndex >= 0 && mHistory[mHistoryIndex].isSamePlace(mTabs[mCurrent].location)) {
            session.history[mHistoryIndex] = current();
        }
    }
    return session;
}

void Viewer::restore(const Session &session)
{
    mTabs = session.tabs;
    mCurrent = mTabs.isEmpty() ? -1 : std::clamp(session.current, 0, int(mTabs.size()) - 1);
    mHistory = session.history;
    mHistoryIndex = std::clamp(session.historyIndex, -1, int(mHistory.size()) - 1);
    mLastWasFollow = false;
    mFindText->setText(session.findText);
    mFindBar->setVisible(session.findOpen);
    updateTabs();
    load();
}

void Viewer::saveTop()
{
    if (mCurrent >= 0 && mTargetInView == mTarget) {
        const int top = mView->verticalScrollBar()->value();
        mTabs[mCurrent].location.top = top;
        if (mHistoryIndex >= 0 && mHistory[mHistoryIndex].isSamePlace(mTabs[mCurrent].location)) {
            mHistory[mHistoryIndex].top = top;
        }
    }
}

void Viewer::open(const Location &location, Mode mode)
{
    if (!location.repo) {
        return;
    }
    emit opened();
    saveTop();
    const Location before = current();

    int index = -1;
    for (int i = 0; i < mTabs.size(); i++) {
        if (mTabs[i].location.isSameFile(location) && (index < 0 || i == mCurrent)) {
            index = i;
        }
    }
    if (index < 0 && mode != Keep) {
        for (int i = 0; i < mTabs.size(); i++) {
            index = mTabs[i].kept ? index : i;
        }
    }
    if (index < 0) {
        index = mCurrent + 1; // Next to the one that it was opened from
        mTabs.insert(index, Tab());
    }
    mTabs[index].location = location;
    mTabs[index].kept = mTabs[index].kept || mode == Keep;
    mCurrent = index;
    updateTabs();

    if (!before.repo || !before.isSamePlace(location) || mTargetInView != mTarget) {
        addToHistory(location, mode == Follow);
        load();
    } else if (location.top < 0) {
        mView->showLine(mView->firstMarked());
    }
}

void Viewer::addToHistory(const Location &location, bool follow)
{
    if (mHistoryIndex < 0 || !mHistory[mHistoryIndex].isSamePlace(location)) {
        if (follow && mLastWasFollow && mHistoryIndex >= 0) {
            mHistory[mHistoryIndex] = location;
        } else {
            mHistory.resize(mHistoryIndex + 1);
            mHistory.append(location);
            if (mHistory.size() > maxHistory) {
                mHistory.removeFirst();
            }
            mHistoryIndex = int(mHistory.size()) - 1;
        }
    }
    mLastWasFollow = follow;
}

// The next one whose repository is still in the list, or -1
int Viewer::findHistory(int step) const
{
    int index = mHistoryIndex + step;
    while (index >= 0 && index < mHistory.size() && !mHistory[index].repo) {
        index += step;
    }
    return index >= 0 && index < mHistory.size() ? index : -1;
}

void Viewer::goBack()
{
    emit userMoved();
    const int index = findHistory(-1);
    if (index >= 0) {
        saveTop();
        mHistoryIndex = index;
        mLastWasFollow = false;
        open(mHistory[index]);
        }
}

void Viewer::goForward()
{
    emit userMoved();
    const int index = findHistory(1);
    if (index >= 0) {
        saveTop();
        mHistoryIndex = index;
        mLastWasFollow = false;
        open(mHistory[index]);
        }
}

void Viewer::changeTab(int step)
{
    if (mTabs.size() > 1) {
        mTabBar->setCurrentIndex(int((mCurrent + step + mTabs.size()) % mTabs.size()));
    }
}

void Viewer::closeTab(int index)
{
    index = index < 0 ? mCurrent : index;
    if (index < 0 || index >= mTabs.size()) {
        return;
    }
    if (index == mCurrent) {
        saveTop();
        emit userMoved();
    }
    mTabs.removeAt(index);
    if (index != mCurrent) {
        mCurrent -= index < mCurrent;
        updateTabs();
        return;
    }
    mCurrent = mTabs.isEmpty() ? -1 : std::min(index, int(mTabs.size()) - 1);
    updateTabs();
    if (mCurrent >= 0) {
        addToHistory(mTabs[mCurrent].location, false);
    }
    load();
}

void Viewer::repoRemoved(Repo *repo)
{
    const bool other = current().repo == repo;
    for (int i = int(mTabs.size()) - 1; i >= 0; i--) {
        if (mTabs[i].location.repo == repo) {
            mTabs.removeAt(i);
            mCurrent -= i < mCurrent;
        }
    }
    mCurrent = std::min(mCurrent, int(mTabs.size()) - 1);
    updateTabs();
    if (other) {
        load();
    }
    if (mComments.removeIf([&](const Comment &comment) { return comment.location.repo == repo; })) {
        setComments(mComments);
    }
}

void Viewer::updateTabs()
{
    // The same name can be open from several repositories or folders. Those have more in their name.
    auto name = [](const Location &location, int level) {
        QString text = location.path.isEmpty() ? location.repo->name() : location.path.section(u'/', -1);
        if (!location.commit.isEmpty()) {
            text += u" @ "_s + location.commit.left(10);
        }
        if (level > 0 && !location.path.isEmpty()) {
            text += u" · "_s + location.repo->name();
        }
        if (level > 1 && location.path.contains(u'/')) {
            text = location.path.section(u'/', -2, -2) + u'/' + text;
        }
        return text;
    };
    mUpdatingTabs = true;
    while (mTabBar->count() > mTabs.size()) {
        mTabBar->removeTab(mTabBar->count() - 1);
    }
    while (mTabBar->count() < mTabs.size()) {
        mTabBar->addTab(QString());
    }
    for (int i = 0; i < mTabs.size(); i++) {
        const Location &location = mTabs[i].location;
        int level = 0;
        for (int j = 0; j < mTabs.size(); j++) {
            for (; i != j && level < 2 && name(mTabs[j].location, level) == name(location, level); level++) {}
        }
        mTabBar->setTabText(i, name(location, level).replace(u'&', "&&"_L1));
        mTabBar->setTabIcon(i, colorIcon(location.repo->color()));
        mTabBar->setTabTextColor(i, mTabs[i].kept || i == mCurrent ? QColor() : colors().muted);
        mTabBar->setTabToolTip(i, plainTip((location.path.isEmpty() ? tr("All changes") : location.path) + u'\n'
                                           + location.repo->place()
                                           + (mTabs[i].kept ? QString() : u'\n' + tr("Double-click to keep it open"))));
    }
    mTabBar->setCurrentIndex(mCurrent);
    mTabBar->setVisible(!mTabs.isEmpty());
    mUpdatingTabs = false;
    emit sessionChanged();
}

void Viewer::updateHeader()
{
    const Location location = current();
    Repo *repo = location.repo;
    const bool live = repo && location.commit.isEmpty();
    for (QWidget *widget : std::initializer_list<QWidget *>{mBack, mForward}) {
        widget->setVisible(repo);
    }
    mBack->setEnabled(canGoBack());
    mForward->setEnabled(canGoForward());
    mWholeFile->setVisible(repo && !location.path.isEmpty());
    mWholeFile->setChecked(location.wholeFile);
    mSidesButton->setVisible(repo);
    mPage->setVisible(repo && live && isMarkdown(location.path) && QFileInfo::exists(repo->path() + u'/' + location.path));
    mFolder->setVisible(live && location.path.isEmpty());
    mBase->setVisible(live);
    if (!repo) {
        PlaceLabel::Place none;
        none.rest = tr("Select a repository or a file to see its changes");
        mPlace->setPlace(none);
        return;
    }

    const QString commit = live ? QString() : tr("commit %1").arg(location.commit.left(12));
    const QString place = repo->place(!live); // The button has the branch
    const bool hasFile = !location.path.isEmpty();
    const QString &folder = repo->compare().folder;
    mPlace->setPlace({repo->color(), repo->name(), hasFile ? location.path : (live ? tr("All changes") : commit) + (folder.isEmpty() ? QString() : tr(" in %1").arg(folder)), repo->path(),
                      (live || !hasFile ? QString() : commit + u" · "_s)
                      + (place.startsWith(repo->name() + u" · "_s) ? place.mid(repo->name().size() + 3) : place == repo->name() ? QString() : place),
                      repo->path() + (hasFile ? u'/' + location.path : QString())});

    // A long name must not take the space of the file
    const QString branch = fontMetrics().elidedText(repo->state().branch, Qt::ElideMiddle, 24 * fontMetrics().averageCharWidth());
    const QString base = fontMetrics().elidedText(repo->comparedWith(), Qt::ElideMiddle, 32 * fontMetrics().averageCharWidth());
    mBase->setText((branch + u' ' + base).replace(u'&', "&&"_L1));
    constexpr int maxWidth = 160;
    const QString shown = mFolder->fontMetrics().elidedText(repo->compare().folder, Qt::ElideMiddle, qRound(maxWidth * textZoom()));
    mFolder->setText(shown.isEmpty() ? tr("All Folders") : QString(shown).replace(u'&', "&&"_L1));
}

void Viewer::toggleWholeFile()
{
    Location location = current();
    if (location.repo && !location.path.isEmpty()) {
        emit userMoved();
        // Stay at the same line
        const int line = mView->visibleNumbers().first;
        location.wholeFile = !location.wholeFile;
        location.top = -1;
        open(location);
        mScrollToLine = location.firstLine == 0 ? line : 0;
    }
    updateHeader();
}

DiffView *Viewer::selectedView() const
{
    return mPanes->active();
}

void Viewer::setSides(Sides sides)
{
    if (sides != mSides) {
        mSides = sides;
        updateSymbols();
        reloadHere();
    }
}

void Viewer::chooseSides(Sides sides)
{
    ActionLog::add(u"sides"_s, {{u"sides"_s, int(sides)}});
    settings().setValue("sides"_L1, int(sides)); // For new tabs
    if (sides != Sides::One) {
        settings().setValue("sidesBefore"_L1, int(sides));
    }
    emit userMoved();
    setSides(sides);
    emit sessionChanged();
}

void Viewer::toggleSides()
{
    const bool isAligned = settings().value("sidesBefore"_L1).toInt() == int(Sides::Aligned);
    chooseSides(mSides != Sides::One ? Sides::One : isAligned ? Sides::Aligned : Sides::Joined);
}

void Viewer::showSides()
{
    updateSymbols(); // The click changed if it is on
    auto *menu = new QMenu(this);
    menu->setObjectName(u"sidesMenu"_s);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    auto *choices = new QActionGroup(menu);
    const auto add = [&](Sides sides, const QString &text, const QString &tip) {
        QAction *action = addMenuChoice(choices, text, sides == mSides);
        action->setToolTip(tip);
        connect(action, &QAction::triggered, this, [this, sides]() { chooseSides(sides); });
        menu->addAction(action);
    };
    add(Sides::One, tr("One Text"), tr("What was removed is above what is new"));
    addMenuTitle(menu, tr("Side by Side"));
    add(Sides::Joined, tr("Joined with Bands"), tr("Each side is as it is, and bands show what became what. More fits on the screen"));
    add(Sides::Aligned, tr("Lines Beside Each Other"), tr("There are empty lines where only the other side has something"));
    menu->popup(mSidesButton->mapToGlobal(QPoint(0, mSidesButton->height())));
}

void Viewer::reloadHere()
{
    if (mCurrent < 0) {
        return;
    }
    const bool isShown = mTargetInView == mTarget;
    const QString file = isShown ? mView->fileAt(mView->verticalScrollBar()->value()) : QString();
    const int line = isShown ? mView->visibleNumbers().first : 0;
    mTabs[mCurrent].location.top = isShown ? -1 : mTabs[mCurrent].location.top;
    load();
    mScrollToFile = file;
    mScrollToLine = line;
}

void Viewer::updateSymbols()
{
    mSidesButton->setChecked(mSides != Sides::One);
    mSidesButton->setIcon(symbolIcon(mSides == Sides::One ? u"sides-one"_s : mSides == Sides::Joined ? u"sides-joined"_s : u"sides-aligned"_s));
}

void Viewer::startFind()
{
    const QString selected = selectedView()->textCursor().selectedText();
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) {
        mFindText->setText(selected);
    }
    mFindBar->show();
    mFindText->setFocus();
    mFindText->selectAll();
}

void Viewer::find(bool backward)
{
    const QString text = mFindText->text();
    if (text.isEmpty()) {
        return;
    }
    emit userMoved();
    setStyleProperty(mFindText, "missing", !mPanes->find(text, backward));
}

void Viewer::scrollToChange(const QString &path)
{
    if (current().path.isEmpty() && mTargetInView != mTarget) {
        mScrollToFile = path;
    } else {
        mScrollToChange = mRunning;
    }
}

void Viewer::setComments(const QList<Comment> &comments)
{
    const Comment edited = mComments.value(mEdited);
    mComments = comments;
    mComments.removeIf([](const Comment &comment) { return !comment.location.repo; });
    if (mEdited >= 0) { // The box can be open while they are sent or others are removed
        const auto same = std::find_if(mComments.cbegin(), mComments.cend(), [&](const Comment &comment) {
            return comment.location.isSamePlace(edited.location) && comment.text == edited.text && comment.code == edited.code;
        });
        mEdited = same == mComments.cend() ? -1 : int(same - mComments.cbegin());
    }
    placeComments();
    emit commentsChanged();
}

void Viewer::startComment()
{
    const Location shown = current();
    DiffView *view = selectedView();
    const DiffView::Selection selection = view->selection();
    if (!shown.repo || selection.code.isEmpty()) {
        return;
    }
    Comment comment;
    comment.location = shown;
    comment.location.path = selection.file.isEmpty() ? shown.path : selection.file;
    comment.location.firstLine = selection.firstLine;
    comment.location.lastLine = selection.lastLine;
    comment.location.note.clear();
    comment.location.top = -1;
    comment.code = selection.code;
    mEdited = -1;
    view->hideCommentButton(); // The box takes over from it
    mCommentBox->start(comment, selection.rect.translated(view->mapTo(this, QPoint())));
}

void Viewer::editComment(int index)
{
    if (index >= 0 && index < mComments.size()) {
        open(mComments[index].location);
        mEdited = index;
        Comment comment = mComments[index];
        comment.sent = false;
        mCommentBox->start(comment, QRect(mView->mapTo(this, mView->rect().center()), QSize()));
    }
}

void Viewer::placeComments()
{
    const Location shown = current();
    QList<DiffView::Range> ranges;
    bool moved = false;
    for (Comment &comment : mComments) {
        Location &location = comment.location;
        const bool here = location.repo == shown.repo && location.commit == shown.commit && mTargetInView == mTarget;
        if (!here || (!shown.path.isEmpty() && location.path != shown.path)) {
            continue;
        }
        if (!shown.path.isEmpty() && location.commit.isEmpty() && (shown.wholeFile || mView->hasNumber(location.firstLine))) {
            // The first of its lines that is in the new file tells where it is now. Not when the changes are of another part of
            // the file, where the same text can be by chance.
            const QStringList code = comment.code.split(u'\n');
            const auto line = std::find_if(code.cbegin(), code.cend(), [](const QString &text) { return !text.startsWith(u'-'); });
            const int now = line == code.cend() ? 0 : mView->findNumber(line->mid(2), location.firstLine);
            if (now > 0 && now != location.firstLine) {
                location.lastLine += now - location.firstLine;
                location.firstLine = now;
                moved = true;
            }
        }
        ranges.append({location.path, location.firstLine, location.lastLine});
    }
    mView->setCommented(ranges);
    if (moved) {
        emit commentsChanged();
    }
}

void Viewer::colorsChanged()
{
    updateTabs();
    updateHeader();
    updateSymbols();
    mPanes->colorsChanged();
    emit commentsChanged(); // Those that were sent have another color
}

void Viewer::repoUpdated(Repo *repo)
{
    updateTabs(); // The branch can be another one
    const Location location = current();
    if (repo != location.repo) {
        return;
    }
    updateHeader();
    if (location.commit.isEmpty()) {
        const FileChange *file = location.path.isEmpty() ? nullptr : repo->file(location.path);
        if (location.path.isEmpty() || location.wholeFile || mTargetInView != mTarget || repo->state().against != mShownAgainst
                || mShownFile != (file ? *file : FileChange())) {
            startDiff();
        }
    } else if (location.path.isEmpty() && repo->compare().folder != mShownFolder) {
        startDiff();
    }
}

void Viewer::load()
{
    mTarget++;
    mScrollToChange = false;
    mScrollToFile.clear();
    mScrollToLine = 0;
    updateHeader();
    if (current().repo) {
        startDiff();
        mSlow.start();
    } else {
        mSlow.stop();
        mPanes->clearDiff(QString());
        mTargetInView = -1;
    }
    emit currentChanged();
}

void Viewer::startDiff()
{
    if (mRunning) {
        mAgain = true;
        if (mTarget != mRunningTarget) {
            *mCancel = true; // Nobody waits for it any more
        }
        return;
    }
    const Location location = current();
    if (!location.repo) {
        return;
    } else if (!location.repo->hasState() && location.commit.isEmpty()) {
        mShownAgainst.clear(); // It is read when it is known what to compare with
        return;
    }

    DiffRequest request;
    request.path = location.repo->path();
    request.against = location.repo->state().against;
    request.folder = location.repo->compare().folder;
    request.file = location.path;
    request.wholeFile = location.wholeFile;
    request.sides = mSides;
    request.commit = location.commit;
    request.firstLine = location.firstLine;
    request.lastLine = location.lastLine;
    request.note = location.note;
    if (location.path.isEmpty()) {
        request.files = location.repo->state().files;
        request.withHeaders = true;
    } else {
        const FileChange *file = location.repo->file(location.path);
        mShownFile = file ? *file : FileChange();
        if (file) {
            request.files.append(*file);
        }
    }
    mShownAgainst = request.against;
    mShownFolder = request.folder;

    mRunning = true;
    mAgain = false;
    mRunningTarget = mTarget;
    mCancel = std::make_shared<std::atomic_bool>(false);
    mPool.start([this, request, cancel = mCancel, target = mTarget]() {
        const Diff diff = readDiff(request, cancel);
        // The pool is a part of this, which waits for it before it is gone
        QMetaObject::invokeMethod(this, [this, target, diff]() { diffDone(target, diff); }, Qt::QueuedConnection);
    });
}

void Viewer::diffDone(int target, const Diff &diff)
{
    mRunning = false;
    const bool again = mAgain;
    const Location location = current();
    if (target == mTarget && !*mCancel && location.repo) {
        mSlow.stop();
        int line = -1;
        const bool isNew = mTargetInView != target;
        if (isNew) {
            mPanes->setDiff(diff);
        } else {
            line = mPanes->updateDiff(diff);
        }
        mTargetInView = target;
        if (diff.lines.isEmpty()) {
            const QString error = location.repo->state().error;
            mPanes->clearDiff(!diff.error.isEmpty() ? diff.error : !error.isEmpty() ? error
                             : location.path.isEmpty() ? (mShownFolder.isEmpty() ? tr("No changes") : tr("No changes in %1").arg(mShownFolder))
                                                       : tr("No changes. Whole File shows what is in it."));
        } else if (mScrollToLine > 0) {
            mView->verticalScrollBar()->setValue(std::max(0, mView->findNumberIn(mScrollToFile, mScrollToLine)));
        } else if (!mScrollToFile.isEmpty()) {
            mView->showLine(location.path.isEmpty() ? mView->findFile(mScrollToFile) : -1);
        } else if (isNew && location.top >= 0) {
            mView->verticalScrollBar()->setValue(location.top);
        } else if (isNew) {
            mView->showLine(mView->firstMarked());
        } else if (mScrollToChange && line >= 0) {
            mView->showLine(line);
        }
        mScrollToFile.clear();
        mScrollToLine = 0;
        mScrollToChange = mScrollToChange && again;
        placeComments();
    }
    if (again) {
        startDiff();
    }
}

void Viewer::showBases()
{
    const QPointer<Repo> repo = current().repo;
    if (!repo) {
        return;
    }
    mPool.start([this, repo, path = repo->path()]() {
        const QList<Branch> branches = listBranches(path);
        QMetaObject::invokeMethod(this, [this, repo, branches]() {
            if (repo) {
                showBaseMenu(repo, branches);
            }
        }, Qt::QueuedConnection);
    });
}

void Viewer::setFolder(Repo *repo, const QString &folder)
{
    Compare compare = repo->compare();
    compare.folder = folder;
    repo->setCompare(compare);
    ActionLog::add(u"folder"_s, {{u"repository"_s, repo->path()}, {u"folder"_s, folder}});
    updateHeader();
    emit compareChanged();
}

void Viewer::addFolders(QMenu *menu, Repo *repo)
{
    constexpr int maxFolders = 30;
    const QString &now = repo->compare().folder;
    QStringList folders; // At the top of the repository, with what changed last first
    QHash<QString, int> counts;
    QList<FileChange> files = repo->state().files + repo->state().others;
    std::stable_sort(files.begin(), files.end(), [](const FileChange &a, const FileChange &b) { return a.changed > b.changed; });
    for (const FileChange &file : std::as_const(files)) {
        const QString folder = file.path.section(u'/', 0, 0);
        if (folder != file.path && counts[folder]++ == 0 && folders.size() < maxFolders) {
            folders.append(folder);
        }
    }
    if (!now.isEmpty() && !folders.contains(now)) {
        folders.prepend(now);
    }

    auto *choices = new QActionGroup(menu);
    auto add = [&](const QString &text, const QString &folder) {
        connect(addMenuChoice(choices, text, folder == now), &QAction::triggered, this, [this, folder, guarded = QPointer<Repo>(repo)]() {
            if (guarded) {
                setFolder(guarded, folder);
            }
        });
    };
    add(tr("All Folders"), QString());
    for (const QString &folder : std::as_const(folders)) {
        const int count = counts.value(folder);
        add(QString(folder).replace(u'&', "&&"_L1) + (count > 0 ? u'\t' + QString::number(count) : QString()), folder);
    }
    menu->addActions(choices->actions());
}

void Viewer::showBaseMenu(Repo *shown, const QList<Branch> &branches)
{
    constexpr int maxBranches = 25;
    const QPointer<Repo> repo = shown;
    const Compare now = repo->compare();
    auto choose = [this, repo](const Compare &compare) {
        if (repo) {
            repo->setCompare(compare);
            updateHeader();
            emit compareChanged();
        }
    };
    auto *menu = new QMenu(this);
    menu->setObjectName(u"bases"_s);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    auto *choices = new QActionGroup(menu);
    auto add = [&](const QString &text, const Compare &compare, const QString &tip = QString()) {
        QAction *action = addMenuChoice(choices, text, compare == now || (!compare.wholeBranch && !now.wholeBranch));
        action->setToolTip(tip);
        connect(action, &QAction::triggered, this, [choose, compare]() { choose(compare); });
        menu->addAction(action);
    };
    auto with = [&now](bool wholeBranch, const QString &base) {
        Compare compare = now;
        compare.wholeBranch = wholeBranch;
        compare.base = base;
        return compare;
    };
    const QString branch = repo->state().branch;
    addMenuTitle(menu, tr("Compare %1 With").arg(branch));
    add(tr("Its Last Commit"), with(false, now.base), tr("Only what is not committed"));
    add(tr("The Branch That It Came From"), with(true, QString()), tr("Everything since then, also what is committed. It is found automatically"));
    addMenuTitle(menu, tr("Another Branch"));
    int count = 0;
    for (const Branch &other : branches) {
        if (other.name != branch && count++ < maxBranches) {
            add(QString(other.name).replace(u'&', "&&"_L1) + u'\t' + ageText(other.changed), with(true, other.name));
        }
    }
    menu->addAction(tr("Other…"), this, [this, repo, with, choose]() {
        bool ok = false;
        const QString base = QInputDialog::getText(this, tr("Compare With"), tr("Branch, tag or commit:"), QLineEdit::Normal,
                                                   repo ? repo->compare().base : QString(), &ok).trimmed();
        if (ok) {
            choose(with(true, base));
        }
    });
    menu->addSeparator();
    QAction *direct = menu->addAction(tr("Also What Is New in the Other One"), this, [now, choose](bool on) {
        Compare compare = now;
        compare.direct = on;
        choose(compare);
    });
    direct->setToolTip(tr("Off: what changed here since the two were the same. On: everything that is different between them now"));
    direct->setCheckable(true);
    direct->setChecked(now.direct);
    direct->setEnabled(now.wholeBranch);
    menu->popup(mBase->mapToGlobal(QPoint(0, mBase->height())));
}
