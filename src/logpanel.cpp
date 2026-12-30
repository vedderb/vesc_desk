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

#include "logpanel.h"
#include "actionlog.h"
#include "commitdialog.h"
#include "dialogs.h"
#include "repobox.h"
#include "repomodel.h"
#include "symbols.h"
#include "theme.h"
#include <QDir>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

LogPanel::LogPanel(const RepoModel *model, QWidget *parent) : QWidget(parent), mRepoModel(model)
{
    mPool.setMaxThreadCount(1);
    mPool.setExpiryTimeout(5000);
    mRepos = new RepoBox(mRepoModel, false);
    mRepos->setToolTip(tr("The repository to list the history of"));
    mBranchBox = new QComboBox;
    mBranchBox->setFocusPolicy(Qt::TabFocus);
    mBranchBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    mBranchBox->setMaxVisibleItems(25);
    mBranchBox->setToolTip(tr("The branch to list the history of. The first one is checked out, and nothing is checked out by choosing another one."));
    mFilter = new QLineEdit;
    mFilter->setClearButtonEnabled(true);
    mFilter->setPlaceholderText(tr("Message, author, hash, branch or tag"));
    mFilter->setToolTip(tr("Only lists the commits that have all of these words. They can be parts of words, in any order."));
    mFilter->installEventFilter(this);
    mSummary = new QLabel;
    mSummary->setObjectName(u"hint"_s);
    mSummary->setTextFormat(Qt::PlainText);

    mOnly = new QWidget;
    mOnly->setObjectName(u"onlyFolders"_s);
    mOnly->setAttribute(Qt::WA_StyledBackground);
    mOnlyText = new QLabel;
    mOnlyText->setTextFormat(Qt::PlainText);
    mOnlyText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *all = new QToolButton;
    all->setIcon(symbolIcon(u"close"_s));
    all->setAutoRaise(true);
    all->setFocusPolicy(Qt::TabFocus);
    all->setToolTip(tr("The history of the whole repository again"));
    all->setAccessibleName(tr("The Whole Repository"));
    auto *onlyLayout = new QHBoxLayout(mOnly);
    onlyLayout->setContentsMargins(6, 1, 2, 1);
    onlyLayout->addWidget(mOnlyText, 1);
    onlyLayout->addWidget(all);
    mOnly->hide();

    mTree = new RepoTree;
    mTree->setModel(&mModel);
    mDelegate = new LogDelegate(mTree);
    mTree->setItemDelegate(mDelegate);
    mTree->setHeaderHidden(true);
    mTree->setIndentation(12);
    mTree->setUniformRowHeights(true); // There can be thousands of them
    mTree->setFrameShape(QFrame::NoFrame);
    mTree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    mTree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mTree->setContextMenuPolicy(Qt::CustomContextMenu);
    mTree->setExpandsOnDoubleClick(false); // That keeps it open, as in the other lists
    setFocusProxy(mTree);
    mMessageButton = new QToolButton(mTree->viewport());
    mMessageButton->setObjectName(u"rowButton"_s);
    mMessageButton->setIcon(symbolIcon(u"page"_s));
    mMessageButton->setAutoRaise(true);
    mMessageButton->setFocusPolicy(Qt::NoFocus);
    mMessageButton->setCursor(Qt::ArrowCursor);
    mMessageButton->setToolTip(tr("Show the whole message"));
    mMessageButton->setAccessibleName(tr("Show Message"));
    mMessageButton->hide();
    mMessageButton->installEventFilter(this);
    mTree->viewport()->installEventFilter(this);
    mPlaceTimer.setSingleShot(true);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *boxes = new QHBoxLayout;
    boxes->setContentsMargins(4, 0, 4, 3);
    boxes->setSpacing(4);
    boxes->addWidget(mRepos, 1);
    boxes->addWidget(mBranchBox, 1);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(4, 0, 6, 3);
    bar->setSpacing(8);
    bar->addWidget(mFilter, 1);
    bar->addWidget(mSummary);
    layout->addLayout(boxes);
    layout->addLayout(bar);
    layout->addWidget(mOnly);
    layout->addWidget(mTree, 1);

    connect(mRepos, &RepoBox::chosen, this, &LogPanel::setRepo);
    connect(mBranchBox, &QComboBox::activated, this, [this](int index) {
        mWanted.branches = LogRequest::Branches(mBranchBox->itemData(index).toInt());
        mWanted.branch = mWanted.branches == LogRequest::One ? mBranchBox->itemText(index) : QString();
        mTree->scrollToTop();
        readOther();
        emit changed();
    });
    connect(mFilter, &QLineEdit::textChanged, this, [this](const QString &text) {
        const QScopedValueRollback updating(mUpdating, true);
        mModel.setFilter(text);
        updateSummary();
        markCurrent();
        emit changed();
    });
    connect(all, &QToolButton::clicked, this, [this]() { showOnly(mRepo, QString(), false); });
    connect(&mModel, &LogModel::filesWanted, this, &LogPanel::readFiles);
    connect(mTree->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this](const QItemSelection &selected) {
        const QModelIndex index = selected.indexes().value(0);
        if (!mUpdating && index.isValid() && mRepo) {
            ActionLog::add(u"commit"_s, {{u"repository"_s, mRepo->path()}, {u"commit"_s, mModel.entry(index)->hash}, {u"filter"_s, mFilter->text()}});
            emit opened(locationOf(index), false);
            if (mMessage) {
                showMessage(mModel.entry(index)->hash);
            }
        }
    });
    connect(mTree, &QTreeView::clicked, this, [this](const QModelIndex &index) {
        if (const Location location = locationOf(index); !location.isSameFile(mCurrent)) { // It is marked, but something else is shown
            emit opened(location, false);
        }
    });
    connect(mMessageButton, &QToolButton::clicked, this, [this]() {
        if (const Log::Entry *entry = mModel.entry(mUnderMouse.isValid() ? QModelIndex(mUnderMouse) : mTree->currentIndex())) {
            showMessage(entry->hash);
        }
    });
    // When the rows have their places
    connect(&mPlaceTimer, &QTimer::timeout, this, &LogPanel::placeButton);
    const auto placeSoon = [this]() { mPlaceTimer.start(0); };
    connect(&mModel, &QAbstractItemModel::modelReset, this, placeSoon);
    connect(&mModel, &QAbstractItemModel::rowsInserted, this, placeSoon);
    connect(mTree, &QTreeView::expanded, this, placeSoon);
    connect(mTree, &QTreeView::collapsed, this, placeSoon);
    connect(mTree->selectionModel(), &QItemSelectionModel::selectionChanged, this, placeSoon);
    connect(mTree->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        if (mUnderMouse.isValid()) {
            setUnderMouse(mTree->viewport()->mapFromGlobal(QCursor::pos()));
        }
        placeButton();
    });
    connect(mTree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) { emit opened(locationOf(index), true); });
    connect(mTree, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
        if (const QModelIndex index = mTree->indexAt(pos); index.isValid()) {
            emit menuWanted(mModel.entry(index)->hash, locationOf(index).path, mTree->viewport()->mapToGlobal(pos));
        }
    });
}

