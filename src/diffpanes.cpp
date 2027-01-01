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

#include "diffpanes.h"
#include "findbar.h"
#include "pageview.h"
#include "pictureview.h"
#include "theme.h"
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <algorithm>

using namespace Qt::StringLiterals;

// The place in one view that the other one has at the same height, from 0 at the top to 1 at the bottom. It is in the middle, and
// towards the ends at the top or at the bottom, so that both get there.
static double placeToFollow(const QScrollBar *bar)
{
    const double top = bar->value(), left = bar->maximum() - top, half = bar->pageStep() / 2.0;
    if (bar->maximum() < bar->pageStep()) {
        return bar->maximum() > 0 ? top / bar->maximum() : 0;
    }
    return top < half ? top / half / 2 : left < half ? 1 - left / half / 2 : 0.5;
}

DiffPanes::DiffPanes(QWidget *parent) : QWidget(parent)
{
    mNow = new DiffView;
    mBefore = new DiffView;
    mBefore->setSide(DiffView::Before);
    mBefore->hide();
    mBands = new ChangeBands(mNow->viewport(), [this]() { return sideBands(); });
    mBands->hide();
    mPageBands = new ChangeBands(mNow->viewport(), [this]() { return pageBands(); });
    mPageBands->hide();
    mMap = new ChangeMap(mNow);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(1);
    layout->addWidget(mNow, 1);
    layout->insertWidget(0, mBefore, 1);
    layout->insertWidget(1, mBands);
    layout->addWidget(mPageBands);
    layout->addWidget(mMap);
    connectView(mBefore, mNow);
    connectView(mNow, mBefore);
    connect(mMap, &ChangeMap::userMoved, this, &DiffPanes::userMoved);
}

void DiffPanes::connectView(DiffView *view, DiffView *other)
{
    view->setAcceptDrops(false); // They go to the window
    connect(view, &DiffView::commentWanted, this, &DiffPanes::commentWanted);
    connect(view, &DiffView::userMoved, this, &DiffPanes::userMoved);
    connect(view, &DiffView::backPressed, this, &DiffPanes::backPressed);
    connect(view, &DiffView::forwardPressed, this, &DiffPanes::forwardPressed);
    connect(view, &DiffView::viewMoved, this, &DiffPanes::viewMoved);

    connect(view, &DiffView::moreWanted, this, [this, view](const ShownLines &lines, bool above) {
        mMore = {view, lines, above};
        emit userMoved();
        emit moreWanted(lines);
    });

    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, view]() {
        if (!view->isLayingOut()) {
            follow(view);
        }
    });
    connect(view->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this, view]() {
        if (!view->isLayingOut()) {
            follow(mNow);
        }
    });
    connect(view, &DiffView::resized, this, &DiffPanes::alignRows);
    connect(view->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this, other](int value) {
        if (!mUpdating && !mBefore->isHidden()) {
            const QScopedValueRollback updating(mUpdating, true); // It can have shorter lines, and must not send this one back
            other->horizontalScrollBar()->setValue(value);
        }
    });
    connect(view->horizontalScrollBar(), &QScrollBar::rangeChanged, this, &DiffPanes::updateScrollBars);
    connect(view, &QPlainTextEdit::selectionChanged, this, [this, view, other]() {
        if (view->textCursor().hasSelection() && other->textCursor().hasSelection()) {
            const QScopedValueRollback updating(mUpdating, true);
            other->clearSelection();
        }
    });
}

double DiffPanes::otherLine(double line, bool isNow) const
{
    const int DiffBlock::*first = isNow ? &DiffBlock::now : &DiffBlock::before;
    const int DiffBlock::*count = isNow ? &DiffBlock::nowCount : &DiffBlock::beforeCount;
    const int DiffBlock::*otherFirst = isNow ? &DiffBlock::before : &DiffBlock::now;
    const int DiffBlock::*otherCount = isNow ? &DiffBlock::beforeCount : &DiffBlock::nowCount;
    auto next = std::upper_bound(mBlocks.cbegin(), mBlocks.cend(), line, [first](double value, const DiffBlock &block) { return value < block.*first; });
    if (next == mBlocks.cbegin()) {
        return line;
    }
    const DiffBlock &block = *std::prev(next); // The line is in it or after it
    const double inBlock = line - block.*first;
    return inBlock < block.*count ? block.*otherFirst + inBlock * (block.*otherCount) / (block.*count)
                                  : block.*otherFirst + block.*otherCount + inBlock - block.*count;
}

