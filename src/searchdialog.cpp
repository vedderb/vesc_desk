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

#include "searchdialog.h"
#include "actionlog.h"
#include "repomodel.h"
#include "theme.h"
#include <QKeyEvent>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

constexpr int maxShown = 200;
constexpr int maxPerKind = 60; // From one repository, for files and for commits
constexpr int maxPlaces = 100;
constexpr int typingMs = 120;
constexpr int lookedMs = 1500; // Hits that were shown for so long were looked at
constexpr int maxLogged = 10;

// One line: the repositories as colors, what was found, and at the right where it is
class RowDelegate : public QStyledItemDelegate
{
public:
    explicit RowDelegate(const SearchDialog *dialog) : QStyledItemDelegate(nullptr), mDialog(dialog) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        return {200, option.fontMetrics.height() + 5};
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (index.row() >= mDialog->rows().size()) {
            return;
        }
        const Colors &c = colors();
        const SearchDialog::Row &row = mDialog->rows()[index.row()];
        const SearchHit &hit = row.hit;
        const QFontMetrics metrics(option.font);
        const int space = metrics.horizontalAdvance(u' ');
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        if (option.state & QStyle::State_Selected) {
            painter->fillRect(option.rect, c.accentDim);
            painter->fillRect(QRect(option.rect.topLeft(), QSize(2, option.rect.height())), c.accent);
        } else if (option.state & QStyle::State_MouseOver) {
            painter->fillRect(option.rect, c.card);
        }
        QRect rect = option.rect.adjusted(6, 0, -6, 0);

        const int chip = metrics.height() / 2;
        for (int i = 0; i < row.places.size(); i++) {
            const Repo *repo = mDialog->repos()[row.places[i].repo];
            const QRectF box(rect.left(), rect.center().y() - chip / 2.0 + 0.5, chip, chip);
            painter->setBrush(repo ? repo->color() : c.muted);
            painter->setPen(i == row.chosen && row.places.size() > 1 ? QPen(c.title, 1.5) : QPen(Qt::NoPen));
            painter->drawRoundedRect(box, 2.5, 2.5);
            rect.setLeft(rect.left() + chip + 4);
        }
        rect.setLeft(rect.left() + space);

        const SearchDialog::Row::Place place = row.places[row.chosen];
        const Repo *repo = mDialog->repos()[place.repo];
        QString where = repo ? repo->name() : QString();
        QString before; // The folder of a file or the ID of a commit
        QString text = hit.text;
        int skipped = 0;
        if (hit.kind == SearchHit::Line) {
            where = u"%1:%2  "_s.arg(hit.file).arg(place.line) + where;
        } else if (hit.kind == SearchHit::File) {
            skipped = int(text.lastIndexOf(u'/')) + 1;
            before = text.left(std::max(0, skipped - 1));
            where = (hit.time > 0 ? QObject::tr("changed %1").arg(ageText(hit.time)) + u"  "_s : QString()) + where;
        } else if (hit.kind == SearchHit::Commit) {
            where = hit.commit + u"  "_s + ageText(hit.time) + u"  "_s + where;
        } else {
            where = repo ? repo->state().branch : QString();
        }
        painter->setFont(option.font);
        painter->setPen(c.muted);
        where = metrics.elidedText(where, Qt::ElideLeft, rect.width() / 2);
        painter->drawText(rect, Qt::AlignRight | Qt::AlignVCenter, where);
        rect.setRight(rect.right() - metrics.horizontalAdvance(where) - 3 * space);

        QFont font = option.font;
        if (hit.kind == SearchHit::Line) {
            font.setFamilies({u"Roboto Mono"_s});
            font.setPointSizeF(font.pointSizeF() - 0.5);
        } else {
            font.setWeight(QFont::Medium);
        }
        painter->setClipRect(rect);
        const int end = drawMarked(painter, rect, font, text, hit.positions, skipped, hit.kind == SearchHit::Line ? c.text : c.title);
        if (!before.isEmpty()) {
            rect.setLeft(end + 2 * space);
            drawMarked(painter, rect, option.font, before, hit.positions, 0, c.muted);
        }
        painter->restore();
    }

