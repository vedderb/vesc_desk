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

#include "diffview.h"
#include <QFontDatabase>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>

using namespace Qt::StringLiterals;

class DiffView::Gutter : public QWidget
{
public:
    explicit Gutter(DiffView *view) : QWidget(view), mView(view) {}

protected:
    void paintEvent(QPaintEvent *event) override { mView->paintGutter(event); }
    void wheelEvent(QWheelEvent *event) override { mView->wheelEvent(event); }

private:
    DiffView *mView;
};

static bool isDark(const QPalette &palette)
{
    return palette.color(QPalette::Base).lightness() < 128;
}

DiffView::DiffView(QWidget *parent) : QPlainTextEdit(parent), mGutter(new Gutter(this))
{
    setReadOnly(true);
    setUndoRedoEnabled(false);
    setLineWrapMode(NoWrap);
    setFrameShape(NoFrame);
    document()->setDocumentMargin(2);
    updateFont();

    // Only sent for what the user does, not when the value is set
    connect(verticalScrollBar(), &QScrollBar::actionTriggered, this, &DiffView::userMoved);
    connect(horizontalScrollBar(), &QScrollBar::actionTriggered, this, &DiffView::userMoved);
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect &rect, int dy) {
        if (dy) {
            mGutter->scroll(0, dy);
        } else {
            mGutter->update(0, rect.y(), mGutter->width(), rect.height());
        }
    });
}

void DiffView::updateFont()
{
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    fixed.setPointSizeF(font().pointSizeF());
    if (fixed != font()) {
        setFont(fixed);
    }
    setTabStopDistance(4 * QFontMetricsF(font()).horizontalAdvance(u' '));
}

static QString joinLines(const QList<DiffLine> &lines, qsizetype first, qsizetype last)
{
    qsizetype size = 0;
    for (qsizetype i = first; i < last; i++) {
        size += lines[i].text.size() + 1;
    }
    QString text;
    text.reserve(size);
    for (qsizetype i = first; i < last; i++) {
        if (i > first) {
            text += u'\n';
        }
        text += lines[i].text;
    }
    return text;
}

void DiffView::clearDiff(const QString &message)
{
    mLines.clear();
    clear();
    setPlaceholderText(message);
    updateGutter();
}

void DiffView::setDiff(const Diff &diff)
{
    if (diff.lines.isEmpty()) {
        clearDiff(diff.error.isEmpty() ? u"No changes"_s : diff.error);
        return;
    }
    setPlaceholderText(QString());
    mLines = diff.lines;
    setPlainText(joinLines(diff.lines, 0, diff.lines.size()));
    for (DiffLine &line : mLines) {
        line.text = QString(); // The document has it
    }
    updateGutter();
    highlightVisible();
}

// The document only gets the formats of the lines that were seen
void DiffView::highlightVisible()
{
    if (mLines.isEmpty()) {
        return;
    }
    const bool dark = isDark(palette());
    int first = -1, end = 0;
    QTextBlock block = firstVisibleBlock();
    const int rows = viewport()->height() / std::max(1, fontMetrics().height()) + 2;
    for (int i = 0; i < rows && block.isValid(); i++, block = block.next()) {
        const DiffLine &line = mLines[block.blockNumber()];
        const bool bold = line.kind == DiffLine::File || line.kind == DiffLine::Note;
        // What the formats were made for is remembered in the block
        const int wanted = 1 + dark + 2 * bold + 4 * int(line.language) + 256 * line.state;
        if (block.userState() == wanted) {
            continue;
        }
        QList<StyledPart> parts;
        highlightLine(line.language, block.text(), line.state, &parts);
        QList<QTextLayout::FormatRange> formats;
        for (const StyledPart &part : std::as_const(parts)) {
            QTextLayout::FormatRange range;
            range.start = part.start;
            range.length = part.length;
            range.format.setForeground(styleColor(part.style, dark));
            if (part.style == Style::Heading) {
                range.format.setFontWeight(QFont::Bold);
            }
            formats.append(range);
        }
        if (bold) {
            QTextLayout::FormatRange range;
            range.start = 0;
            range.length = block.length();
            range.format.setFontWeight(QFont::Bold);
            formats.append(range);
        }
        if (!formats.isEmpty() || !block.layout()->formats().isEmpty()) {
            block.layout()->setFormats(formats);
            first = first < 0 ? block.position() : first;
            end = block.position() + block.length();
        }
        block.setUserState(wanted);
    }
    if (first >= 0) {
        document()->markContentsDirty(first, end - first);
    }
}