void DiffPanes::alignRows()
{
    if (!mUpdating && !mBefore->isHidden() && mBlocks.isEmpty() && mNow->isWrapped()) {
        const QScopedValueRollback updating(mUpdating, true);
        QList<int> rows = mNow->rowsOfText();
        const QList<int> before = mBefore->rowsOfText();
        for (qsizetype i = 0; i < std::min(rows.size(), before.size()); i++) {
            rows[i] = std::max(rows[i], before[i]);
        }
        mNow->setRows(rows);
        mBefore->setRows(rows);
    }
    follow(mNow);
}

void DiffPanes::follow(DiffView *view)
{
    if (mUpdating) {
        return;
    } else if (hasPage()) {
        followPage(false);
        return;
    } else if (mBefore->isHidden()) {
        return;
    }
    const QScopedValueRollback updating(mUpdating, true);
    const QScrollBar *bar = view->verticalScrollBar();
    DiffView *other = view == mNow ? mBefore : mNow;
    QScrollBar *otherBar = other->verticalScrollBar();
    if (mBlocks.isEmpty()) {
        otherBar->setValue(bar->value());
    } else {
        const double place = placeToFollow(bar);
        const double line = otherLine(view->lineAt(bar->value() + place * bar->pageStep()), view == mNow);
        otherBar->setValue(qRound(other->rowAt(line) - place * otherBar->pageStep()));
    }
    mBands->update();
}

// When one side cannot scroll the other one still can
void DiffPanes::wheelEvent(QWheelEvent *event)
{
    if (!mForwarding) {
        const QScopedValueRollback forwarding(mForwarding, true); // It comes back here when it cannot scroll either
        DiffView *view = !mBefore->isHidden() && mNow->verticalScrollBar()->maximum() == 0 ? mBefore : mNow;
        QCoreApplication::sendEvent(view->verticalScrollBar(), event);
    }
}