private:
    // The letters that fit are brighter. Parts with the same color are drawn at once.
    static int drawMarked(QPainter *painter, QRect rect, const QFont &font, const QString &text, const QList<int> &positions,
                          int first, const QColor &color)
    {
        const QFontMetrics metrics(font);
        painter->setFont(font);
        for (int i = first; i < text.size() && rect.left() < rect.right();) {
            const bool marked = positions.contains(i);
            int end = i + 1;
            while (end < text.size() && positions.contains(end) == marked) {
                end++;
            }
            const QString part = text.mid(i, end - i);
            painter->setPen(marked ? colors().accentText : color);
            painter->drawText(rect, Qt::AlignLeft | Qt::AlignVCenter, part);
            rect.setLeft(rect.left() + metrics.horizontalAdvance(part));
            i = end;
        }
        return rect.left();
    }

    const SearchDialog *mDialog;
};

} // namespace

SearchDialog::SearchDialog(const QList<Repo *> &repos, const Repo *current, const QString &text, QWidget *parent)
    : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Search"));
    mText = new QLineEdit(text);
    mText->setPlaceholderText(tr("Files, text and commits in all repositories. Also .cpp or src/ for where, and :120 for a line"));
    mText->setClearButtonEnabled(true);
    mText->setToolTip(tr("Letters can be left out, and the order of the words does not matter"));
    mText->installEventFilter(this);
    mText->selectAll();
    mTabs = new QTabBar;
    mTabs->setDrawBase(false);
    mTabs->setExpanding(false);
    mTabs->setFocusPolicy(Qt::NoFocus);
    mTabs->setIconSize(QSize(10, 10));
    mTabs->setToolTip(tr("Where to search, with how much was found (Tab)"));
    mTabs->addTab(tr("All"));
    mList = new QListWidget;
    mList->setFocusPolicy(Qt::NoFocus);
    mList->setUniformItemSizes(true);
    mList->setMouseTracking(true);
    mList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mList->setItemDelegate(new RowDelegate(this));
    mList->itemDelegate()->setParent(mList);
    mDetails = new QLabel;
    mDetails->setObjectName(u"hint"_s);
    mDetails->setTextFormat(Qt::PlainText);
    mDetails->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mAsList = new QPushButton(tr("Step Through"));
    mAsList->setToolTip(tr("Keep these places in a list in the window, and go through them with Alt+Down (Shift+Enter)"));
    mAsList->setAutoDefault(false);

    auto *bottom = new QHBoxLayout;
    bottom->addWidget(mDetails, 1);
    bottom->addWidget(mAsList);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(3);
    layout->addWidget(mText);
    layout->addWidget(mTabs);
    layout->addWidget(mList, 1);
    layout->addLayout(bottom);
    resize(parent ? std::clamp(parent->width() * 4 / 5, 500, 1100) : 900, parent ? std::clamp(parent->height() * 3 / 4, 300, 700) : 500);

    for (Repo *repo : repos) {
        mCurrentRepo = repo == current ? int(mRepos.size()) : mCurrentRepo;
        mRepos.append(repo);
        Source source;
        for (const FileChange &file : repo->state().files + repo->state().others) {
            source.changed.insert(file.path, file.changed);
            source.files.append(file.path);
        }
        mSources.append(source);
        mTabs->addTab(colorIcon(repo->color()), repo->name());
    }

    mPool.setMaxThreadCount(4);
    mTimer.setSingleShot(true);
    mTimer.setInterval(typingMs);
    connect(&mTimer, &QTimer::timeout, this, [this]() { searchText(false); });
    connect(mText, &QLineEdit::textChanged, this, &SearchDialog::start);
    connect(this, &QDialog::rejected, this, [this]() { log(u"closed without opening anything"_s); });
    connect(mTabs, &QTabBar::currentChanged, this, [this]() {
        mMoved = false;
        update();
    });
    connect(mList, &QListWidget::itemClicked, this, [this]() { choose(false); });
    connect(mList, &QListWidget::currentRowChanged, this, &SearchDialog::showDetails);
    connect(mAsList, &QPushButton::clicked, this, &SearchDialog::list);
    start();

    // What git knows about each one comes a moment later
    for (int i = 0; i < mRepos.size(); i++) {
        mPool.start([this, i, source = repos[i]->source(), path = repos[i]->path(), closed = mClosed]() {
            bool ok = false;
            const QStringList files = source->files(path, true, ok, closed);
            const QList<CommitInfo> commits = source->subjects(path, closed);
            // This waits for the pool before it is gone
            QMetaObject::invokeMethod(this, [this, i, files, commits]() {
                Source &source = mSources[i];
                for (const QString &file : files) {
                    if (!source.changed.contains(file)) {
                        source.files.append(file);
                    }
                }
                source.commits = commits;
                searchNames(i, false);
                update();
            }, Qt::QueuedConnection);
        });
    }
}

