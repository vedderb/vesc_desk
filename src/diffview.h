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

#ifndef DIFFVIEW_H
#define DIFFVIEW_H

#include "diff.h"
#include <QPlainTextEdit>
#include <QSet>

class QPushButton;

// Shows a diff with line numbers and colors. The colors are painted for the lines that can be seen and are not a part of
// the document, which keeps long diffs small and fast.
class DiffView : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit DiffView(QWidget *parent = nullptr);

    enum Side { Both, Before, Now }; // Which line numbers it has
    void setSide(Side side);

    void clearDiff(const QString &message);
    // For a new version of the diff that is shown. Only the lines that are different are replaced, and those that the
    // user sees stay where they are. Returns the first line that is different, or -1.
    int updateDiff(const Diff &diff);
    void setDiff(const Diff &diff); // For another one

    void showLine(int line); // With some lines before it

    // A line that is wrapped has several rows. The scroll bar counts rows, and all else lines.
    int topLine() const;
    void setTopLine(int line);
    int rowOf(int line) const; // The first one
    double rowAt(double line) const; // Also for a part of a line
    double lineAt(double row) const;
    bool isLayingOut() const { return mLayingOut; } // The scroll bar moves then, but not by the user
    bool isWrapped() const { return lineWrapMode() == WidgetWidth; }
    // Empty rows at the end of the lines, for a side by side where the lines on the other side need more of them
    QList<int> rowsOfText() const; // Without the empty ones
    void setRows(const QList<int> &rows);
    int firstMarked() const; // The first line of the range that is pointed out, or -1
    QPair<int, int> visibleNumbers() const; // Line numbers of the new file, 0 when there are none
    QPair<int, int> selectedNumbers() const;

    // What a comment is about: the selected lines, or the one with the cursor
    struct Selection {
        QString file; // Only when there are several in the text
        int firstLine = 0, lastLine = 0; // In the new file. The next line there when all of them were removed.
        QString code;
        QRect rect; // In the view
    };
    Selection selection() const;
    QString selectedText() const;
    void clearSelection(); // Without going to where it was
    void hideCommentButton();
    void setCommentable(bool commentable) { mCommentable = commentable; } // Otherwise there is no button for it
    double topOf(int line) const; // In the view, also when the line is outside it
    void setGaps(const QList<int> &gaps); // Lines before which only the other side has something
    bool hasNumber(int number) const; // Of a line in the new file
    int findNumber(const QString &text, int near) const; // Of the closest line with this text, 0 when there is none

    struct Range { QString file; int first, last; };
    void setCommented(const QList<Range> &ranges); // The lines get a mark
    int findFile(const QString &path) const; // The line with its header, or -1
    QString fileAt(int line) const; // Empty when there are no headers
    int findNumberIn(const QString &file, int number) const; // The first line from this number on, or -1. The file can be empty.
    const QList<DiffLine> &lines() const { return mLines; } // Without their text
    int findNumberBefore(const QString &file, int number) const; // The line that had this number before the change, or -1

    // Which of the lines that are left out at a hunk a button there shows: some above the change below it, some below the one
    // above it, or all of them
    enum More { NoMore, Above, Below, All };
    ShownLines moreAt(int line, More which) const; // Without a file name when it is the only one
    QPair<More, More> buttonsAt(int line) const; // From the left
    QRect moreButton(int line, int place) const; // In the numbers beside the text, the left one is 0

    void highlightVisible(); // Also after the colors changed

signals:
    void commentWanted();
    void userMoved(); // The user scrolled or clicked
    void backPressed(); // On the mouse
    void forwardPressed();
    void viewMoved(); // The lines are at another place in it
    void resized(); // Wrapped lines can have other rows
    void moreWanted(const ShownLines &lines, bool above); // Which are above or below what was there

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    QMimeData *createMimeDataFromSelection() const override;

private:
    class Gutter;
    void paintGutter(QPaintEvent *event);
    void updateGutter();
    void layOutLines();
    void selectLines(int y, bool extend); // With the mouse on the numbers
    QPair<int, int> buttonUnder(const QPoint &pos) const; // The line and which button it is. Without one the line is -1.
    void paintMore(QPainter &painter, int line);
    QString moreTip(int line, More which) const;
    void placeCommentButton();
    void moved();
    QPair<int, int> selectedBlocks() const;
    void updateTabWidth();
    QPair<int, int> numbersBetween(int first, int last) const;
    QColor lineColor(DiffLine::Kind kind) const;
    template <typename Function> void forVisibleLines(Function function);

    QPushButton *mCommentButton; // Beside the selection
    bool mCommentable = true;
    bool mCommentButtonDone = false; // It was used for this selection
    QSet<int> mCommented; // Numbers of the blocks
    int mFirstSelected = 0;
    QPair<int, int> mHovered{-1, 0}; // As from buttonUnder
    QList<DiffLine> mLines; // As many as there are lines in the document, or none
    QWidget *mGutter;
    int mNumberWidth = 0;
    bool mHasOldNumbers = false;
    Side mSide = Both;
    bool mLayingOut = false;
    QList<int> mGaps;
    void paintGaps(QPainter &painter, int width);
};

#endif // DIFFVIEW_H