// Both have one or none, or their height and their last line would differ
void DiffPanes::updateScrollBars()
{
    const bool isWide = mBefore->horizontalScrollBar()->maximum() > 0 || mNow->horizontalScrollBar()->maximum() > 0;
    // Qt has the margins twice in the width of wrapped text, which would then move a few pixels to the side
    const Qt::ScrollBarPolicy policy = mNow->isWrapped() ? Qt::ScrollBarAlwaysOff : mBefore->isHidden() ? Qt::ScrollBarAsNeeded : isWide ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff;
    // When the lines are beside each other the one at the right is enough
    mBefore->setVerticalScrollBarPolicy(mBlocks.isEmpty() ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    mBefore->setHorizontalScrollBarPolicy(policy);
    mNow->setHorizontalScrollBarPolicy(policy);
}

DiffView *DiffPanes::active() const
{
    return !mBefore->isHidden() && mBefore->textCursor().hasSelection() ? mBefore : mNow;
}

void DiffPanes::clearDiff(const QString &message)
{
    mBlocks.clear();
    mBands->hide();
    mBefore->hide();
    mBefore->clearDiff(QString());
    mNow->clearDiff(message);
    mMap->setDiff({});
    showPage({});
    showPictures({}, true);
    updateScrollBars();
}

void DiffPanes::setDiff(const Diff &diff)
{
    show(diff, true);
}

int DiffPanes::updateDiff(const Diff &diff)
{
    return show(diff, false);
}

// The text that was there stays where it is, and only moves as far as it has to for the new lines to be seen
void DiffPanes::keepPlace(int row)
{
    const DiffView *view = mMore.view;
    const QList<DiffLine> &lines = view->lines();
    const int line = view->findNumberBefore(mMore.lines.file, mMore.number());
    const int step = mMore.above ? -1 : 1;
    const auto isMore = [&](int i) {
        return i >= 0 && i < lines.size() && lines[i].kind == DiffLine::Context && lines[i].oldNumber >= mMore.lines.first && lines[i].oldNumber <= mMore.lines.last;
    };
    if (line < 0 || !isMore(line + step)) {
        return; // They are not there yet
    }
    int last = line + step;
    while (isMore(last + step)) {
        last += step;
    }
    if (last + step >= 0 && last + step < lines.size() && lines[last + step].kind == DiffLine::Hunk) {
        last += step; // With its buttons, for even more
    }
    QScrollBar *bar = view->verticalScrollBar();
    const int kept = view->rowOf(line) - row;
    bar->setValue(mMore.above ? std::min(kept, view->rowOf(last)) : std::max(kept, view->rowOf(last) + 1 - bar->pageStep()));
    mMore.view = nullptr;
}

int DiffPanes::show(const Diff &diff, bool isNew)
{
    mMore.view = isNew ? nullptr : mMore.view;
    const int moreLine = mMore.view ? mMore.view->findNumberBefore(mMore.lines.file, mMore.number()) : -1;
    const int moreRow = moreLine < 0 ? 0 : mMore.view->rowOf(moreLine) - mMore.view->verticalScrollBar()->value();
    const bool two = !diff.before.isEmpty();
    mBlocks = diff.blocks;
    int line = -1;
    {
        const QScopedValueRollback updating(mUpdating, true);
        mNow->setSide(two ? DiffView::Now : DiffView::Both);
        if (isNew) {
            mNow->setDiff(diff);
        } else {
            line = mNow->updateDiff(diff);
        }
        if (two) {
            Diff before;
            before.lines = diff.before;
            before.wrap = diff.wrap;
            int other = -1;
            if (isNew) {
                mBefore->setDiff(before);
            } else {
                other = mBefore->updateDiff(before);
            }
            other = other < 0 ? -1 : int(otherLine(other, false));
            line = line < 0 ? other : other < 0 ? line : std::min(line, other);
        } else {
            mBefore->clearDiff(QString());
        }
        mBefore->setVisible(two);
        mBands->setVisible(!mBlocks.isEmpty());
        mBands->update();
        QList<int> beforeGaps, nowGaps;
        for (const DiffBlock &block : std::as_const(mBlocks)) {
            if (!block.isNote && block.beforeCount == 0) {
                beforeGaps.append(block.before);
            } else if (!block.isNote && block.nowCount == 0) {
                nowGaps.append(block.now);
            }
        }
        mBefore->setGaps(beforeGaps);
        mNow->setGaps(nowGaps);
    }
    updateScrollBars();
    showPage(diff);
    alignRows();
    mBefore->horizontalScrollBar()->setValue(mNow->horizontalScrollBar()->value());
    mMap->setDiff(diff);
    showPictures(diff, isNew);
    if (moreLine >= 0) {
        keepPlace(moreRow);
    }
    return line;
}

bool DiffPanes::find(const QString &text, bool backward)
{
    if (mPictures && mPictures->isPdf()) {
        return mPictures->find(text, backward);
    }
    DiffView *first = active(), *second = first == mNow ? mBefore : mNow;
    return (!first->isHidden() && findAround(first, text, backward)) || (!second->isHidden() && findAround(second, text, backward));
}

void DiffPanes::colorsChanged()
{
    mBefore->highlightVisible();
    mNow->highlightVisible();
    mBands->update();
    mMap->update();
    zoomChanged();
}

QString DiffPanes::selectedText() const
{
    return mPictures && mPictures->isPdf() ? mPictures->selectedText() : active()->selectedText();
}

int DiffPanes::top() const
{
    return mPictures && mPictures->isPdf() ? mPictures->top() : mNow->topLine();
}

void DiffPanes::setTop(int top)
{
    if (mPictures && mPictures->isPdf()) {
        mPictures->setTop(top);
    } else {
        mNow->setTopLine(top);
    }
}

void DiffPanes::showPictures(const Diff &diff, bool isNew)
{
    const bool isShown = diff.pictureBefore.isThere || diff.pictureNow.isThere;
    if (isShown && !mPictures) {
        mPictures = new PictureView;
        connect(mPictures, &PictureView::moved, this, &DiffPanes::pdfMoved);
        static_cast<QBoxLayout *>(layout())->addWidget(mPictures, 1);
    }
    mNow->setVisible(!isShown);
    if (mPictures) {
        mPictures->setVisible(isShown);
        mPictures->setPictures(diff, isNew);
    }
    if (isShown) {
        mMap->hide();
    }
}

// ---- Beside the page ----

bool DiffPanes::hasPage() const
{
    return mPage && !mPage->isHidden();
}

void DiffPanes::showPage(const Diff &diff)
{
    const bool isShown = !diff.page.isEmpty();
    if (isShown && !mPage) {
        mPage = new PageView;
        auto *boxes = static_cast<QBoxLayout *>(layout());
        boxes->insertWidget(boxes->indexOf(mMap), mPage, 1);
        connect(mPage, &PageView::linkClicked, this, [this](const QUrl &url) { emit linkClicked(url); });
        QScrollBar *bar = mPage->verticalScrollBar();
        connect(bar, &QScrollBar::actionTriggered, this, &DiffPanes::userMoved);
        connect(bar, &QScrollBar::valueChanged, this, [this]() { followPage(true); });
        connect(bar, &QScrollBar::rangeChanged, this, [this]() { followPage(false); }); // Such as with another width
    }
    mPageBands->setVisible(isShown);
    if (mPage) {
        mPage->setVisible(isShown);
    }
    mNumbers.clear();
    mPageChanges.clear();
    if (!isShown) {
        mPageText.clear();
        return;
    }

    const QList<QStringView> text = QStringView(diff.page).split(u'\n');
    const auto isEmpty = [&](int number) { return number >= 1 && number <= text.size() && text[number - 1].trimmed().isEmpty(); };
    for (const DiffLine &line : diff.lines) {
        mNumbers.append(line.newNumber > 0 ? line.newNumber : mNumbers.value(mNumbers.size() - 1));
    }
    const auto isNew = [&](int i) { return i < diff.lines.size() && (diff.lines[i].kind == DiffLine::Added || diff.lines[i].changed); };
    const auto isGone = [&](int i) { return i < diff.lines.size() && diff.lines[i].kind == DiffLine::Removed; };
    for (int i = 0, end = 0; i < diff.lines.size(); i = end) {
        end = i + 1;
        PageChange change{i, 0, 0, 0};
        if (isNew(i)) {
            while (isNew(end)) {
                end++;
            }
            change = {i, end - i, mNumbers[i], mNumbers[end - 1]};
            while (change.firstNumber < change.lastNumber && isEmpty(change.firstNumber)) {
                change.firstNumber++;
            }
            while (change.firstNumber < change.lastNumber && isEmpty(change.lastNumber)) {
                change.lastNumber--;
            }
            if (isEmpty(change.firstNumber)) {
                continue; // Nothing of it is in the page
            }
        } else if (isGone(i) || diff.lines[i].removedAbove) {
            while (isGone(i) && isGone(end)) {
                end++;
            }
            if (isNew(end)) {
                continue; // These are there instead
            }
            const int number = isGone(i) ? mNumbers[i] + 1 : mNumbers[i];
            change = {i, isGone(i) ? end - i : 0, number, number, true};
            while (isEmpty(change.firstNumber)) {
                change.firstNumber++;
            }
        } else {
            continue;
        }
        mPageChanges.append(change);
    }
    if (diff.page != mPageText || mPage->folder() != mPageFolder) {
        mPageText = diff.page;
        renderPage();
    } else {
        markPage();
    }
}

void DiffPanes::renderPage()
{
    {
        const QScopedValueRollback updating(mUpdating, true);
        mPage->setPage(mPageText, mPageFolder);
    }
    markPage();
    followPage(false);
}

void DiffPanes::markPage()
{
    QList<int> lines;
    for (const PageChange &change : std::as_const(mPageChanges)) {
        for (int number = change.firstNumber; !change.isRemoved && number <= change.lastNumber; number++) {
            lines.append(number);
        }
    }
    mPage->setChanges(lines);
    mPageBands->update();
}

void DiffPanes::zoomChanged()
{
    if (hasPage()) {
        renderPage();
    }
}

double DiffPanes::numberAt(double line) const
{
    const int index = std::clamp(int(line), 0, int(mNumbers.size()) - 1);
    const int number = mNumbers[index], next = mNumbers.value(index + 1, number + 1);
    return number + (next - number) * std::clamp(line - index, 0.0, 1.0);
}

double DiffPanes::lineOf(double number) const
{
    const auto next = std::upper_bound(mNumbers.cbegin(), mNumbers.cend(), number);
    if (next == mNumbers.cbegin()) {
        return 0;
    }
    const int before = *std::prev(next), after = next == mNumbers.cend() ? before + 1 : *next;
    return double(next - mNumbers.cbegin() - 1) + std::min(1.0, (number - before) / (after - before));
}

void DiffPanes::followPage(bool isPage)
{
    if (mUpdating || !hasPage() || mNumbers.isEmpty()) {
        return;
    }
    const QScopedValueRollback updating(mUpdating, true);
    QScrollBar *text = mNow->verticalScrollBar(), *page = mPage->verticalScrollBar();
    QScrollBar *from = isPage ? page : text, *to = isPage ? text : page;
    const double place = placeToFollow(from), at = from->value() + place * from->pageStep();
    if (from->value() == 0 || from->value() == from->maximum()) {
        to->setValue(from->value() == 0 ? 0 : to->maximum());
    } else if (isPage) {
        text->setValue(qRound(mNow->rowAt(lineOf(mPage->lineAt(at))) - place * text->pageStep()));
    } else {
        page->setValue(qRound(mPage->yAt(numberAt(mNow->lineAt(at))) - place * page->pageStep()));
    }
    mPageBands->update();
}

// ---- Between the two sides ----

QList<ChangeBands::Band> DiffPanes::sideBands() const
{
    const Colors &c = colors();
    QList<ChangeBands::Band> bands;
    for (const DiffBlock &block : mBlocks) {
        ChangeBands::Band band{mBefore->topOf(block.before), mBefore->topOf(block.before + block.beforeCount),
                               mNow->topOf(block.now), mNow->topOf(block.now + block.nowCount),
                               block.beforeCount == 0 ? c.addedMark : c.removedLine, block.nowCount == 0 ? c.removedMark : c.addedLine};
        if (std::min(band.leftTop, band.rightTop) > height()) {
            break; // The others are below it
        } else if (!block.isNote && std::max(band.leftEnd, band.rightEnd) >= 0) {
            bands.append(band);
        }
    }
    return bands;
}

QList<ChangeBands::Band> DiffPanes::pageBands() const
{
    const Colors &c = colors();
    const int scrolled = mPage->verticalScrollBar()->value();
    QList<ChangeBands::Band> bands;
    for (const PageChange &change : mPageChanges) {
        const double gone = change.isRemoved ? mPage->yAt(change.firstNumber) : 0;
        const auto [top, end] = change.isRemoved ? std::pair(gone, gone) : mPage->rangeOf(change.firstNumber, change.lastNumber);
        const ChangeBands::Band band{mNow->topOf(change.first), mNow->topOf(change.first + change.count), top - scrolled, end - scrolled,
                                     !change.isRemoved ? c.addedLine : change.count > 0 ? c.removedLine : c.removedMark,
                                     change.isRemoved ? c.removedMark : c.addedLine};
        if (std::min(band.leftTop, band.rightTop) > height()) {
            break;
        } else if (std::max(band.leftEnd, band.rightEnd) >= 0) {
            bands.append(band);
        }
    }
    return bands;
}

ChangeBands::ChangeBands(const QWidget *beside, const std::function<QList<Band>()> &bands) : mBeside(beside), mBands(bands)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
}

