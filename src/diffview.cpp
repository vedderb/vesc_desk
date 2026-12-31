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
#include "theme.h"
#include "tooltips.h"
#include <QAbstractTextDocumentLayout>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QTextBlock>
#include <QToolTip>
#include <QHelpEvent>

using namespace Qt::StringLiterals;

// An empty row at the end of a line. It does not come from a file, as cleanText replaces it there.
constexpr QChar emptyRow = QChar::LineSeparator;

static int emptyRows(const QTextBlock &block)
{
    const QString text = block.text();
    qsizetype count = 0;
    while (count < text.size() && text[text.size() - 1 - count] == emptyRow) {
        count++;
    }
    return int(count);
}

static QString textOf(const QTextBlock &block)
{
    return block.text().remove(emptyRow);
}

class DiffView::Gutter : public QWidget
{
public:
    explicit Gutter(DiffView *view) : QWidget(view), mView(view)
    {
        setObjectName(u"gutter"_s);
        setMouseTracking(true);
    }

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ToolTip) {
            const auto *help = static_cast<QHelpEvent *>(event);
            const auto [line, place] = mView->buttonUnder(help->pos());
            const auto buttons = mView->buttonsAt(line);
            QToolTip::showText(help->globalPos(), line < 0 ? QString() : inLines(mView->moreTip(line, place == 0 ? buttons.first : buttons.second)), this,
                               mView->moreButton(line, place));
            return true;
        }
        return QWidget::event(event);
    }
    void hover(const QPair<int, int> &button)
    {
        if (button != mView->mHovered) {
            mView->mHovered = button;
            setCursor(button.first >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }
    }
    void leaveEvent(QEvent *) override { hover({-1, 0}); }
    void paintEvent(QPaintEvent *event) override { mView->paintGutter(event); }
    void wheelEvent(QWheelEvent *event) override { mView->wheelEvent(event); }
    void mousePressEvent(QMouseEvent *event) override
    {
        const auto [line, place] = mView->buttonUnder(event->pos());
        mPressed = line >= 0;
        if (event->button() == Qt::LeftButton && line >= 0) {
            const auto buttons = mView->buttonsAt(line);
            const More which = place == 0 ? buttons.first : buttons.second;
            emit mView->moreWanted(mView->moreAt(line, which), which == Above);
        } else if (event->button() == Qt::LeftButton) {
            mView->selectLines(event->pos().y(), event->modifiers() & Qt::ShiftModifier);
        }
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!(event->buttons() & Qt::LeftButton)) {
            hover(mView->buttonUnder(event->pos()));
        } else if (!mPressed) {
            mView->selectLines(event->pos().y(), true);
        }
    }
    void mouseReleaseEvent(QMouseEvent *) override { mView->placeCommentButton(); }

private:
    DiffView *mView;
    bool mPressed = false; // On a button
};

