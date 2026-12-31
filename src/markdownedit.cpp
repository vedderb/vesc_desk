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

#include "markdownedit.h"
#include "../spelling/spellcheck.h"
#include "highlight.h"
#include "theme.h"
#include <QContextMenuEvent>
#include <QMenu>
#include <QMimeData>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSyntaxHighlighter>
#include <QTextBlock>

using namespace Qt::StringLiterals;

namespace {
constexpr int widest = 900;
constexpr int margin = 12;
// The state of a line in a code block: this, how many of which mark started it, its language, and the state of that
constexpr int inCode = 0x10000;
constexpr int inTildes = 0x20000;
constexpr int marksShift = 18;
constexpr int mostMarks = 63;
} // namespace

class MarkdownEdit::Highlighter : public QSyntaxHighlighter
{
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
    void highlightBlock(const QString &text) override
    {
        const int before = qMax(0, previousBlockState());
        // Only as many marks as at the start of the code end it, or more, with nothing after them
        const QStringView trimmed = QStringView(text).trimmed();
        const QChar mark = trimmed.isEmpty() ? QChar() : trimmed.at(0);
        qsizetype marks = 0;
        while ((mark == u'`' || mark == u'~') && marks < trimmed.size() && trimmed.at(marks) == mark) {
            marks++;
        }
        const int length = int(qMin<qsizetype>(marks, mostMarks));
        const bool isFence = marks < 3 ? false
                             : before & inCode ? bool(before & inTildes) == (mark == u'~') && length >= ((before >> marksShift) & mostMarks)
                                                 && marks == trimmed.size()
                                               : mark == u'~' || !trimmed.sliced(marks).contains(u'`');
        Language language = Language::Markdown;
        quint8 state = 0;
        int next = 0;
        if (isFence) {
            const QString name = trimmed.sliced(marks).trimmed().toString();
            next = before & inCode ? 0 : inCode | int(languageOf(name)) << 8 | length << marksShift | (mark == u'~' ? inTildes : 0);
        } else if (before & inCode) {
            language = Language((before >> 8) & 0xff);
            state = quint8(before);
        }
        QList<StyledPart> parts;
        state = highlightLine(language, text, state, &parts);
        if (!isFence && before & inCode) {
            next = (before & ~0xff) | state;
        }
        for (const StyledPart &part : std::as_const(parts)) {
            QTextCharFormat format;
            format.setForeground(styleColor(part.style, colors().dark));
            if (part.style == Style::Heading) {
                format.setFontWeight(QFont::Bold);
            }
            setFormat(part.start, part.length, format);
        }
        setCurrentBlockState(next);
    }
};

MarkdownEdit::MarkdownEdit(QWidget *parent) : QPlainTextEdit(parent)
{
    setAcceptDrops(false); // They go to the window
    setFrameShape(QFrame::NoFrame);
    document()->setDocumentMargin(margin);
    updateTabWidth();
}

void MarkdownEdit::updateTabWidth()
{
    setTabStopDistance(4 * fontMetrics().horizontalAdvance(u' '));
}

QString MarkdownEdit::text() const
{
    QString text = document()->toRawText();
    return text.replace(QChar::ParagraphSeparator, u'\n');
}

void MarkdownEdit::changeText(const QString &text)
{
    const QString before = this->text();
    const qsizetype shorter = qMin(before.size(), text.size());
    const qsizetype start = std::mismatch(before.cbegin(), before.cbegin() + shorter, text.cbegin()).first - before.cbegin();
    qsizetype end = 0;
    while (end < shorter - start && before[before.size() - 1 - end] == text[text.size() - 1 - end]) {
        end++;
    }
    if (start == before.size() && start == text.size()) {
        return;
    }
    const double top = topLine();
    QTextCursor cursor(document());
    cursor.setPosition(int(start));
    cursor.setPosition(int(before.size() - end), QTextCursor::KeepAnchor);
    cursor.insertText(text.sliced(start, text.size() - end - start));
    showLine(top);
}