QSize ChangeBands::sizeHint() const
{
    return {qRound(36 * textZoom()), 0};
}

void ChangeBands::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), colors().well);
    painter.setClipRect(0, 0, width(), mBeside->height()); // Not beside the scroll bars
    painter.setRenderHint(QPainter::Antialiasing);
    const double right = width(), middle = right / 2;
    const QList<Band> bands = mBands();
    for (const Band &band : bands) {
        // Where there is nothing it is as thick as the line that goes on in the text
        const double left = band.leftEnd > band.leftTop ? 0 : 1, there = band.rightEnd > band.rightTop ? 0 : 1;
        const double leftTop = band.leftTop - left, leftEnd = band.leftEnd + left;
        const double rightTop = band.rightTop - there, rightEnd = band.rightEnd + there;
        QPainterPath path(QPointF(0, leftTop));
        path.cubicTo(middle, leftTop, middle, rightTop, right, rightTop);
        path.lineTo(right, rightEnd);
        path.cubicTo(middle, rightEnd, middle, leftEnd, 0, leftEnd);
        path.closeSubpath();
        QLinearGradient gradient(0, 0, right, 0);
        gradient.setColorAt(0, band.left);
        gradient.setColorAt(1, band.right);
        painter.fillPath(path, gradient);
    }
}

