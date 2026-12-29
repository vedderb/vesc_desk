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
#include "diffview.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace {
constexpr int maxHistory = 100;
}

QIcon colorIcon(const QColor &color)
{
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(4, 4, 24, 24, 6, 6);
    return pixmap;
}

void PathLabel::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setFont(font());
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(text(), Qt::ElideLeft, width()));
}

Viewer::Viewer(QWidget *parent) : QWidget(parent)
{
    mPool.setMaxThreadCount(1);
    mPool.setExpiryTimeout(5000);

    mTabBar = new QTabBar;
    mTabBar->setDocumentMode(true);
    mTabBar->setExpanding(false);
    mTabBar->setMovable(true);
    mTabBar->setTabsClosable(true);
    mTabBar->setElideMode(Qt::ElideMiddle);
    mTabBar->setDrawBase(false);
    mTabBar->setFocusPolicy(Qt::NoFocus);
    mTabBar->setContextMenuPolicy(Qt::CustomContextMenu);
    mTabBar->hide();

    auto makeArrow = [](Qt::ArrowType arrow, const QString &tip) {
        auto *button = new QToolButton;
        button->setArrowType(arrow);
        button->setAutoRaise(true);
        button->setToolTip(tip);
        return button;
    };
    mBack = makeArrow(Qt::LeftArrow, tr("Back (Alt+Left)"));
    mForward = makeArrow(Qt::RightArrow, tr("Forward (Alt+Right)"));

    mTitle = new PathLabel;
    QFont bold = mTitle->font();
    bold.setBold(true);
    mTitle->setFont(bold);
    mTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mPlace = new QLabel;
    mPlace->setObjectName(u"place"_s);
    mPlace->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mPlace->setTextFormat(Qt::PlainText);

    mColor = new QLabel;
    mWholeFile = new QCheckBox(tr("Whole File"));
    mWholeFile->setToolTip(tr("The file as it is and not only its changes, with a green line at what is new or changed (Ctrl+D)"));
    mWholeFile->setFocusPolicy(Qt::NoFocus);
    mCompare = new QComboBox;
    mCompare->addItems({tr("Uncommitted Changes"), tr("Whole Branch")});
    mCompare->setToolTip(tr("Whole Branch also has what was committed since the branch left its base"));
    mCompare->setFocusPolicy(Qt::NoFocus);
    mBase = new QPushButton;
    mBase->setToolTip(tr("The branch that this one is compared with"));
    mBase->setFocusPolicy(Qt::NoFocus);
    mView = new DiffView;
    mView->setAcceptDrops(false); // They go to the window

    mFindBar = new QWidget;
    auto *findLayout = new QHBoxLayout(mFindBar);
    findLayout->setContentsMargins(6, 4, 6, 4);
    mFindText = new QLineEdit;
    mFindText->setPlaceholderText(tr("Find"));
    mFindText->setClearButtonEnabled(true);
    auto *previous = makeArrow(Qt::UpArrow, tr("Previous (Shift+Enter)"));
    auto *next = makeArrow(Qt::DownArrow, tr("Next (Enter)"));
    findLayout->addWidget(mFindText);
    findLayout->addWidget(previous);
    findLayout->addWidget(next);
    mFindBar->hide();

    auto *placeBar = new QHBoxLayout;
    placeBar->setContentsMargins(10, 0, 6, 5);
    placeBar->addWidget(mColor);
    placeBar->addWidget(mPlace, 1);
    auto *ask = new QPushButton(tr("Ask an Agent…"));
    ask->setToolTip(tr("Write what you want and send it with what is open or selected (Ctrl+Return)"));
    ask->setFocusPolicy(Qt::NoFocus);
    placeBar->addWidget(ask);
    connect(ask, &QPushButton::clicked, this, &Viewer::askClicked);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 5, 6, 3);
    bar->setSpacing(4);
    bar->addWidget(mBack);
    bar->addWidget(mForward);
    bar->addWidget(mTitle, 1);
    bar->addSpacing(8);
    bar->addWidget(mWholeFile);
    bar->addSpacing(8);
    bar->addWidget(mCompare);
    bar->addWidget(mBase);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(mTabBar);
    layout->addLayout(bar);
    layout->addLayout(placeBar);
    layout->addWidget(mView, 1);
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
        menu->addAction(tr("Close"), this, [this, index]() { closeTab(index); });
        menu->addAction(tr("Close Others"), this, [this, location]() {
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
    connect(mView, &DiffView::backPressed, this, &Viewer::goBack);
    connect(mView, &DiffView::forwardPressed, this, &Viewer::goForward);
    connect(mView, &DiffView::userMoved, this, &Viewer::userMoved);
    connect(mWholeFile, &QCheckBox::clicked, this, &Viewer::toggleWholeFile);
    connect(mCompare, &QComboBox::activated, this, [this](int index) {
        if (Repo *repo = current().repo) {
            repo->setCompare(index == 1, repo->wantedBase());
            updateHeader();
            emit compareChanged();
        }
    });
    connect(mBase, &QPushButton::clicked, this, &Viewer::showBases);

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
        mView->clearDiff(tr("Reading…"));
        mTargetInView = -1;
    });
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
    emit historyChanged();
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
    emit historyChanged();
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
        emit historyChanged();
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
        emit historyChanged();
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
    QColor weak = palette().color(QPalette::WindowText);
    weak.setAlphaF(0.65f);
    for (int i = 0; i < mTabs.size(); i++) {
        const Location &location = mTabs[i].location;
        int level = 0;
        for (int j = 0; j < mTabs.size(); j++) {
            for (; i != j && level < 2 && name(mTabs[j].location, level) == name(location, level); level++) {}
        }
        mTabBar->setTabText(i, name(location, level).replace(u'&', "&&"_L1));
        mTabBar->setTabIcon(i, colorIcon(location.repo->color()));
        mTabBar->setTabTextColor(i, mTabs[i].kept ? QColor() : weak);
        mTabBar->setTabToolTip(i, (location.path.isEmpty() ? tr("All changes") : location.path) + u'\n'
                               + location.repo->place()
                               + (mTabs[i].kept ? QString() : u'\n' + tr("Double-click to keep it open")));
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
    for (QWidget *widget : std::initializer_list<QWidget *>{mBack, mForward, mPlace, mColor}) {
        widget->setVisible(repo);
    }
    mBack->setEnabled(canGoBack());
    mForward->setEnabled(canGoForward());
    mWholeFile->setVisible(repo && !location.path.isEmpty());
    mWholeFile->setChecked(location.wholeFile);
    mCompare->setVisible(live && !location.wholeFile);
    mBase->setVisible(live && !location.wholeFile && repo->wholeBranch());
    if (!repo) {
        mTitle->setText(tr("Select a repository or a file to see its changes"));
        return;
    }

    mTitle->setText(location.path.isEmpty() ? (live ? tr("All changes in %1").arg(repo->name()) : tr("Commit")) : location.path);
    mTitle->setToolTip(QDir::toNativeSeparators(repo->path() + (location.path.isEmpty() ? QString() : u'/' + location.path)));
    mPlace->setText(repo->place() + (live ? QString() : u" · commit "_s + location.commit.left(12)));
    mPlace->setToolTip(QDir::toNativeSeparators(repo->path()));
    mColor->setPixmap(colorIcon(repo->color()).pixmap(mPlace->sizeHint().height()));

    mCompare->setCurrentIndex(repo->wholeBranch() ? 1 : 0);
    const QString base = !repo->wantedBase().isEmpty() ? repo->wantedBase() : repo->state().base;
    mBase->setText(base.isEmpty() ? tr("Select Base…") : tr("Since %1").arg(base));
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
        if (location.firstLine == 0 && line > 0) {
            mTabs[mCurrent].location = location;
            open(location);
            mScrollToFile = u"line %1"_s.arg(line);
        } else {
            open(location);
        }
    }
    updateHeader();
}