DiffView::DiffView(QWidget *parent) : QPlainTextEdit(parent), mGutter(new Gutter(this))
{
    setReadOnly(true);
    setUndoRedoEnabled(false);
    setLineWrapMode(NoWrap);
    setFrameShape(NoFrame);
    document()->setDocumentMargin(2);
    updateTabWidth();

    mCommentButton = new QPushButton(tr("Comment"), viewport());
    mCommentButton->setToolTip(tr("Write something about these lines for an agent (Ctrl+M)"));
    mCommentButton->setFocusPolicy(Qt::NoFocus);
    mCommentButton->setCursor(Qt::ArrowCursor);
    mCommentButton->setProperty("primary", true);
    mCommentButton->hide();
    connect(mCommentButton, &QPushButton::clicked, this, &DiffView::commentWanted);
    connect(this, &QPlainTextEdit::selectionChanged, this, [this]() {
        mCommentButtonDone = false;
        placeCommentButton();
    });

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

void DiffView::setSide(Side side)
{
    if (side != mSide) {
        mSide = side;
        updateGutter();
    }
}

double DiffView::topOf(int line) const
{
    const QTextBlock first = firstVisibleBlock();
    const QRectF rect = blockBoundingGeometry(first).translated(contentOffset()); // All rows are as high
    return rect.top() + (rowOf(line) - first.firstLineNumber()) * rect.height() / std::max(1, first.lineCount());
}

int DiffView::topLine() const
{
    return firstVisibleBlock().blockNumber();
}

void DiffView::setTopLine(int line)
{
    verticalScrollBar()->setValue(rowOf(line));
}

int DiffView::rowOf(int line) const
{
    const QTextBlock block = document()->findBlockByNumber(line);
    return block.isValid() ? block.firstLineNumber() : line < 0 ? 0 : document()->lineCount();
}

double DiffView::rowAt(double line) const
{
    const QTextBlock block = document()->findBlockByNumber(int(line));
    return line < 0 ? line : block.isValid() ? block.firstLineNumber() + (line - int(line)) * block.lineCount()
           : document()->lineCount() + line - blockCount();
}

double DiffView::lineAt(double row) const
{
    const QTextBlock block = document()->findBlockByLineNumber(int(row));
    return row < 0 ? row : row < document()->lineCount() && block.isValid()
           ? block.blockNumber() + (row - block.firstLineNumber()) / std::max(1, block.lineCount()) : blockCount() + row - document()->lineCount();
}

QList<int> DiffView::rowsOfText() const
{
    QList<int> rows;
    rows.reserve(blockCount());
    for (QTextBlock block = document()->firstBlock(); block.isValid(); block = block.next()) {
        rows.append(block.lineCount() - emptyRows(block));
    }
    return rows;
}

void DiffView::setRows(const QList<int> &rows)
{
    const int top = topLine(), rowInTop = verticalScrollBar()->value() - rowOf(top);
    bool changed = false;
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    int i = 0;
    for (QTextBlock block = document()->firstBlock(); block.isValid() && i < rows.size(); block = block.next(), i++) {
        const int now = emptyRows(block), wanted = rows[i] - block.lineCount() + now;
        if (now != wanted) {
            const int end = block.position() + block.length() - 1;
            cursor.setPosition(end - now);
            cursor.setPosition(end, QTextCursor::KeepAnchor);
            cursor.insertText(QString(std::max(0, wanted), emptyRow));
            changed = true;
        }
    }
    cursor.endEditBlock();
    if (changed) {
        layOutLines();
        verticalScrollBar()->setValue(rowOf(top) + rowInTop);
        highlightVisible();
    }
}

// Lines are otherwise only wrapped when they are seen, and count as one row until then
void DiffView::layOutLines()
{
    if (isWrapped()) {
        const QScopedValueRollback layingOut(mLayingOut, true);
        QAbstractTextDocumentLayout *layout = document()->documentLayout();
        {
            const QSignalBlocker blocker(layout); // Or the scroll bar moves for each line
            for (QTextBlock block = document()->firstBlock(); block.isValid(); block = block.next()) {
                blockBoundingRect(block);
            }
        }
        emit layout->documentSizeChanged(layout->documentSize());
    }
}

void DiffView::setGaps(const QList<int> &gaps)
{
    mGaps = gaps;
    viewport()->update();
    mGutter->update();
}

void DiffView::paintGaps(QPainter &painter, int width)
{
    for (const int line : std::as_const(mGaps)) {
        const double top = topOf(line);
        if (top > -2 && top < viewport()->height() + 2) {
            painter.fillRect(QRectF(0, top - 1, width, 2), mSide == Before ? colors().addedMark : colors().removedMark);
        }
    }
}

void DiffView::updateTabWidth()
{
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
    mGaps.clear();
    mCommented.clear();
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
    mLines.clear(); // Nothing is painted with the old ones while the document changes
    setLineWrapMode(diff.wrap ? WidgetWidth : NoWrap);
    mLines = diff.lines;
    setPlainText(joinLines(diff.lines, 0, diff.lines.size()));
    for (DiffLine &line : mLines) {
        line.text = QString(); // The document has it
    }
    updateGutter();
    layOutLines();
    highlightVisible();
}

// The document only gets the formats of the lines that were seen
void DiffView::highlightVisible()
{
    if (mLines.isEmpty()) {
        return;
    }
    const bool dark = colors().dark;
    int first = -1, end = 0;
    QTextBlock block = firstVisibleBlock();
    const int rows = viewport()->height() / std::max(1, fontMetrics().height()) + 2;
    for (int i = 0; i < rows && block.isValid() && block.blockNumber() < mLines.size(); i++, block = block.next()) {
        const DiffLine &line = mLines[block.blockNumber()];
        const bool bold = line.kind == DiffLine::File || line.kind == DiffLine::Note;
        // What the formats were made for is remembered in the block
        const int wanted = 1 + dark + 2 * (bold || line.kind == DiffLine::Hunk) + 4 * int(line.language) + 256 * line.state;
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
        if (bold || line.kind == DiffLine::Hunk) {
            QTextLayout::FormatRange range;
            range.start = 0;
            range.length = block.length();
            range.format.setForeground(bold ? colors().title : colors().muted);
            range.format.setFontWeight(bold ? QFont::Bold : QFont::Normal);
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
    moved();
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
    return numbersBetween(topLine(), int(lineAt(verticalScrollBar()->value() + std::max(0, rows - 1))));
}

QPair<int, int> DiffView::selectedBlocks() const
{
    const QTextCursor cursor = textCursor();
    const QTextBlock last = document()->findBlock(cursor.selectionEnd());
    // The line that the selection ends before is not a part of it
    const bool before = cursor.hasSelection() && cursor.selectionEnd() == last.position();
    return {document()->findBlock(cursor.selectionStart()).blockNumber(), last.blockNumber() - before};
}

QPair<int, int> DiffView::selectedNumbers() const
{
    const QPair<int, int> blocks = selectedBlocks();
    return textCursor().hasSelection() ? numbersBetween(blocks.first, blocks.second) : QPair<int, int>(0, 0);
}

DiffView::Selection DiffView::selection() const
{
    Selection selection;
    const QPair<int, int> blocks = selectedBlocks();
    QTextBlock block = document()->findBlockByNumber(blocks.first);
    QStringList code;
    for (int i = blocks.first; i <= blocks.second && i < mLines.size(); i++, block = block.next()) {
        const DiffLine::Kind kind = mLines[i].kind;
        if (kind == DiffLine::Added || kind == DiffLine::Removed || kind == DiffLine::Context) {
            code.append((kind == DiffLine::Added ? u"+ "_s : kind == DiffLine::Removed ? u"- "_s : u"  "_s) + textOf(block));
        }
    }
    selection.code = code.join(u'\n');
    const QPair<int, int> numbers = numbersBetween(blocks.first, blocks.second);
    selection.firstLine = numbers.first;
    selection.lastLine = numbers.second;
    for (int i = blocks.second + 1; selection.firstLine == 0 && i < mLines.size() && mLines[i].kind != DiffLine::File; i++) {
        selection.firstLine = selection.lastLine = mLines[i].newNumber;
    }
    selection.file = fileAt(blocks.first);
    const QRectF first = blockBoundingGeometry(document()->findBlockByNumber(blocks.first)).translated(contentOffset());
    const QRectF last = blockBoundingGeometry(document()->findBlockByNumber(blocks.second)).translated(contentOffset());
    selection.rect = first.united(last).toAlignedRect().translated(viewport()->pos());
    return selection;
}

QString DiffView::selectedText() const
{
    return textCursor().selectedText().remove(emptyRow);
}

QMimeData *DiffView::createMimeDataFromSelection() const
{
    auto *data = new QMimeData;
    data->setText(selectedText().replace(QChar::ParagraphSeparator, u'\n'));
    return data;
}

void DiffView::clearSelection()
{
    const int top = verticalScrollBar()->value(), left = horizontalScrollBar()->value();
    QTextCursor cursor = textCursor();
    cursor.clearSelection();
    setTextCursor(cursor); // This scrolls to it
    verticalScrollBar()->setValue(top);
    horizontalScrollBar()->setValue(left);
}

bool DiffView::hasNumber(int number) const
{
    return std::any_of(mLines.cbegin(), mLines.cend(), [number](const DiffLine &line) { return line.newNumber == number; });
}

int DiffView::findNumber(const QString &text, int near) const
{
    int best = 0;
    QTextBlock block = document()->firstBlock();
    for (qsizetype i = 0; i < mLines.size(); i++, block = block.next()) {
        const int number = mLines[i].newNumber;
        if (number > 0 && (best == 0 || std::abs(number - near) < std::abs(best - near)) && textOf(block) == text) {
            best = number;
        }
    }
    return best;
}

void DiffView::setCommented(const QList<Range> &ranges)
{
    QSet<int> commented;
    QString file;
    for (int i = 0; i < mLines.size() && !ranges.isEmpty(); i++) {
        if (mLines[i].kind == DiffLine::File) {
            file = document()->findBlockByNumber(i).text();
        }
        const int number = mLines[i].newNumber;
        for (const Range &range : ranges) {
            if (number >= range.first && number <= range.last && number > 0 && (file.isEmpty() || file == range.file)) {
                commented.insert(i);
            }
        }
    }
    if (commented != mCommented) {
        mCommented = commented;
        mGutter->update();
    }
}

void DiffView::selectLines(int y, bool extend)
{
    emit userMoved();
    const int block = cursorForPosition(QPoint(0, y)).blockNumber();
    mFirstSelected = extend ? mFirstSelected : block;
    const QTextBlock from = document()->findBlockByNumber(std::min(mFirstSelected, block));
    const QTextBlock to = document()->findBlockByNumber(std::max(mFirstSelected, block));
    QTextCursor cursor(document());
    cursor.setPosition(from.position());
    cursor.setPosition(to.position() + to.length() - 1, QTextCursor::KeepAnchor);
    if (cursor.position() == cursor.anchor() && to.next().isValid()) {
        cursor.setPosition(to.next().position(), QTextCursor::KeepAnchor); // An empty line
    }
    setTextCursor(cursor);
}

void DiffView::hideCommentButton()
{
    mCommentButtonDone = true;
    mCommentButton->hide();
}

// After the text of the line where the selection ends, or starts when it was made upwards. It covers no text there.
void DiffView::placeCommentButton()
{
    const bool wanted = mCommentable && textCursor().hasSelection() && !mLines.isEmpty() && !mCommentButtonDone
                        && QGuiApplication::mouseButtons() == Qt::NoButton;
    if (wanted) {
        const QPair<int, int> blocks = selectedBlocks();
        const QTextBlock block = document()->findBlockByNumber(qBound(blocks.first, textCursor().blockNumber(), blocks.second));
        const QRectF line = blockBoundingGeometry(block).translated(contentOffset());
        const QTextLine row = block.layout()->lineForTextPosition(int(textOf(block).size())); // The last one with text
        const qreal textWidth = row.isValid() ? row.naturalTextWidth() : 0;
        const qreal middle = row.isValid() ? line.top() + row.y() + row.height() / 2 : line.center().y();
        const int space = fontMetrics().horizontalAdvance(u' ');
        mCommentButton->adjustSize();
        const QSize size = mCommentButton->size();
        const int x = qRound(line.left() + document()->documentMargin() + textWidth) + 2 * space;
        const int y = qRound(middle - size.height() / 2.0);
        mCommentButton->move(qBound(space, x, qMax(space, viewport()->width() - size.width() - space)),
                             qBound(0, y, qMax(0, viewport()->height() - size.height())));
        mCommentButton->setVisible(line.bottom() > 0 && line.top() < viewport()->height());
    } else {
        mCommentButton->hide();
    }
}

void DiffView::moved()
{
    placeCommentButton();
    emit viewMoved();
}

void DiffView::mouseReleaseEvent(QMouseEvent *event)
{
    QPlainTextEdit::mouseReleaseEvent(event);
    placeCommentButton();
}

void DiffView::contextMenuEvent(QContextMenuEvent *event)
{
    if (const QTextCursor clicked = cursorForPosition(event->pos()); event->reason() == QContextMenuEvent::Mouse
        && (clicked.position() < textCursor().selectionStart() || clicked.position() > textCursor().selectionEnd())) {
        setTextCursor(clicked); // What is in the menu is about this line
    }
    QMenu *menu = createStandardContextMenu();
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto *comment = new QAction(tr("Comment…\tCtrl+M"), menu);
    comment->setEnabled(!selection().code.isEmpty());
    connect(comment, &QAction::triggered, this, &DiffView::commentWanted);
    menu->insertAction(menu->actions().value(0), comment);
    menu->popup(event->globalPos());
}

int DiffView::updateDiff(const Diff &diff)
{
    const QList<DiffLine> &lines = diff.lines;
    const qsizetype oldSize = mLines.size(), newSize = lines.size();
    if (oldSize == 0 || newSize == 0) {
        setDiff(diff);
        return newSize > 0 ? 0 : -1;
    }
    setLineWrapMode(diff.wrap ? WidgetWidth : NoWrap);
    const int top = topLine(), rowInTop = verticalScrollBar()->value() - rowOf(top);

    // Find the lines at the start and at the end that are the same
    const qsizetype shortest = std::min(oldSize, newSize);
    qsizetype start = 0, end = 0;
    auto same = [](const DiffLine &oldLine, const QTextBlock &block, const DiffLine &newLine) {
        return oldLine.kind == newLine.kind && block.length() > newLine.text.size() && textOf(block) == newLine.text;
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
        if (hasNew) {
            document()->findBlockByNumber(int(start)).setUserState(-1); // The one that was there before can have its colors
        }
    }
    mLines = lines;
    for (DiffLine &line : mLines) {
        line.text = QString();
    }
    updateGutter();
    layOutLines();
    verticalScrollBar()->setValue(rowOf(int(newTop)) + rowInTop);
    highlightVisible();
    viewport()->update();
    return different ? int(std::min(start, newSize - 1)) : -1;
}

void DiffView::showLine(int line)
{
    if (line >= 0) {
        // Leave it when it is on the screen already
        const int rows = viewport()->height() / std::max(1, fontMetrics().lineSpacing());
        const int top = verticalScrollBar()->value(), row = rowOf(line);
        if (row < top || row > top + rows * 3 / 4) {
            verticalScrollBar()->setValue(std::max(0, row - rows / 4));
        }
    }
}

int DiffView::findFile(const QString &path) const
{
    const QString text = inOneLine(path);
    for (qsizetype i = 0; i < mLines.size(); i++) {
        if (mLines[i].kind == DiffLine::File && document()->findBlockByNumber(int(i)).text() == text) {
            return int(i);
        }
    }
    return -1;
}

QString DiffView::fileAt(int line) const
{
    for (int i = std::min(line, int(mLines.size()) - 1); i >= 0; i--) {
        if (mLines[i].kind == DiffLine::File) {
            return document()->findBlockByNumber(i).text();
        }
    }
    return QString();
}

int DiffView::findNumberIn(const QString &file, int number) const
{
    for (qsizetype i = file.isEmpty() ? 0 : std::max(0, findFile(file)); i < mLines.size(); i++) {
        if (mLines[i].newNumber >= number) {
            return int(i);
        }
    }
    return -1;
}

int DiffView::findNumberBefore(const QString &file, int number) const
{
    const int first = file.isEmpty() ? 0 : findFile(file);
    for (qsizetype i = std::max(0, first); first >= 0 && number > 0 && i < mLines.size() && (i == first || mLines[i].kind != DiffLine::File); i++) {
        if (mLines[i].oldNumber == number) {
            return int(i);
        }
    }
    return -1;
}

// ---- More lines around the changes ----

constexpr int linesMore = 10; // With each click
constexpr int linesMoreAll = 15; // When there are not more than this they are all shown

QPair<DiffView::More, DiffView::More> DiffView::buttonsAt(int line) const
{
    if (line < 0 || line >= mLines.size() || mLines[line].hidden == 0) {
        return {NoMore, NoMore};
    }
    const bool isStart = line == 0 || mLines[line - 1].kind != DiffLine::Context;
    const bool isEnd = line == mLines.size() - 1 || mLines[line + 1].kind == DiffLine::File;
    const bool isFew = mLines[line].hidden > 0 && mLines[line].hidden <= linesMoreAll;
    return isStart ? std::pair(Above, NoMore) : isEnd ? std::pair(Below, NoMore) : isFew ? std::pair(All, NoMore) : std::pair(Below, Above);
}

ShownLines DiffView::moreAt(int line, More which) const
{
    const int hidden = mLines[line].hidden, count = hidden > 0 && hidden <= linesMoreAll ? hidden : linesMore;
    int next = line + 1;
    while (which == Above && next < mLines.size() - 1 && mLines[next].oldNumber == 0) {
        next++; // A note
    }
    const int from = which == Above ? mLines[next].oldNumber - count : mLines[line - 1].oldNumber + 1;
    return {fileAt(line), from, from + count - 1};
}

QString DiffView::moreTip(int line, More which) const
{
    const int hidden = mLines[line].hidden;
    const ShownLines lines = moreAt(line, which);
    const int count = lines.last - lines.first + 1;
    return hidden == 1 ? tr("Show the line that is left out here") : hidden == count ? tr("Show the %1 lines that are left out here").arg(count)
         : (which == Above ? tr("%1 more lines above the change below") : tr("%1 more lines below the change above")).arg(count)
           + (hidden > 0 ? tr(", of %1 that are left out").arg(hidden) : QString());
}

QRect DiffView::moreButton(int line, int place) const
{
    if (line < 0) {
        return QRect();
    }
    const int size = fontMetrics().lineSpacing(), space = fontMetrics().horizontalAdvance(u' ');
    return QRect(space / 2 + place * (size + space), qRound(topOf(line)), size + space / 2, size);
}

QPair<int, int> DiffView::buttonUnder(const QPoint &pos) const
{
    const int line = mLines.isEmpty() ? -1 : cursorForPosition(QPoint(0, pos.y())).blockNumber();
    const auto buttons = buttonsAt(line);
    for (int place = 0; place < 2; place++) {
        if ((place == 0 ? buttons.first : buttons.second) != NoMore && moreButton(line, place).contains(pos)) {
            return {line, place};
        }
    }
    return {-1, 0};
}

// Arrows to where the lines come
void DiffView::paintMore(QPainter &painter, int line)
{
    const auto buttons = buttonsAt(line);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    for (int place = 0; place < 2; place++) {
        const More which = place == 0 ? buttons.first : buttons.second;
        if (which == NoMore) {
            continue;
        }
        const bool isHovered = mHovered == std::pair(line, place);
        const QRectF rect = QRectF(moreButton(line, place)).adjusted(0.5, 1.5, -0.5, -1.5);
        painter.setPen(isHovered ? colors().accentFill : colors().lineStrong);
        painter.setBrush(isHovered ? colors().accentFill : colors().raised);
        painter.drawRoundedRect(rect, 3, 3);
        painter.setPen(QPen(isHovered ? QColor(Qt::white) : colors().text, rect.height() / 11, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const double x = rect.center().x(), y = rect.center().y(), part = rect.height() / 5;
        const auto arrow = [&](double tip, double back) { // From its line to its tip
            painter.drawLine(QPointF(x, y + back), QPointF(x, y + tip));
            const double side = tip < back ? part : -part;
            painter.drawPolyline(QPolygonF{QPointF(x - part, y + tip + side), QPointF(x, y + tip), QPointF(x + part, y + tip + side)});
        };
        if (which == All) {
            arrow(-1.8 * part, 0);
            arrow(1.8 * part, 0);
        } else {
            arrow((which == Above ? -1.6 : 1.6) * part, (which == Above ? 1.6 : -1.6) * part);
        }
    }
    painter.restore();
}

QColor DiffView::lineColor(DiffLine::Kind kind) const
{
    const Colors &c = colors();
    switch (kind) {
    case DiffLine::Added: return c.addedLine;
    case DiffLine::Removed: return c.removedLine;
    case DiffLine::Hunk: return c.hunkLine;
    case DiffLine::File: return c.fileLine;
    case DiffLine::Note: return c.noteRow;
    case DiffLine::Info: return c.infoLine;
    case DiffLine::Blank: return c.infoLine;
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
        forVisibleLines([&](const QTextBlock &block, const DiffLine &line, const QRectF &rect) {
            QColor color = lineColor(line.kind);
            if (line.marked && !color.isValid()) {
                color = colors().markedRow;
            }
            if (color.isValid()) {
                painter.fillRect(QRectF(0, rect.top(), viewport()->width(), rect.height()), color);
            }
            const QColor markColor = line.kind == DiffLine::Added ? colors().addedMark : colors().removedMark;
            for (int i = 0; i < block.layout()->lineCount() && !line.marks.isEmpty(); i++) {
                const QTextLine row = block.layout()->lineAt(i);
                for (const DiffLine::Mark &mark : line.marks) {
                    const int start = std::max(mark.start, row.textStart());
                    const int end = std::min(mark.start + mark.length, row.textStart() + row.textLength());
                    if (start < end) {
                        const qreal from = row.cursorToX(start), to = row.cursorToX(end);
                        painter.fillRect(QRectF(rect.left() + from, rect.top() + row.y(), to - from, row.height()), markColor);
                    }
                }
            }
        });
        paintGaps(painter, viewport()->width());
    }
    QPlainTextEdit::paintEvent(event);
}

void DiffView::paintGutter(QPaintEvent *event)
{
    QPainter painter(mGutter);
    painter.fillRect(event->rect(), colors().well);
    painter.setFont(font());
    const QColor numberColor = colors().disabled;
    const int space = fontMetrics().horizontalAdvance(u' ');

    forVisibleLines([&](const QTextBlock &block, const DiffLine &line, const QRectF &rect) {
        const QColor color = lineColor(line.kind);
        if (color.isValid()) {
            painter.fillRect(QRectF(0, rect.top(), mGutter->width(), rect.height()), color);
        }
        const qreal rowHeight = rect.height() / std::max(1, block.lineCount()); // The numbers are beside the first one
        painter.setPen(numberColor);
        auto drawNumber = [&](int number, int right) {
            if (number > 0) {
                painter.drawText(QRectF(right - mNumberWidth, rect.top(), mNumberWidth, rowHeight),
                                 Qt::AlignRight | Qt::AlignVCenter, QString::number(number));
            }
        };
        int left = space;
        if (mSide == Before || (mSide == Both && mHasOldNumbers)) {
            drawNumber(line.oldNumber, left + mNumberWidth);
            left += mNumberWidth + space;
        }
        if (mSide != Before) {
            drawNumber(line.newNumber, left + mNumberWidth);
            left += mNumberWidth + space;
        }
        if (line.kind == DiffLine::Added || line.kind == DiffLine::Removed) {
            painter.setPen(line.kind == DiffLine::Added ? colors().added : colors().removed);
            painter.drawText(QRectF(left, rect.top(), space, rowHeight),
                             Qt::AlignCenter, line.kind == DiffLine::Added ? u"+"_s : u"−"_s);
        } else if (line.changed) {
            painter.fillRect(QRectF(left + space / 2, rect.top(), 3, rect.height()), colors().changedLine);
        }
        if (line.removedAbove) {
            painter.fillRect(QRectF(left - space / 2, rect.top() - 1, 2 * space, 2), colors().removed);
        }
        if (line.hidden != 0) {
            paintMore(painter, block.blockNumber());
        }
        if (mCommented.contains(block.blockNumber())) {
            painter.fillRect(QRectF(mGutter->width() - 3, rect.top(), 3, rect.height()), colors().accent);
        }
        if (line.marked || line.kind == DiffLine::Note) {
            painter.fillRect(QRectF(0, rect.top(), 4, rect.height()), colors().noteLine);
        }
    });
    paintGaps(painter, mGutter->width());
}

void DiffView::updateGutter()
{
    mHovered = {-1, 0}; // Something else can be there
    int highest = 99;
    mHasOldNumbers = false;
    for (const DiffLine &line : std::as_const(mLines)) {
        mHasOldNumbers = mHasOldNumbers || line.oldNumber > 0 || line.kind == DiffLine::Hunk;
        highest = std::max({highest, line.oldNumber, line.newNumber});
    }
    const int digit = fontMetrics().horizontalAdvance(u'0');
    mNumberWidth = int(QString::number(highest).size()) * digit;
    const int space = fontMetrics().horizontalAdvance(u' ');
    const int width = mLines.isEmpty() ? 0 : (mSide == Both && mHasOldNumbers ? 2 : 1) * (mNumberWidth + space) + 3 * space;
    setViewportMargins(width, 0, 0, 0);
    mGutter->setGeometry(contentsRect().left(), contentsRect().top(), width, viewport()->height());
    mGutter->update();
}

void DiffView::resizeEvent(QResizeEvent *event)
{
    const int top = topLine();
    const bool isStart = verticalScrollBar()->value() == rowOf(top);
    {
        const QScopedValueRollback layingOut(mLayingOut, true);
        QPlainTextEdit::resizeEvent(event);
        if (isWrapped()) {
            layOutLines();
            if (isStart) { // The rows of a line that was partly above are others now
                setTopLine(top);
            }
        }
    }
    mGutter->setGeometry(contentsRect().left(), contentsRect().top(), mGutter->width(), viewport()->height());
    highlightVisible();
    moved();
    emit resized();
}

void DiffView::changeEvent(QEvent *event)
{
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) {
        highlightVisible();
        mGutter->update();
    } else if (event->type() == QEvent::FontChange) {
        updateTabWidth();
        updateGutter();
        // The button gets its new font after this
        QMetaObject::invokeMethod(this, [this]() {
            layOutLines();
            moved();
            emit resized();
        }, Qt::QueuedConnection);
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