// ---- The strip ----

ChangeMap::ChangeMap(DiffView *view, QWidget *parent) : QWidget(parent), mView(view)
{
    setObjectName(u"changeMap"_s);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    setToolTip(tr("Where the changes are in all of the text: red was removed, and green is new. Click to go there."));
    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));
    connect(view->verticalScrollBar(), &QScrollBar::rangeChanged, this, qOverload<>(&QWidget::update));
}

QSize ChangeMap::sizeHint() const
{
    return {qRound(12 * textZoom()), 0};
}

void ChangeMap::setDiff(const Diff &diff)
{
    const QList<DiffLine> &now = diff.lines, &before = diff.before;
    const bool isAligned = diff.blocks.isEmpty();
    auto block = diff.blocks.cbegin();
    mParts.clear();
    qsizetype last[] = {-1, -1, -1}; // The part of each kind that can go on
    const auto add = [&](Kind kind, bool wanted, int row) {
        if (!wanted) {
            last[kind] = -1;
        } else if (last[kind] >= 0) {
            mParts[last[kind]].last = row;
        } else {
            last[kind] = mParts.size();
            mParts.append({kind, row, row});
        }
    };
    for (qsizetype i = 0; i < now.size(); i++) {
        const DiffLine &line = now[i];
        bool removed = line.kind == DiffLine::Removed || line.removedAbove;
        if (isAligned) {
            removed = removed || (i < before.size() && before[i].kind == DiffLine::Removed);
        } else {
            while (block != diff.blocks.cend() && block->now + std::max(1, block->nowCount) <= i) {
                block++;
            }
            const bool isLast = i == now.size() - 1; // What was removed at the end is after it
            removed = block != diff.blocks.cend() && block->beforeCount > 0 && (block->now <= i || isLast);
        }
        add(Removed, removed, int(i));
        add(Added, line.kind == DiffLine::Added || line.changed, int(i));
        add(Marked, line.marked, int(i));
    }
    setVisible(!now.isEmpty());
    update();
}

