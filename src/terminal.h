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

#ifndef TERMINAL_H
#define TERMINAL_H

#include <QAbstractScrollArea>
#include <QDragMoveEvent>
#include <QElapsedTimer>
#include <QHash>
#include <QRawFont>
#include <QTimer>
#include <array>
#include <functional>
#include <vterm.h>

// Shows what a program writes as a terminal such as xterm does, and has what the user types for it. libvterm knows the control
// sequences, and this draws the result and keeps the lines that scrolled away. See Shell for the program.
class Terminal : public QAbstractScrollArea
{
    Q_OBJECT

public:
    explicit Terminal(QWidget *parent = nullptr);
    ~Terminal() override;

    void receive(const QByteArray &bytes); // From the program
    QByteArray save(); // All that is needed to go on in another terminal, for the same program
    bool restore(const QByteArray &saved); // In place of what is there
    bool isComplete() const; // And not in the middle of a character or a control sequence
    void paste(const QString &text); // As the user does
    bool takesLines() const; // The program knows what is pasted, and does not take each line as if Enter was pressed
    QSize cells() const { return {mColumns, mRows}; }
    QSize fittingCells() const; // That there is room for
    // The program can only have one size. When another window decides it there is empty space here, or a part can not be seen.
    // Without a size it is as many as fit again.
    void setFixedCells(QSize cells);
    void setIsCopy() { mIsCopy = true; } // Of one in another window, which gives the program the answers that it asks for
    QString text() const; // All of it, with what scrolled away
    bool isUpToDate() const { return !mFrameTimer.isActive() && !mSizeTimer.isActive(); } // For the tests, as it is drawn a bit later
    QString selectedText() const;
    void copy() const;
    void reset(); // When a program left it in a strange state
    void colorsChanged();
    QSize minimumSizeHint() const override { return {60, 1}; }
    // Shift+Enter is only something else than Enter in programs, as shells do not know it
    void setIsInShell(const std::function<bool()> &isInShell) { mIsInShell = isInShell; }

signals:
    void typed(const QByteArray &bytes); // For the program, also what it asked the terminal for
    void used(); // The user typed, pasted or dropped something
    void cellsChanged(QSize cells);
    void fittingChanged(QSize cells);
    void wasReset(); // Not by the program
    void resetWanted(); // Of a copy
    void bell();
    void linkClicked(const QString &link); // With Ctrl. An address, or a file with or without a line
    void nextWanted(int step); // Another terminal

protected:
    bool event(QEvent *event) override;
    bool viewportEvent(QEvent *event) override;
    bool focusNextPrevChild(bool) override { return false; } // Tab is for the program
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void changeEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override { event->acceptProposedAction(); }
    void dropEvent(QDropEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    void makeTerm();
    enum Style : quint16 { Bold = 1, Italic = 2, Dim = 4, Strike = 8, Reverse = 16, Concealed = 32, Underline = 64, TwoUnderlines = 128 };
    struct Cell {
        char32_t text = 0; // A character, a number of one of mClusters above the last character that there is, or 0
        quint32 front = 0, back = 0; // 0 is the normal one, then an index and then a color, see toColor()
        quint16 style = 0;
        quint16 width = 1; // 0 when it belongs to a wide one before it
        bool operator==(const Cell &) const = default;
    };
    struct Line {
        QList<Cell> cells; // Without empty ones at the end, unless it goes on
        bool goesOn = false; // In the next line, as it was too long
        bool operator==(const Line &) const = default;
    };
    struct Place {
        qint64 row = 0; // From the first line that there ever was
        int column = 0;
        auto operator<=>(const Place &) const = default;
    };
    struct Font {
        QFont font;
        QRawFont raw;
        QHash<char32_t, quint32> glyphs;
    };

    // Called by libvterm
    static const VTermScreenCallbacks &callbacks();
    void propertyChanged(VTermProp property, const VTermValue &value);
    void pushLine(const VTermScreenCell *cells, int count);
    bool popLine(VTermScreenCell *cells, int count);
    qsizetype wrapHistory(qsizetype top); // For the number of columns. Returns where the line at the top is then
    void clearHistory();
    void answerColor(int command, const VTermStringFragment &part);
    bool changeKeyMode(char leader, int first, int second);
    int &keyMode() { return mKeyModes[mAlternate].last(); }
    QByteArray unambiguousKey(const QKeyEvent *event) const; // Empty when it is as usual

    void answer(const QByteArray &bytes); // What the program asked the terminal for, or keys that libvterm knows
    int hiddenRows() const; // At the top of the screen, when there is no room for all of it
    QByteArray toBytes(bool alternate); // What gives the same rows
    Cell fromScreen(const VTermScreenCell &cell);
    void toScreen(const Cell &cell, VTermScreenCell &to) const;
    QString toText(char32_t text) const;
    QColor toColor(quint32 color, bool front) const;
    QString lineText(const Line &line, int from, int to) const;

    void updateFont();
    void updateCells(); // How many fit
    void schedule();
    void updateScreen(); // Takes over what changed
    void updateScrollBar(bool toEnd);
    void drawText(QPainter *painter, const QRect &rect, const QString &text, const Font &font, const QColor &color);
    void drawLine(QPainter *painter, qint64 row, int y);

    qint64 rowCount() const { return mHistory.size() + mScreen.size(); }
    const Line *line(qint64 row) const;
    qint64 firstRow() const; // That is shown
    QRect cellRect(int row, int column, int width = 1) const; // Row 0 is the first one that is shown
    Place placeAt(const QPoint &pos, bool between) const;
    void select(const Place &from, const Place &to);
    void clearSelection();
    void selectAround(const Place &place, int clicks); // The word or the line
    void noticeReset();
    QString linkAt(const QPoint &pos) const; // Also when it goes on in the next line
    bool isForProgram(Qt::KeyboardModifiers modifiers) const; // And not to select something
    void sendMouse(const QPoint &pos, int button, bool pressed, Qt::KeyboardModifiers modifiers);
    bool isForWindow(const QKeyEvent *event) const; // Shortcuts that also work here
    void send(const QByteArray &bytes); // What was typed
    void copySelection() const; // For the middle button of the mouse

    VTerm *mTerm = nullptr;
    VTermScreen *mTermScreen = nullptr;
    bool mIsCopy = false;
    bool mReceiving = false;
    QSize mFixedCells;
    int mHidden = 0; // One can scroll to them
    QSize mFittingCells; // That was told last
    int mColumns = 80;
    int mRows = 24;
    QList<Line> mHistory;
    QList<Line> mScreen; // As it was drawn the last time
    qint64 mScreenRow = 0; // The row of its first line then
    qint64 mRemoved = 0; // Lines before those in the history
    QList<QString> mClusters; // Characters that are made of several
    QHash<QString, char32_t> mClusterNumbers;
    int mPushed = -1; // While the size changes: how many lines went to the history
    int mNewColumns = 0; // The number of them after it
    QList<bool> mPopped; // The lines that came back from there meanwhile, the last one first, and whether they go on
    int mDirtyFrom = 0; // Rows of the screen
    int mDirtyTo = 0;

    std::array<Font, 4> mFonts; // Normal, bold, italic and both
    int mCellWidth = 8;
    int mCellHeight = 16;
    int mBaseline = 12;

    QTimer mFrameTimer;
    QTimer mSizeTimer;
    bool mWaitsForAll = false; // The program says when it has written all of a new picture
    VTermPos mCursor = {0, 0};
    bool mCursorVisible = true;
    int mCursorShape = VTERM_PROP_CURSORSHAPE_BLOCK;
    int mMouse = VTERM_PROP_MOUSE_NONE;
    bool mAlternate = false; // A program that uses the whole screen, without history
    QByteArray mColorQuestion;
    std::array<QList<int>, 2> mKeyModes{QList<int>{0}, QList<int>{0}}; // What programs asked for, without and with the whole screen
    int mResets = 0; // That are known, as programs can do that too
    QString mComposed; // With dead keys and input methods

    Place mSelectionStart, mSelectionEnd; // The same when nothing is selected
    Place mPressed;
    int mClicks = 0;
    QElapsedTimer mSinceClick;
    Qt::MouseButtons mPressedButtons; // That the program was told about
    int mWheel = 0;
    std::function<bool()> mIsInShell;
};

#endif // TERMINAL_H