void Viewer::startFind()
{
    const QString selected = mView->textCursor().selectedText();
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
    const QTextDocument::FindFlags flags = backward ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    if (!mView->find(text, flags)) {
        // Go on from the other end
        const QTextCursor before = mView->textCursor();
        mView->moveCursor(backward ? QTextCursor::End : QTextCursor::Start);
        if (!mView->find(text, flags)) {
            mView->setTextCursor(before);
            mFindText->setStyleSheet(u"color: #e05050"_s);
            return;
        }
    }
    mFindText->setStyleSheet(QString());
}

void Viewer::scrollToChange(const QString &path)
{
    if (current().path.isEmpty() && mTargetInView != mTarget) {
        mScrollToFile = path;
    } else {
        mScrollToChange = mRunning;
    }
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
        if (location.path.isEmpty() || location.wholeFile || repo->state().against != mShownAgainst
                || mShownFile != (file ? *file : FileChange())) {
            startDiff();
        }
    }
}

void Viewer::load()
{
    mTarget++;
    mScrollToChange = false;
    mScrollToFile.clear();
    updateHeader();
    if (current().repo) {
        startDiff();
        mSlow.start();
    } else {
        mSlow.stop();
        mView->clearDiff(QString());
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
    request.file = location.path;
    request.wholeFile = location.wholeFile;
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
            mView->setDiff(diff);
        } else {
            line = mView->updateDiff(diff);
        }
        mTargetInView = target;
        if (diff.lines.isEmpty()) {
            const QString error = location.repo->state().error;
            mView->clearDiff(!diff.error.isEmpty() ? diff.error : !error.isEmpty() ? error
                             : location.path.isEmpty() ? tr("No changes")
                                                       : tr("No changes. Whole File shows what is in it."));
        } else if (mScrollToFile.startsWith("line "_L1)) {
            const int number = mScrollToFile.mid(5).toInt();
            for (int i = 0; i < mView->lines().size(); i++) {
                if (mView->lines()[i].newNumber >= number) {
                    mView->verticalScrollBar()->setValue(i);
                    break;
                }
            }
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
        mScrollToChange = mScrollToChange && again;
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
        const QStringList branches = listBranches(path);
        QMetaObject::invokeMethod(this, [this, repo, branches]() {
            if (!repo) {
                return;
            }
            auto choose = [this, repo](const QString &base) {
                if (repo) {
                    repo->setCompare(true, base);
                    updateHeader();
                    emit compareChanged();
                }
            };
            auto *menu = new QMenu(this);
            menu->setObjectName(u"bases"_s);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            auto addBase = [&](const QString &text, const QString &base) {
                QAction *action = menu->addAction(text, this, [choose, base]() { choose(base); });
                action->setCheckable(true);
                action->setChecked(repo->wantedBase() == base);
            };
            addBase(tr("Find Automatically"), QString());
            menu->addSeparator();
            for (const QString &branch : branches.first(std::min<qsizetype>(branches.size(), 25))) {
                if (branch != repo->state().branch) {
                    addBase(QString(branch).replace(u'&', "&&"_L1), branch);
                }
            }
            menu->addSeparator();
            menu->addAction(tr("Other…"), this, [this, repo, choose]() {
                bool ok = false;
                const QString base = QInputDialog::getText(this, tr("Base"), tr("Branch, tag or commit:"),
                                                           QLineEdit::Normal, repo ? repo->wantedBase() : QString(), &ok);
                if (ok) {
                    choose(base.trimmed());
                }
            });
            menu->popup(mBase->mapToGlobal(QPoint(0, mBase->height())));
        }, Qt::QueuedConnection);
    });
}