int ChangeMap::rows() const
{
    const QScrollBar *bar = mView->verticalScrollBar();
    return std::max(1, bar->maximum() + bar->pageStep());
}

void ChangeMap::paintEvent(QPaintEvent *)
{
    const Colors &c = colors();
    QPainter painter(this);
    painter.fillRect(rect(), c.well);
    const double scale = double(height()) / rows();
    const QScrollBar *bar = mView->verticalScrollBar();
    if (bar->maximum() > 0) { // What can be seen now
        painter.fillRect(QRectF(0, bar->value() * scale, width(), std::max(4.0, bar->pageStep() * scale)), c.lightest);
    }
    const double middle = width() / 2.0;
    for (const Part &part : std::as_const(mParts)) {
        // One line of many is still seen
        const int first = mView->rowOf(part.first);
        const double top = first * scale, high = std::max(2.0, (mView->rowOf(part.last + 1) - first) * scale);
        const QRectF where = part.kind == Removed ? QRectF(2, top, middle - 2, high) : part.kind == Added ? QRectF(middle, top, middle - 2, high)
                             : QRectF(0, top, 2, high);
        painter.fillRect(where, part.kind == Removed ? c.removed : part.kind == Added ? c.changedLine : c.noteLine);
    }
}

void ChangeMap::scrollTo(int y)
{
    emit userMoved();
    QScrollBar *bar = mView->verticalScrollBar();
    bar->setValue(int(double(y) * rows() / std::max(1, height())) - bar->pageStep() / 2);
}

void ChangeMap::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        scrollTo(event->pos().y());
    }
}

void ChangeMap::mouseMoveEvent(QMouseEvent *event)
{
    if (event->buttons() & Qt::LeftButton) {
        scrollTo(event->pos().y());
    }
}