LogPanel::~LogPanel()
{
    *mClosed = true;
    if (mCancel) {
        *mCancel = true;
    }
    mPool.waitForDone();
}

void LogPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    read(); // Not while nobody sees it
}

bool LogPanel::eventFilter(QObject *object, QEvent *event)
{
    if (object == mTree->viewport() || object == mMessageButton) {
        if (event->type() == QEvent::MouseMove && object == mTree->viewport()) {
            setUnderMouse(static_cast<QMouseEvent *>(event)->pos());
        } else if (event->type() == QEvent::Leave) {
            setUnderMouse(mTree->viewport()->mapFromGlobal(QCursor::pos())); // It can be on the button now
        } else if (event->type() == QEvent::Resize && object == mTree->viewport()) {
            mPlaceTimer.start(0);
        }
        return QWidget::eventFilter(object, event);
    }
    // Down goes from the filter to the list
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Down && mModel.rowCount() > 0) {
        mTree->setFocus();
        if (!mTree->currentIndex().isValid()) {
            mTree->setCurrentIndex(mModel.index(0, 0));
        }
        return true;
    }
    return QWidget::eventFilter(object, event);
}

// ---- The whole message ----

void LogPanel::setUnderMouse(const QPoint &pos)
{
    const QModelIndex index = mTree->viewport()->rect().contains(pos) ? mTree->indexAt(pos) : QModelIndex();
    if (index != mUnderMouse) {
        mUnderMouse = index;
        placeButton();
    }
}