SearchDialog::~SearchDialog()
{
    *mClosed = true;
    if (mCancel) {
        *mCancel = true;
    }
    mPool.clear(); // It waits for those that run
}

// Of a location or a hit, for the log
static QString shortText(const SearchDialog::Row &row, const QList<QPointer<Repo>> &repos)
{
    const SearchDialog::Row::Place &place = row.places[row.chosen];
    const Repo *repo = repos[place.repo];
    const SearchHit &hit = row.hit;
    const QString where = hit.kind == SearchHit::Line ? u"%1:%2 "_s.arg(hit.file).arg(place.line)
                          : hit.kind == SearchHit::Commit ? hit.commit + u' ' : QString();
    return u"%1: %2%3 (%4)"_s.arg(repo ? repo->name() : QString(), where, hit.text.left(120)).arg(hit.score);
}

void SearchDialog::log(const QString &result, int row)
{
    if (mLogged || mLoggedText.trimmed().isEmpty()) {
        return;
    }
    mLogged = true;
    QJsonArray shown;
    for (const Row &one : mRows.first(std::min<qsizetype>(mRows.size(), maxLogged))) {
        shown.append(shortText(one, mRepos));
    }
    QJsonObject details{{u"text"_s, mLoggedText}, {u"result"_s, result}, {u"hits"_s, mRows.size()}, {u"shown"_s, shown}};
    if (row >= 0) {
        details.insert(u"row"_s, row + 1);
        details.insert(u"chosen"_s, shortText(mRows[row], mRepos));
    }
    if (mTabs->currentIndex() > 0) {
        details.insert(u"only"_s, mTabs->tabText(mTabs->currentIndex()));
    }
    ActionLog::add(u"search"_s, details);
}

void SearchDialog::start()
{
    if (mSinceShown.isValid() && mSinceShown.elapsed() > lookedMs) {
        log(u"changed to “%1”"_s.arg(mText->text()));
    }
    mLogged = false;
    mLoggedText = mText->text();
    mSinceShown.invalidate();
    emit textChanged(mText->text());
    if (mCancel) {
        *mCancel = true;
    }
    mSearch++;
    mRunning = 0;
    mMoved = false;
    for (Source &source : mSources) {
        source.lines.clear();
    }
    searchNames(false);
    update();
    mTimer.start();
}

// Next to other words the name of a repository says where to search, as the tabs do
SearchQuery SearchDialog::queryFor(int index) const
{
    SearchQuery query = parseQuery(mText->text());
    if (const Repo *repo = mRepos[index]) {
        QStringList others = query.words;
        others.removeIf([&](const QString &word) { return word.size() > 2 && repo->name().contains(word, Qt::CaseInsensitive); });
        query.words = others.isEmpty() && query.paths.isEmpty() ? query.words : others;
    }
    return query;
}

void SearchDialog::searchNames(bool allowMistake)
{
    for (int i = 0; i < mSources.size(); i++) {
        searchNames(i, allowMistake);
    }
}