void DiffView::scrollContentsBy(int dx, int dy)
{
    QPlainTextEdit::scrollContentsBy(dx, dy);
    if (dy) {
        highlightVisible();
    }
}

int DiffView::firstMarked() const
{
    for (qsizetype i = 0; i < mLines.size(); i++) {
        if (mLines[i].marked || mLines[i].kind == DiffLine::Note) {
            return int(i);
        }
    }
    return -1;
}

QPair<int, int> DiffView::numbersBetween(int first, int last) const
{
    QPair<int, int> numbers(0, 0);
    for (int i = first; i <= last && i < mLines.size(); i++) {
        if (mLines[i].newNumber > 0) {
            numbers.first = numbers.first ? numbers.first : mLines[i].newNumber;
            numbers.second = mLines[i].newNumber;
        }
    }
    return numbers;
}

QPair<int, int> DiffView::visibleNumbers() const
{
    const int rows = viewport()->height() / std::max(1, fontMetrics().lineSpacing());
    const int first = firstVisibleBlock().blockNumber();
    return numbersBetween(first, first + std::max(0, rows - 1));
}

QPair<int, int> DiffView::selectedNumbers() const
{
    const QTextCursor cursor = textCursor();
    if (!cursor.hasSelection()) {
        return {0, 0};
    }
    const QTextBlock last = document()->findBlock(cursor.selectionEnd());
    // The line that the selection ends before is not a part of it
    const bool before = cursor.selectionEnd() == last.position() && cursor.selectionEnd() > cursor.selectionStart();
    return numbersBetween(document()->findBlock(cursor.selectionStart()).blockNumber(), last.blockNumber() - before);
}

int DiffView::updateDiff(const Diff &diff)
{
    const QList<DiffLine> &lines = diff.lines;
    const qsizetype oldSize = mLines.size(), newSize = lines.size();
    if (oldSize == 0 || newSize == 0) {
        setDiff(diff);
        return newSize > 0 ? 0 : -1;
    }

    // Find the lines at the start and at the end that are the same
    const qsizetype shortest = std::min(oldSize, newSize);
    qsizetype start = 0, end = 0;
    auto same = [](const DiffLine &oldLine, const QTextBlock &block, const DiffLine &newLine) {
        return oldLine.kind == newLine.kind && block.length() == newLine.text.size() + 1
               && block.text() == newLine.text;
    };
    QTextBlock block = document()->firstBlock();
    while (start < shortest && same(mLines[start], block, lines[start])) {
        start++;
        block = block.next();
    }
    block = document()->lastBlock();
    while (end < shortest - start && same(mLines[oldSize - 1 - end], block, lines[newSize - 1 - end])) {
        end++;
        block = block.previous();
    }

    // The first line that the user sees, and where it will be
    const int top = verticalScrollBar()->value();
    qsizetype newTop = top;
    if (top >= oldSize - end) {
        newTop = top + newSize - oldSize;
    } else if (top > start) {
        const DiffLine &line = mLines[top];
        int best = -1;
        for (qsizetype i = start; i < newSize - end; i++) {
            int distance = line.newNumber && lines[i].newNumber ? std::abs(lines[i].newNumber - line.newNumber)
                         : line.oldNumber && lines[i].oldNumber ? std::abs(lines[i].oldNumber - line.oldNumber) : -1;
            if (distance >= 0 && (best < 0 || distance < best)) {
                best = distance;
                newTop = i;
            }
        }
    }

    const bool different = start < oldSize - end || start < newSize - end;
    if (different) {
        QTextCursor cursor(document());
        QString text = joinLines(lines, start, newSize - end);
        const bool hasNew = start < newSize - end;
        if (end > 0) {
            cursor.setPosition(document()->findBlockByNumber(int(start)).position());
            cursor.setPosition(document()->findBlockByNumber(int(oldSize - end)).position(), QTextCursor::KeepAnchor);
            text += hasNew ? u"\n"_s : QString();
        } else {
            if (start > 0) { // From the end of the line before
                const QTextBlock before = document()->findBlockByNumber(int(start) - 1);
                cursor.setPosition(before.position() + before.length() - 1);
                text.prepend(hasNew ? u"\n"_s : QString());
            }
            cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        }
        mLines.clear(); // Nothing is painted with the old ones while the document changes
        cursor.insertText(text);
    }
    mLines = lines;
    for (DiffLine &line : mLines) {
        line.text = QString();
    }
    updateGutter();
    verticalScrollBar()->setValue(int(newTop));
    highlightVisible();
    viewport()->update();
    return different ? int(std::min(start, newSize - 1)) : -1;
}