void MarkdownEdit::start()
{
    if (!mHighlighter) {
        mHighlighter = new Highlighter(document());
        mHighlighter->rehighlight(); // Now, as it is a change of the document that the user did not make
        mSpelling = new SpellCheck(this, Spelling::Markdown);
        connect(mSpelling, &SpellCheck::markersChanged, this, &MarkdownEdit::updateMarks);
    }
}

void MarkdownEdit::colorsChanged()
{
    if (mHighlighter) {
        mHighlighter->rehighlight();
        updateMarks();
    }
}

void MarkdownEdit::setChanges(const QList<TextPart> &parts)
{
    if (parts != mChanges) {
        mChanges = parts;
        updateMarks();
    }
}

void MarkdownEdit::updateMarks()
{
    QList<QTextEdit::ExtraSelection> marks;
    for (const TextPart &part : std::as_const(mChanges)) {
        QTextEdit::ExtraSelection mark;
        mark.cursor = QTextCursor(document());
        mark.cursor.setPosition(int(part.start));
        mark.cursor.setPosition(int(part.start + part.length), QTextCursor::KeepAnchor);
        mark.format.setBackground(colors().addedMark);
        marks.append(mark);
    }
    setExtraSelections(marks + (mSpelling ? mSpelling->markers() : QList<QTextEdit::ExtraSelection>()));
}

std::pair<int, int> MarkdownEdit::selectedLines() const
{
    const QTextCursor cursor = textCursor();
    if (!cursor.hasSelection()) {
        return {0, 0};
    }
    return {document()->findBlock(cursor.selectionStart()).blockNumber() + 1, document()->findBlock(cursor.selectionEnd() - 1).blockNumber() + 1};
}

double MarkdownEdit::topLine() const
{
    const QTextBlock block = firstVisibleBlock();
    const QRectF rect = blockBoundingGeometry(block).translated(contentOffset());
    return block.blockNumber() + 1 + qBound(0.0, -rect.top() / qMax(1.0, rect.height()), 0.99);
}

void MarkdownEdit::showLine(double line)
{
    const QTextBlock block = document()->findBlockByNumber(qBound(0, int(line) - 1, document()->blockCount() - 1));
    // The scroll bar counts lines as they are wrapped
    verticalScrollBar()->setValue(block.firstLineNumber() + int((line - int(line)) * block.lineCount()));
}

// ---------------------------------------------------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------------------------------------------------

void MarkdownEdit::mark(const QString &marks)
{
    QTextCursor cursor = textCursor();
    if (!cursor.hasSelection()) {
        cursor.select(QTextCursor::WordUnderCursor);
    }
    const int start = cursor.selectionStart(), end = cursor.selectionEnd(), size = int(marks.size());
    const QString all = text();
    const QString selected = all.sliced(start, end - start);
    const bool around = QStringView(all).first(start).endsWith(marks) && QStringView(all).sliced(end).startsWith(marks)
                        && !(size == 1 && marks == u"*" && QStringView(all).first(start).endsWith(u"**"));
    cursor.beginEditBlock();
    if (around) {
        cursor.setPosition(start - size);
        cursor.setPosition(end + size, QTextCursor::KeepAnchor);
        cursor.insertText(selected);
    } else {
        cursor.insertText(marks + selected + marks);
    }
    cursor.endEditBlock();
    const int first = around ? start - size : start + size;
    cursor.setPosition(first);
    cursor.setPosition(first + int(selected.size()), QTextCursor::KeepAnchor);
    setTextCursor(cursor);
    setFocus();
}

void MarkdownEdit::makeLink()
{
    QTextCursor cursor = textCursor();
    const QString selected = cursor.selectedText();
    const bool isAddress = selected.startsWith("http"_L1);
    const int start = cursor.selectionStart();
    cursor.insertText(isAddress ? u"[](%1)"_s.arg(selected) : u"[%1]()"_s.arg(selected));
    // Where the rest of it goes
    cursor.setPosition(isAddress || selected.isEmpty() ? start + 1 : start + int(selected.size()) + 3);
    setTextCursor(cursor);
    setFocus();
}