void SearchDialog::searchNames(int index, bool allowMistake)
{
    Source &source = mSources[index];
    source.named.clear();
    const Repo *repo = mRepos[index];
    if (!repo) {
        return;
    }
    const SearchQuery all = parseQuery(mText->text());
    const bool nothing = all.isEmpty();
    const SearchQuery query = queryFor(index);
    QList<SearchHit> files, commits;
    for (const QString &file : std::as_const(source.files)) {
        const qint64 changed = source.changed.value(file);
        if (nothing && changed == 0) {
            continue; // Only what has changes
        }
        SearchHit hit = matchFile(query, file, changed, allowMistake);
        if (hit.score >= 0) {
            files.append(hit);
        }
    }
    for (const CommitInfo &commit : std::as_const(source.commits)) {
        SearchHit hit = matchCommit(query, commit);
        if (hit.score >= 0) {
            commits.append(hit);
        }
    }
    for (QList<SearchHit> *hits : {&files, &commits}) {
        const qsizetype count = std::min<qsizetype>(hits->size(), maxPerKind);
        std::partial_sort(hits->begin(), hits->begin() + count, hits->end(), [](const SearchHit &a, const SearchHit &b) {
            return a.score != b.score ? a.score > b.score : a.time > b.time;
        });
        source.named += hits->first(count);
    }
    const QStringList &words = all.words;
    const QString place = repo->name() + u' ' + repo->state().branch;
    if (all.paths.isEmpty() && std::all_of(words.cbegin(), words.cend(), [&](const QString &word) {
            return place.contains(word, Qt::CaseInsensitive);
        })) {
        SearchHit hit{SearchHit::Repository};
        hit.text = tr("All changes in %1").arg(repo->name());
        hit.score = nothing || repo->name().startsWith(words[0], Qt::CaseInsensitive) ? 10000 : 50;
        source.named.append(hit);
    }
}

void SearchDialog::searchText(bool allowMistake)
{
    mCancel = std::make_shared<std::atomic_bool>(false);
    for (int i = 0; i < mRepos.size(); i++) {
        const SearchQuery query = queryFor(i);
        if (!mRepos[i] || query.words.isEmpty()) {
            continue;
        }
        mRunning++;
        mPool.start([this, i, query, allowMistake, source = mRepos[i]->source(), path = mRepos[i]->path(), cancel = mCancel, search = mSearch]() {
            const QList<SearchHit> lines = *cancel ? QList<SearchHit>() : source->lines(path, query, allowMistake, cancel);
            QMetaObject::invokeMethod(this, [this, i, lines, search, allowMistake]() {
                if (search != mSearch) {
                    return;
                }
                mSources[i].lines = lines;
                mRunning--;
                update();
                // Nothing anywhere, so maybe a letter is wrong
                if (mRunning == 0 && mRows.isEmpty() && mTabs->currentIndex() == 0 && !allowMistake) {
                    searchNames(true);
                    update();
                    searchText(true);
                }
            }, Qt::QueuedConnection);
        });
    }
    showDetails();
}

void SearchDialog::update()
{
    const int before = mList->currentRow();
    const QString selected = mMoved && before >= 0 && before < mRows.size() ? mRows[before].key : QString();

    // The repository that is shown now comes first
    QList<int> order;
    for (int i = 0; i < mSources.size(); i++) {
        if (i == mCurrentRepo) {
            order.prepend(i);
        } else {
            order.append(i);
        }
    }
    const int only = mTabs->currentIndex() - 1;
    QList<Row> rows;
    QHash<QString, qsizetype> known;
    for (int i : std::as_const(order)) {
        const Source &source = mSources[i];
        const qsizetype count = source.named.size() + source.lines.size();
        const QString name = mRepos[i] ? mRepos[i]->name() : QString();
        mTabs->setTabText(i + 1, count > 0 ? u"%1  %2"_s.arg(name).arg(count) : name);
        mTabs->setTabTextColor(i + 1, count > 0 ? QColor() : colors().disabled);
        if ((only >= 0 && i != only) || !mRepos[i]) {
            continue;
        }
        QHash<QString, int> same; // The same line can be there several times, and is the one with the same number elsewhere
        for (SearchHit hit : source.named + source.lines) {
            if (hit.kind == SearchHit::Line && source.changed.contains(hit.file)) {
                hit.score += changedScore;
            }
            QString key = (QStringList{QString::number(hit.kind), hit.file, hit.commit, hit.text}).join(u'\n');
            key += u'\n' + QString::number(same[key]++);
            const auto other = hit.kind == SearchHit::Repository ? known.cend() : known.constFind(key);
            if (other != known.cend() && rows[*other].places.last().repo != i) {
                rows[*other].places.append({i, hit.line});
                rows[*other].hit.score = std::max(rows[*other].hit.score, hit.score);
            } else {
                known.insert(key, rows.size());
                rows.append({hit, {{i, hit.line}}, 0, key});
            }
        }
    }
    const qsizetype count = std::min<qsizetype>(rows.size(), maxShown);
    std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        return a.hit.score != b.hit.score ? a.hit.score > b.hit.score : a.hit.time > b.hit.time;
    });
    rows.resize(count);

    const QSignalBlocker blocker(mList);
    mList->clear();
    mRows = rows;
    int current = 0;
    for (qsizetype i = 0; i < mRows.size(); i++) {
        const SearchHit &hit = mRows[i].hit;
        new QListWidgetItem(hit.kind == SearchHit::Line ? u"%1:%2 %3"_s.arg(hit.file).arg(hit.line).arg(hit.text) : hit.text, mList);
        current = !selected.isEmpty() && mRows[i].key == selected ? int(i) : current;
    }
    mList->setCurrentRow(current);
    mSinceShown.start();
    showDetails();
}