void LogPanel::placeButton()
{
    const auto commitOf = [](const QModelIndex &index) { return index.parent().isValid() ? index.parent() : index; };
    const QModelIndex index = commitOf(mUnderMouse.isValid() ? QModelIndex(mUnderMouse) : mTree->currentIndex());
    const QRect row = mTree->visualRect(index);
    mDelegate->setButton(index);
    if (row.isValid()) {
        mMessageButton->setGeometry(LogDelegate::buttonRect(row, mTree->fontMetrics()));
    }
    mMessageButton->setVisible(row.isValid());
    mTree->viewport()->update();
}

void LogPanel::showMessage(const QString &hash)
{
    const Log::Entry *entry = mModel.entry(mModel.find(hash));
    if (!entry || !mRepo) {
        return;
    }
    mMessageHash = hash;
    const Commit known{entry->hash, entry->subject, {}, entry->author, entry->time};
    const QString names = (entry->branches + entry->remotes + entry->tags).join(u", "_s);
    mPool.start([this, source = mRepo->source(), path = mRepo->path(), repo = mRepo->name(), hash, known, names, closed = mClosed]() {
        const Commit commit = source->message(path, hash, closed);
        QMetaObject::invokeMethod(this, [this, hash, commit, known, names, repo]() {
            if (hash != mMessageHash) {
                return; // Another one was chosen
            }
            const bool isNew = !mMessage;
            if (isNew) {
                mMessage = new CommitDialog(this);
                mMessage->setAttribute(Qt::WA_DeleteOnClose);
            }
            mMessage->setCommit(commit.hash.isEmpty() ? known : commit, names, repo); // An older version on another computer has no answer
            if (isNew) {
                mMessage->show();
            }
        }, Qt::QueuedConnection);
    });
}

// ---- What is listed ----

void LogPanel::updateRepos()
{
    const QList<Repo *> &repos = mRepoModel->repos();
    if (!repos.contains(mRepo)) {
        setRepo(repos.value(0));
    }
    mRepos->updateRepos(mRepo);
}

void LogPanel::setRepo(Repo *repo)
{
    if (repo != mRepo || !repo) {
        showOnly(repo, QString(), false);
    }
}

void LogPanel::showOnly(Repo *repo, const QString &path, bool isFile)
{
    if (!isVisible()) {
        mWanted.branches = LogRequest::CheckedOut; // From another list, which is for what is checked out
        mWanted.branch.clear();
    }
    if (repo != mRepo || !repo) {
        mRepo = repo;
        mWanted = LogRequest();
        mBranches.clear();
        const QScopedValueRollback updating(mUpdating, true);
        mModel.setEntries({}, false, false);
        mModel.forgetFiles();
        mKey.clear();
        mError.clear();
        mIsAll = true;
        mRepos->setRepo(repo);
    }
    mWanted.only = path;
    mWanted.isFile = isFile;
    if (!path.isEmpty()) {
        mFilter->clear();
    }
    updateBranches();
    updateOnly();
    updateSummary();
    mTree->scrollToTop();
    readOther();
    emit changed();
}

void LogPanel::updateOnly()
{
    mOnlyText->setText(tr("Only %1").arg(mWanted.only.isEmpty() ? QString() : mWanted.only));
    mOnlyText->setToolTip(plainTip(mWanted.isFile ? tr("The commits that changed %1, also while it had another name").arg(mWanted.only)
                                                  : tr("The commits that changed something in %1").arg(mWanted.only)));
    mOnly->setVisible(!mWanted.only.isEmpty());
}

void LogPanel::updateBranches()
{
    QList<std::pair<QString, LogRequest::Branches>> branches;
    if (mRepo) {
        branches = {{mRepo->state().branch, LogRequest::CheckedOut}, {tr("All Branches"), LogRequest::All}};
    }
    const bool isOne = mWanted.branches == LogRequest::One;
    int current = mRepo && !isOne ? int(mWanted.branches) : -1;
    const auto add = [&](const QString &name) {
        current = isOne && name == mWanted.branch ? int(branches.size()) : current;
        branches.append({name, LogRequest::One});
    };
    for (const Branch &branch : std::as_const(mBranches)) {
        if (branch.name != branches[0].first) {
            add(branch.name);
        }
    }
    if (mRepo && isOne && current < 0) { // They were not read yet, or it is gone
        add(mWanted.branch);
    }

    const QSignalBlocker blocker(mBranchBox);
    bool isSame = mBranchBox->count() == branches.size();
    for (int i = 0; i < branches.size() && isSame; i++) {
        isSame = mBranchBox->itemText(i) == branches[i].first && mBranchBox->itemData(i).toInt() == branches[i].second;
    }
    if (!isSame) { // Or the user can have the list open
        mBranchBox->clear();
        for (const auto &[name, which] : std::as_const(branches)) {
            mBranchBox->addItem(name, which);
        }
    }
    mBranchBox->setCurrentIndex(current);
}

