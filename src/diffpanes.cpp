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

#include "diffpanes.h"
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

DiffPanes::DiffPanes(QWidget *parent) : QWidget(parent)
{
    mNow = new DiffView;
    mBefore = new DiffView;
    mBefore->setSide(DiffView::Before);
    mBefore->hide();
    mBands = new ChangeBands(mBefore, mNow);
    mBands->hide();
    mMap = new ChangeMap(mNow);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(1);
    layout->addWidget(mNow, 1);
    layout->insertWidget(0, mBefore, 1);
    layout->insertWidget(1, mBands);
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
    if (mUpdating || mBefore->isHidden()) {
        return;
    }
    const QScopedValueRollback updating(mUpdating, true);
    const QScrollBar *bar = view->verticalScrollBar();
    DiffView *other = view == mNow ? mBefore : mNow;
    QScrollBar *otherBar = other->verticalScrollBar();
    if (mBlocks.isEmpty()) {
        otherBar->setValue(bar->value());
    } else {
        // The rows in the middle belong together. Towards the ends it is those at the top or at the bottom, so that both get there.
        const double top = bar->value(), left = bar->maximum() - top, half = bar->pageStep() / 2.0;
        double place = 0.5;
        if (bar->maximum() < bar->pageStep()) {
            place = bar->maximum() > 0 ? top / bar->maximum() : 0;
        } else if (top < half) {
            place = top / half / 2;
        } else if (left < half) {
            place = 1 - left / half / 2;
        }
        const double line = otherLine(view->lineAt(top + place * bar->pageStep()), view == mNow);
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
    const Qt::ScrollBarPolicy policy = mBefore->isHidden() ? Qt::ScrollBarAsNeeded : isWide ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff;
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

int DiffPanes::show(const Diff &diff, bool isNew)
{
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
        mBands->setBlocks(mBlocks);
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
    alignRows();
    mBefore->horizontalScrollBar()->setValue(mNow->horizontalScrollBar()->value());
    mMap->setDiff(diff);
    return line;
}

bool DiffPanes::find(const QString &text, bool backward)
{
    const QTextDocument::FindFlags flags = backward ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    DiffView *first = active();
    for (DiffView *view : {first, first == mNow ? mBefore : mNow}) {
        if (view->isHidden()) {
            continue;
        } else if (view->find(text, flags)) {
            return true;
        }
        const QTextCursor before = view->textCursor();
        view->moveCursor(backward ? QTextCursor::End : QTextCursor::Start);
        if (view->find(text, flags)) {
            return true;
        }
        view->setTextCursor(before);
    }
    return false;
}

void DiffPanes::colorsChanged()
{
    mBefore->highlightVisible();
    mNow->highlightVisible();
    mBands->update();
    mMap->update();
}

// ---- Between the two sides ----

ChangeBands::ChangeBands(DiffView *before, DiffView *now, QWidget *parent) : QWidget(parent), mBefore(before), mNow(now)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
}

QSize ChangeBands::sizeHint() const
{
    return {qRound(36 * textZoom()), 0};
}

void ChangeBands::setBlocks(const QList<DiffBlock> &blocks)
{
    mBlocks = blocks;
    update();
}

void ChangeBands::paintEvent(QPaintEvent *)
{
    const Colors &c = colors();
    QPainter painter(this);
    painter.fillRect(rect(), c.well);
    painter.setClipRect(0, 0, width(), mNow->viewport()->height()); // Not beside the scroll bars
    painter.setRenderHint(QPainter::Antialiasing);
    for (const DiffBlock &block : std::as_const(mBlocks)) {
        double leftTop = mBefore->topOf(block.before), leftEnd = mBefore->topOf(block.before + block.beforeCount);
        double rightTop = mNow->topOf(block.now), rightEnd = mNow->topOf(block.now + block.nowCount);
        if (block.isNote || std::max(leftEnd, rightEnd) < 0) {
            continue;
        } else if (std::min(leftTop, rightTop) > height()) {
            break; // The others are below it
        }
        // As thick as the line that goes on in the text
        if (block.beforeCount == 0) {
            leftTop--;
            leftEnd++;
        } else if (block.nowCount == 0) {
            rightTop--;
            rightEnd++;
        }
        const double right = width(), middle = right / 2;
        QPainterPath path(QPointF(0, leftTop));
        path.cubicTo(middle, leftTop, middle, rightTop, right, rightTop);
        path.lineTo(right, rightEnd);
        path.cubicTo(middle, rightEnd, middle, leftEnd, 0, leftEnd);
        path.closeSubpath();
        QLinearGradient gradient(0, 0, right, 0);
        gradient.setColorAt(0, block.beforeCount == 0 ? c.addedMark : c.removedLine);
        gradient.setColorAt(1, block.nowCount == 0 ? c.removedMark : c.addedLine);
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