void SearchDialog::showDetails()
{
    const int index = mList->currentRow();
    mAsList->setEnabled(!mRows.isEmpty());
    if (index < 0 || index >= mRows.size()) {
        mDetails->setText(mRunning > 0 || mTimer.isActive() ? tr("Searching…") : tr("Nothing found"));
        return;
    }
    const Row &row = mRows[index];
    const Repo *repo = mRepos[row.places[row.chosen].repo];
    QStringList parts;
    if (repo) {
        parts.append(repo->place());
    }
    if (!row.hit.function.isEmpty()) {
        parts.append(tr("in %1").arg(row.hit.function));
    }
    if (row.places.size() > 1) {
        parts.prepend(tr("%1 of %2 with Alt+Right").arg(row.chosen + 1).arg(row.places.size()));
    }
    mDetails->setText(parts.join(u" · "_s));
}

Location SearchDialog::location(const Row &row) const
{
    const Row::Place &place = row.places[row.chosen];
    Location location{mRepos[place.repo], row.hit.file};
    location.commit = row.hit.commit;
    const int line = row.hit.kind == SearchHit::File ? parseQuery(mText->text()).line : place.line;
    // The changes of a file that has some, but the whole file to go to a line in it
    location.wholeFile = !location.path.isEmpty() && (line > 0 || row.hit.time == 0);
    location.firstLine = location.lastLine = line;
    return location;
}

void SearchDialog::choose(bool keep)
{
    const int index = mList->currentRow();
    if (index >= 0 && index < mRows.size()) {
        log(u"opened"_s, index);
        emit chosen(location(mRows[index]), keep);
        accept();
    }
}

void SearchDialog::list()
{
    QList<Location> locations;
    for (const Row &row : std::as_const(mRows)) {
        const Location place = location(row);
        if (place.repo && locations.size() < maxPlaces) { // It can have been removed on another computer
            locations.append(place);
            locations.last().label = row.hit.kind == SearchHit::Line || row.hit.kind == SearchHit::Commit ? row.hit.text : QString();
        }
    }
    if (!locations.isEmpty()) {
        log(u"stepped through"_s);
        emit listed(mText->text().trimmed(), locations);
        accept();
    }
}

bool SearchDialog::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() != QEvent::KeyPress) {
        return QDialog::eventFilter(object, event);
    }
    const auto *key = static_cast<QKeyEvent *>(event);
    const int step = key->key() == Qt::Key_Down ? 1 : key->key() == Qt::Key_Up ? -1
                   : key->key() == Qt::Key_PageDown ? 10 : key->key() == Qt::Key_PageUp ? -10 : 0;
    const int index = mList->currentRow();
    if (step && mList->count()) {
        mMoved = true;
        mList->setCurrentRow(std::clamp(index + step, 0, mList->count() - 1));
        return true;
    } else if ((key->modifiers() & Qt::AltModifier) && (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
            if (index >= 0 && index < mRows.size()) {
            Row &row = mRows[index];
            row.chosen = int((row.chosen + (key->key() == Qt::Key_Right ? 1 : row.places.size() - 1)) % row.places.size());
            mList->viewport()->update();
            showDetails();
        }
        return true;
    } else if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
        const int count = mTabs->count();
        mTabs->setCurrentIndex((mTabs->currentIndex() + (key->key() == Qt::Key_Tab ? 1 : count - 1)) % count);
        return true;
    } else if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        if (key->modifiers() & Qt::ShiftModifier) {
            list();
        } else {
            choose(key->modifiers() & Qt::ControlModifier);
        }
        return true;
    }
    return QDialog::eventFilter(object, event);
}