void LogPanel::updateSummary()
{
    const int listed = mModel.rowCount(), all = mModel.entryCount();
    const auto number = [](int value) { return QLocale().toString(value); };
    mSummary->setText(!mError.isEmpty() ? tr("Could not be read") : mKey.isEmpty() ? tr("Reading…") : listed != all ? tr("%1 of %2").arg(number(listed), number(all))
                      : !mIsAll ? tr("The latest %1").arg(number(all)) : all == 1 ? tr("1 commit") : tr("%1 commits").arg(number(all)));
    mSummary->setToolTip(mIsAll ? plainTip(mError) : tr("Older commits are not listed. Choose the log of a file or folder to find them."));
}

LogRequest LogPanel::request() const
{
    LogRequest request = mWanted;
    if (request.only.isEmpty() && mRepo) {
        request.only = mRepo->compare().folder;
    }
    return request;
}

void LogPanel::repoUpdated(const Repo *repo)
{
    mRepos->repoUpdated(repo);
    if (repo == mRepo) {
        if (mBranchBox->itemText(0) != repo->state().branch) {
            updateBranches();
        }
        read();
    }
}

void LogPanel::readOther()
{
    if (mReading) {
        *mCancel = true;
    }
    read();
}

void LogPanel::read()
{
    if (!mRepo || !mRepo->hasState() || !isVisible()) {
        return;
    } else if (mReading) {
        mAgain = true;
        return;
    }
    mReading = true;
    const LogRequest wanted = request();
    if (wanted != mShown) {
        mKey.clear();
    }
    mCancel = std::make_shared<std::atomic_bool>(false);
    mPool.start([this, repo = mRepo, source = mRepo->source(), path = mRepo->path(), wanted, known = mKey, cancel = mCancel]() {
        const Log log = source->log(path, wanted, known, cancel);
        const QList<Branch> branches = log.isSame ? QList<Branch>() : source->branches(path, cancel);
        QMetaObject::invokeMethod(this, [this, repo, wanted, log, branches, cancel]() {
            mReading = false;
            const bool isWanted = !*cancel && repo && repo == mRepo && wanted == request();
            if (isWanted && !log.isSame) {
                mBranches = branches;
                updateBranches();
                fill(wanted, log);
            }
            if (std::exchange(mAgain, false) || !isWanted) {
                read();
            }
        }, Qt::QueuedConnection);
    });
}

template<typename Change> void LogPanel::keepPlace(Change change)
{
    const QScopedValueRollback updating(mUpdating, true);
    const QModelIndex top = mTree->indexAt(QPoint(0, 0));
    const QString topHash = top.isValid() && mTree->verticalScrollBar()->value() > 0 ? mModel.entry(top)->hash : QString();
    const int before = mTree->visualRect(top.parent().isValid() ? top.parent() : top).top();
    QStringList open;
    for (int row = 0; row < mModel.rowCount(); row++) {
        if (const QModelIndex index = mModel.index(row, 0); mTree->isExpanded(index)) {
            open.append(mModel.entry(index)->hash);
        }
    }
    change();
    for (const QString &hash : std::as_const(open)) {
        if (const QModelIndex index = mModel.find(hash); index.isValid()) {
            mTree->setExpanded(index, true);
        }
    }
    mTree->setAutoScroll(false);
    markCurrent();
    mTree->setAutoScroll(true);
    if (const QModelIndex index = mModel.find(topHash); index.isValid()) {
        mTree->scrollTo(index, QAbstractItemView::PositionAtTop);
        mTree->verticalScrollBar()->setValue(mTree->verticalScrollBar()->value() - before);
    }
}

void LogPanel::fill(const LogRequest &wanted, const Log &log)
{
    const bool isOther = wanted.only != mShown.only;
    mShown = wanted;
    mKey = log.error.isEmpty() ? log.key : QByteArray("error");
    mIsAll = log.isAll;
    mError = log.error;
    keepPlace([&]() {
        if (isOther) {
            mModel.forgetFiles();
        }
        mModel.setEntries(log.entries, mShown.only.isEmpty(), !mShown.isFile);
    });
    updateSummary();
}