void DiffView::showLine(int line)
{
    if (line >= 0) {
        // Leave it when it is on the screen already
        const int rows = viewport()->height() / std::max(1, fontMetrics().lineSpacing());
        const int top = verticalScrollBar()->value();
        if (line < top || line > top + rows * 3 / 4) {
            verticalScrollBar()->setValue(std::max(0, line - rows / 4));
        }
    }
}

int DiffView::findFile(const QString &path) const
{
    for (qsizetype i = 0; i < mLines.size(); i++) {
        if (mLines[i].kind == DiffLine::File && document()->findBlockByNumber(int(i)).text() == path) {
            return int(i);
        }
    }
    return -1;
}

QColor DiffView::lineColor(DiffLine::Kind kind) const
{
    const QColor base = palette().color(QPalette::Base);
    const bool dark = isDark(palette());
    switch (kind) {
    case DiffLine::Added: return dark ? QColor(0x1f, 0x3a, 0x29) : QColor(0xe2, 0xf8, 0xe7);
    case DiffLine::Removed: return dark ? QColor(0x47, 0x26, 0x2a) : QColor(0xff, 0xe9, 0xe7);
    case DiffLine::Hunk: return dark ? QColor(0x26, 0x32, 0x42) : QColor(0xe6, 0xf0, 0xfb);
    case DiffLine::File: return dark ? QColor(0x34, 0x4b, 0x69) : QColor(0xbf, 0xd8, 0xf5);
    case DiffLine::Note: return dark ? QColor(0x5c, 0x4b, 0x14) : QColor(0xff, 0xe9, 0x9c);
    case DiffLine::Info: return dark ? base.lighter(130) : base.darker(106);
    default: return QColor();
    }
}

template <typename Function> void DiffView::forVisibleLines(Function function)
{
    QTextBlock block = firstVisibleBlock();
    QRectF rect = blockBoundingGeometry(block).translated(contentOffset());
    while (block.isValid() && block.blockNumber() < mLines.size() && rect.top() < viewport()->height()) {
        function(block, mLines[block.blockNumber()], rect);
        block = block.next();
        rect = blockBoundingGeometry(block).translated(contentOffset());
    }
}

void DiffView::paintEvent(QPaintEvent *event)
{
    {
        QPainter painter(viewport());
        const bool dark = isDark(palette());
        forVisibleLines([&](const QTextBlock &block, const DiffLine &line, const QRectF &rect) {
            QColor color = lineColor(line.kind);
            if (line.marked && !color.isValid()) {
                color = dark ? QColor(0x3b, 0x35, 0x20) : QColor(0xff, 0xf8, 0xdf);
            }
            if (color.isValid()) {
                painter.fillRect(QRectF(0, rect.top(), viewport()->width(), rect.height()), color);
            }
            if (line.markLength > 0 && block.layout()->lineCount() > 0) {
                const QTextLine text = block.layout()->lineAt(0);
                const qreal from = text.cursorToX(line.markStart);
                const qreal to = text.cursorToX(line.markStart + line.markLength);
                const QColor mark = line.kind == DiffLine::Added ? (dark ? QColor(0x2f, 0x6b, 0x43) : QColor(0xa6, 0xec, 0xb6))
                                                                 : (dark ? QColor(0x8a, 0x38, 0x40) : QColor(0xff, 0xbd, 0xb7));
                painter.fillRect(QRectF(rect.left() + from, rect.top(), to - from, rect.height()), mark);
            }
        });
    }
    QPlainTextEdit::paintEvent(event);
}