// The next item starts with the same marker, and an empty one ends the list
bool MarkdownEdit::goOnWithList()
{
    static const QRegularExpression item(u"^(\\s*)(>|[-*+]|(\\d+)([.)]))(\\s+)(\\[[ xX]\\]\\s+)?(.*)$"_s);
    QTextCursor cursor = textCursor();
    const QRegularExpressionMatch match = item.match(cursor.block().text());
    if (cursor.hasSelection() || cursor.block().userState() & inCode || !match.hasMatch()
        || cursor.positionInBlock() < match.capturedStart(7)) {
        return false;
    }
    if (match.captured(7).isEmpty()) {
        cursor.movePosition(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        return true;
    }
    const QString marker = match.captured(3).isEmpty() ? match.captured(2) : QString::number(match.captured(3).toInt() + 1) + match.captured(4);
    cursor.insertText(u'\n' + match.captured(1) + marker + match.captured(5) + (match.captured(6).isEmpty() ? QString() : u"[ ] "_s));
    setTextCursor(cursor);
    ensureCursorVisible();
    return true;
}

void MarkdownEdit::indent(bool more)
{
    QTextCursor cursor = textCursor();
    const QTextBlock last = document()->findBlock(cursor.selectionEnd());
    QTextBlock block = document()->findBlock(cursor.selectionStart());
    cursor.beginEditBlock();
    for (; block.isValid() && block.blockNumber() <= last.blockNumber(); block = block.next()) {
        cursor.setPosition(block.position());
        if (more) {
            cursor.insertText(u"  "_s);
        } else if (const int spaces = block.text().startsWith("  "_L1) ? 2 : block.text().startsWith(u' ') ? 1 : 0; spaces > 0) {
            cursor.setPosition(block.position() + spaces, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
        }
    }
    cursor.endEditBlock();
}

void MarkdownEdit::keyPressEvent(QKeyEvent *event)
{
    static const QRegularExpression item(u"^\\s*([-*+]|\\d+[.)])\\s"_s);
    const bool inList = item.match(textCursor().block().text()).hasMatch();
    if (!isReadOnly()) {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && event->modifiers() == Qt::NoModifier && goOnWithList()) {
            return;
        }
        if (event->key() == Qt::Key_Backtab || (event->key() == Qt::Key_Tab && (textCursor().hasSelection() || inList))) {
            indent(event->key() == Qt::Key_Tab);
            return;
        }
        if (event->matches(QKeySequence::InsertLineSeparator)) {
            textCursor().insertBlock(); // And not the character for it, which only looks like a new line here
            ensureCursorVisible();
            return;
        }
        if (event->key() == Qt::Key_Tab) {
            insertPlainText(u"    "_s);
            return;
        }
    }
    QPlainTextEdit::keyPressEvent(event);
}

// An address on selected text makes a link of it
void MarkdownEdit::insertFromMimeData(const QMimeData *source)
{
    const QString address = source->text().trimmed();
    const QString selected = textCursor().selectedText();
    static const QRegularExpression link(u"^https?://\\S+$"_s);
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator) && !link.match(selected).hasMatch() && link.match(address).hasMatch()) {
        insertPlainText(u"[%1](%2)"_s.arg(selected, address));
        return;
    }
    QPlainTextEdit::insertFromMimeData(source);
}

void MarkdownEdit::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu *menu = createStandardContextMenu(event->pos());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (mSpelling && !isReadOnly()) {
        mSpelling->addToMenu(menu, event->pos());
    }
    menu->popup(event->globalPos());
}

void MarkdownEdit::resizeEvent(QResizeEvent *event)
{
    const int side = qMax(0, (width() - widest) / 2);
    if (viewportMargins().left() != side) {
        setViewportMargins(side, 0, side, 0);
    }
    QPlainTextEdit::resizeEvent(event);
}

bool MarkdownEdit::event(QEvent *event)
{
    // Beside the text, where Qt does nothing with it
    return event->type() == QEvent::Wheel ? viewportEvent(event) : QPlainTextEdit::event(event);
}

void MarkdownEdit::changeEvent(QEvent *event)
{
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        updateTabWidth();
    }
}