void LogPanel::readFiles(const QString &hash)
{
    if (!mRepo) {
        return;
    }
    mPool.start([this, repo = mRepo, source = mRepo->source(), path = mRepo->path(), hash, only = mShown.only, closed = mClosed]() {
        const QList<FileChange> files = source->commitFiles(path, hash, only, closed);
        QMetaObject::invokeMethod(this, [this, repo, hash, files, only]() {
            if (repo && repo == mRepo && only == mShown.only) {
                mModel.setFiles(hash, files);
                markCurrent(); // It can be one of them
                mTree->viewport()->update();
            }
        }, Qt::QueuedConnection);
    });
}

// ---- What is shown ----

Location LogPanel::locationOf(const QModelIndex &index) const
{
    const Log::Entry *entry = mModel.entry(index);
    if (!entry) {
        return {};
    }
    const FileChange *file = mModel.file(index);
    return {mRepo, file ? file->path : mShown.isFile && !entry->files.isEmpty() ? entry->files.first().path : QString(), false, entry->hash};
}

void LogPanel::setCurrent(const Location &location)
{
    mCurrent = location;
    markCurrent();
}

void LogPanel::markCurrent()
{
    const QModelIndex index = mCurrent.repo == mRepo ? mModel.find(mCurrent.commit, mCurrent.path) : QModelIndex();
    if (index != mTree->currentIndex() || !mTree->selectionModel()->isSelected(index)) {
        const QScopedValueRollback updating(mUpdating, true);
        if (index.isValid()) {
            mTree->setCurrentIndex(index);
        } else {
            mTree->selectionModel()->clear();
        }
    }
}

void LogPanel::load(QSettings &settings)
{
    settings.beginGroup("log"_L1);
    const QString path = settings.value("repository"_L1).toString();
    LogRequest wanted;
    wanted.branches = LogRequest::Branches(qBound(0, settings.value("branches"_L1).toInt(), int(LogRequest::One)));
    wanted.branch = settings.value("branch"_L1).toString();
    wanted.only = settings.value("only"_L1).toString();
    wanted.isFile = settings.value("isFile"_L1).toBool();
    const QString filter = settings.value("filter"_L1).toString();
    settings.endGroup();
    for (Repo *repo : mRepoModel->repos()) {
        if (repo->path() == path && (repo != mRepo || wanted != mWanted)) {
            setRepo(repo);
            mWanted = wanted;
            updateBranches();
            updateOnly();
            read();
        }
    }
    if (filter != mFilter->text()) {
        mFilter->setText(filter);
    }
}

void LogPanel::save(QSettings &settings) const
{
    settings.beginGroup("log"_L1);
    settings.setValue("repository"_L1, mRepo ? mRepo->path() : QString());
    settings.setValue("branches"_L1, int(mWanted.branches));
    settings.setValue("branch"_L1, mWanted.branch);
    settings.setValue("only"_L1, mWanted.only);
    settings.setValue("isFile"_L1, mWanted.isFile);
    settings.setValue("filter"_L1, mFilter->text());
    settings.endGroup();
}

// ---- Rows ----

QRect LogDelegate::buttonRect(const QRect &row, const QFontMetrics &metrics)
{
    const int age = metrics.horizontalAdvance(u"000 min"_s); // As in RowPainter
    return {row.right() - rowMargin - age - row.height(), row.top(), row.height(), row.height()};
}

QSize LogDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    return QSize(200, option.fontMetrics.height() + 5);
}

static QColor lineColor(int column)
{
    static constexpr int which[] = {12, 10, 11, 13, 14, 9}; // Not black and white
    return colors().terminal[which[column % std::size(which)]];
}