void DiffView::paintGutter(QPaintEvent *event)
{
    QPainter painter(mGutter);
    painter.fillRect(event->rect(), palette().color(QPalette::Base));
    painter.setFont(font());
    QColor numberColor = palette().color(QPalette::Text);
    numberColor.setAlphaF(0.5f);
    const int space = fontMetrics().horizontalAdvance(u' ');

    forVisibleLines([&](const QTextBlock &, const DiffLine &line, const QRectF &rect) {
        const QColor color = lineColor(line.kind);
        if (color.isValid()) {
            painter.fillRect(QRectF(0, rect.top(), mGutter->width(), rect.height()), color);
        }
        painter.setPen(numberColor);
        auto drawNumber = [&](int number, int right) {
            if (number > 0) {
                painter.drawText(QRectF(right - mNumberWidth, rect.top(), mNumberWidth, rect.height()),
                                 Qt::AlignRight | Qt::AlignVCenter, QString::number(number));
            }
        };
        int left = space;
        if (mHasOldNumbers) {
            drawNumber(line.oldNumber, left + mNumberWidth);
            left += mNumberWidth + space;
        }
        drawNumber(line.newNumber, left + mNumberWidth);
        left += mNumberWidth + space;
        if (line.kind == DiffLine::Added || line.kind == DiffLine::Removed) {
            painter.setPen(palette().color(QPalette::Text));
            painter.drawText(QRectF(left, rect.top(), space, rect.height()),
                             Qt::AlignCenter, line.kind == DiffLine::Added ? u"+"_s : u"−"_s);
        } else if (line.changed) {
            painter.fillRect(QRectF(left + space / 2, rect.top(), 3, rect.height()), QColor(0x3f, 0xb0, 0x5a));
        }
        if (line.marked || line.kind == DiffLine::Note) {
            painter.fillRect(QRectF(0, rect.top(), 4, rect.height()), QColor(0xf0, 0xb4, 0x1e));
        }
    });
}

void DiffView::updateGutter()
{
    int highest = 99;
    mHasOldNumbers = false;
    for (const DiffLine &line : std::as_const(mLines)) {
        mHasOldNumbers = mHasOldNumbers || line.oldNumber > 0 || line.kind == DiffLine::Hunk;
        highest = std::max({highest, line.oldNumber, line.newNumber});
    }
    const int digit = fontMetrics().horizontalAdvance(u'0');
    mNumberWidth = int(QString::number(highest).size()) * digit;
    const int space = fontMetrics().horizontalAdvance(u' ');
    const int width = mLines.isEmpty() ? 0 : (mHasOldNumbers ? 2 : 1) * (mNumberWidth + space) + 3 * space;
    setViewportMargins(width, 0, 0, 0);
    mGutter->setGeometry(contentsRect().left(), contentsRect().top(), width, viewport()->height());
    mGutter->update();
}

void DiffView::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    mGutter->setGeometry(contentsRect().left(), contentsRect().top(), mGutter->width(), viewport()->height());
    highlightVisible();
}

void DiffView::changeEvent(QEvent *event)
{
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) {
        highlightVisible();
    } else if (event->type() == QEvent::ApplicationFontChange) {
        updateFont();
        updateGutter();
    }
}

void DiffView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::BackButton) {
        emit backPressed();
        return;
    } else if (event->button() == Qt::ForwardButton) {
        emit forwardPressed();
        return;
    }
    emit userMoved();
    QPlainTextEdit::mousePressEvent(event);
}

void DiffView::keyPressEvent(QKeyEvent *event)
{
    const int top = verticalScrollBar()->value();
    const int left = horizontalScrollBar()->value();
    QPlainTextEdit::keyPressEvent(event);
    if (top != verticalScrollBar()->value() || left != horizontalScrollBar()->value()) {
        emit userMoved();
    }
}
