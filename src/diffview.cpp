#include "diffview.h"
#include <QFontDatabase>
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
    const bool dark = base.lightness() < 128;
    switch (kind) {
    case DiffLine::Added: return dark ? QColor(0x1f, 0x3a, 0x29) : QColor(0xe2, 0xf8, 0xe7);
    case DiffLine::Removed: return dark ? QColor(0x47, 0x26, 0x2a) : QColor(0xff, 0xe9, 0xe7);
    case DiffLine::Hunk: return dark ? QColor(0x26, 0x32, 0x42) : QColor(0xe6, 0xf0, 0xfb);
    case DiffLine::File: return dark ? QColor(0x34, 0x4b, 0x69) : QColor(0xbf, 0xd8, 0xf5);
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
        const bool dark = palette().color(QPalette::Base).lightness() < 128;
        forVisibleLines([&](const QTextBlock &block, const DiffLine &line, const QRectF &rect) {
            const QColor color = lineColor(line.kind);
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
        drawNumber(line.oldNumber, space + mNumberWidth);
        drawNumber(line.newNumber, 2 * space + 2 * mNumberWidth);
        if (line.kind == DiffLine::Added || line.kind == DiffLine::Removed) {
            painter.setPen(palette().color(QPalette::Text));
            painter.drawText(QRectF(3 * space + 2 * mNumberWidth, rect.top(), space, rect.height()),
                             Qt::AlignCenter, line.kind == DiffLine::Added ? u"+"_s : u"−"_s);
        }
    });
}

void DiffView::updateGutter()
{
    int highest = 99;
    for (const DiffLine &line : std::as_const(mLines)) {
        highest = std::max({highest, line.oldNumber, line.newNumber});
    }
    const int digit = fontMetrics().horizontalAdvance(u'0');
    mNumberWidth = int(QString::number(highest).size()) * digit;
    const int width = mLines.isEmpty() ? 0 : 2 * mNumberWidth + 5 * fontMetrics().horizontalAdvance(u' ');
    setViewportMargins(width, 0, 0, 0);
    mGutter->setGeometry(contentsRect().left(), contentsRect().top(), width, viewport()->height());
    mGutter->update();
}

void DiffView::resizeEvent(QResizeEvent *event)
{
    QPlainTextEdit::resizeEvent(event);
    mGutter->setGeometry(contentsRect().left(), contentsRect().top(), mGutter->width(), viewport()->height());
}

void DiffView::changeEvent(QEvent *event)
{
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::ApplicationFontChange) {
        updateFont();
        updateGutter();
    }
}

void DiffView::mousePressEvent(QMouseEvent *event)
{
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