// The lines join those of the rows above and below. Those that go on after the commit also go by the files in it.
static void drawLines(RowPainter &row, const LogLines &lines, const QRect &all, bool isFile)
{
    constexpr int mostColumns = 8; // More would leave no room for the text
    const double step = row.metrics.height() * 0.6, middle = all.center().y() + 0.5, dot = row.metrics.height() / 4.5;
    const auto at = [&](int column) { return row.rect.left() + step * (column + 0.5); };
    int columns = lines.column + 1;
    row.painter->setRenderHint(QPainter::Antialiasing);
    row.painter->setBrush(Qt::NoBrush);
    const QRectF clip(row.rect.left(), all.top(), step * mostColumns, all.height());
    row.painter->save();
    row.painter->setClipRect(clip, Qt::IntersectClip);
    const auto draw = [&](quint64 which, auto pathOf) {
        for (int column = 0; column < LogLines::most; column++) {
            if (which & (quint64(1) << column)) {
                columns = std::max(columns, column + 1);
                row.painter->setPen(QPen(lineColor(column), row.metrics.height() / 11.0));
                row.painter->drawPath(pathOf(at(column)));
            }
        }
    };
    const double x = at(lines.column), top = all.top(), bottom = all.bottom() + 1;
    draw(isFile ? lines.past | lines.down : lines.past, [&](double from) {
        QPainterPath path(QPointF(from, top));
        path.lineTo(from, bottom);
        return path;
    });
    if (!isFile) {
        draw(lines.up, [&](double from) {
            QPainterPath path(QPointF(from, top));
            path.cubicTo(from, middle, x, top, x, middle);
            return path;
        });
        draw(lines.down, [&](double to) {
            QPainterPath path(QPointF(x, middle));
            path.cubicTo(x, bottom, to, middle, to, bottom);
            return path;
        });
        row.painter->setPen(Qt::NoPen);
        row.painter->setBrush(lineColor(lines.column));
        row.painter->drawEllipse(QPointF(x, middle), dot, dot);
    }
    row.painter->restore();
    row.rect.setLeft(row.rect.left() + int(step * std::min(columns, mostColumns)) + row.space);
}

// The names of branches and tags, in frames
static void drawNames(RowPainter &row, const Log::Entry &entry)
{
    struct Name {
        QString text;
        QColor color;
    };
    QList<Name> names;
    for (const QString &branch : entry.branches) {
        names.append({branch, colors().info});
    }
    for (const QString &tag : entry.tags) {
        names.append({tag, colors().accentText});
    }
    for (const QString &remote : entry.remotes) {
        if (!entry.branches.contains(remote.section(u'/', 1))) { // It is where the branch here is
            names.append({remote, colors().muted});
        }
    }
    const int most = row.rect.left() + row.rect.width() / 2;
    for (qsizetype i = 0; i < names.size(); i++) {
        const bool isLast = i > 0 && row.rect.left() > most - row.metrics.height() * 3;
        const QString text = isLast ? u"+%1"_s.arg(names.size() - i) : row.metrics.elidedText(names[i].text, Qt::ElideMiddle, most - row.rect.left());
        const QColor color = isLast ? colors().muted : names[i].color;
        const QRectF frame(row.rect.left() + 0.5, row.rect.center().y() - row.metrics.height() / 2 + 0.5, row.metrics.horizontalAdvance(text) + 2 * row.space + 2,
                           row.metrics.height());
        row.painter->setRenderHint(QPainter::Antialiasing);
        row.painter->setPen(color);
        row.painter->setBrush(Qt::NoBrush);
        row.painter->drawRoundedRect(frame, 4, 4);
        row.painter->setFont(row.font);
        row.painter->drawText(frame, Qt::AlignCenter, text);
        row.rect.setLeft(int(frame.right()) + row.space + 1);
        if (isLast) {
            break;
        }
    }
    row.rect.setLeft(row.rect.left() + (names.isEmpty() ? 0 : row.space));
}

void LogDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const auto *model = static_cast<const LogModel *>(index.model());
    const Colors &c = colors();
    const bool selected = option.state & QStyle::State_Selected;
    RowPainter row(painter, option);
    if (const FileChange *file = model->file(index)) {
        row.drawRight(QString(), c.muted, row.ageWidth());
        if (const LogLines *lines = model->lines(index.parent())) {
            row.rect.setLeft(row.rect.left() - static_cast<const QTreeView *>(option.widget)->indentation());
            drawLines(row, *lines, option.rect, true);
        }
        row.drawFile(*file, false, false, selected);
        return;
    }
    const Log::Entry &entry = *model->entry(index);
    const int wide = 60 * row.metrics.averageCharWidth(), authorWidth = 16 * row.metrics.averageCharWidth();
    row.drawRight(ageText(entry.time), c.muted, row.ageWidth());
    if (index == mButton) {
        row.rect.setRight(buttonRect(option.rect, row.metrics).left());
    }
    if (row.rect.width() > wide) {
        const QRect all = row.rect;
        row.rect.setLeft(all.right() - authorWidth);
        row.drawLeft(entry.author, c.muted, row.font, Qt::ElideRight);
        row.rect = all.adjusted(0, 0, -authorWidth, 0);
    }
    row.rect.setRight(row.rect.right() - 2 * row.space);
    if (const LogLines *lines = model->lines(index)) {
        drawLines(row, *lines, option.rect, false);
    }
    drawNames(row, entry);
    row.drawLeft(entry.subject, selected ? c.title : c.text, row.font, Qt::ElideRight);
}
