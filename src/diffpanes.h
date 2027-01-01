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

#ifndef DIFFPANES_H
#define DIFFPANES_H

#include "diffview.h"
#include <functional>

class ChangeMap;
class PageView;
class PictureView;

// Between two sides, from what changed at the left to where it is at the right
class ChangeBands : public QWidget
{
public:
    struct Band {
        double leftTop, leftEnd, rightTop, rightEnd; // In this widget
        QColor left, right;
    };
    ChangeBands(const QWidget *beside, const std::function<QList<Band>()> &bands); // They go down as far as what they are beside
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    const QWidget *mBeside;
    std::function<QList<Band>()> mBands; // Those that can be seen now
};

// The text of a diff in one view, or side by side as it was before and as it is now. A Markdown text can also be beside the page
// that it makes. Bands between the two can show what belongs together. At the right is a strip that shows where the changes are.
class DiffPanes : public QWidget
{
    Q_OBJECT

public:
    explicit DiffPanes(QWidget *parent = nullptr);

    DiffView *now() const { return mNow; } // Also when there is only one
    DiffView *before() const { return mBefore; }
    DiffView *active() const; // The one with the selection

    // As in DiffView
    void clearDiff(const QString &message);
    int updateDiff(const Diff &diff);
    void setDiff(const Diff &diff);
    bool find(const QString &text, bool backward); // Goes on from the other end, and then in the other one
    void colorsChanged();
    void zoomChanged();
    QString selectedText() const;
    int top() const; // Where it is scrolled to: the line, or what PdfPages has
    void setTop(int top);
    PageView *page() const { return mPage; } // Null until there was one
    void setPageFolder(const QString &folder) { mPageFolder = folder; } // Its pictures are relative to it

protected:
    void wheelEvent(QWheelEvent *event) override;

signals:
    void commentWanted();
    void userMoved();
    void backPressed();
    void forwardPressed();
    void viewMoved();
    void linkClicked(const QUrl &url); // In the page
    void pdfMoved();
    void moreWanted(const ShownLines &lines); // Around the changes

private:
    int show(const Diff &diff, bool isNew);
    void keepPlace(int row); // Of the line beside which there are more now
    void connectView(DiffView *view, DiffView *other);
    void updateScrollBars();
    void alignRows(); // Wrapped lines beside each other are as high
    void follow(DiffView *view); // The other one shows the same place
    double otherLine(double line, bool isNow) const; // The line on the other side that belongs to one on this side

    // Lines that changed, and where that is in the page
    struct PageChange {
        int first, count; // Lines of the view. Without any, lines were removed before the first one.
        int firstNumber, lastNumber; // In the file, without the empty lines around it
        bool isRemoved = false; // They are gone, and were before the first number
    };
    QList<ChangeBands::Band> sideBands() const;
    QList<ChangeBands::Band> pageBands() const;
    bool hasPage() const;
    void showPage(const Diff &diff);
    void showPictures(const Diff &diff, bool isNew); // In place of the text
    void renderPage();
    void markPage(); // What changed in it
    void followPage(bool isPage); // The page follows the text, or the other way round
    double numberAt(double line) const; // The number in the file, for a line of the view
    double lineOf(double number) const;

    DiffView *mBefore;
    DiffView *mNow;
    ChangeBands *mBands;
    QList<DiffBlock> mBlocks; // Empty when the lines on both sides are beside each other
    ChangeMap *mMap;
    PictureView *mPictures = nullptr;
    PageView *mPage = nullptr;
    ChangeBands *mPageBands;
    QString mPageText, mPageFolder;
    QList<int> mNumbers; // For each line of the view the one in the file, or the one before when it has none
    QList<PageChange> mPageChanges;
    struct {
        DiffView *view = nullptr; // Where the user asked for more lines, until they are there
        ShownLines lines;
        bool above = false;
        int number() const { return above ? lines.last + 1 : lines.first - 1; } // Of the line beside them
    } mMore;
    bool mUpdating = false; // One of them does not follow the other
    bool mForwarding = false;
};

// Where the changes are: red at the left for what was removed, and green at the right for what is new
class ChangeMap : public QWidget
{
    Q_OBJECT

public:
    explicit ChangeMap(DiffView *view, QWidget *parent = nullptr);
    void setDiff(const Diff &diff);
    QSize sizeHint() const override;

signals:
    void userMoved();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;

private:
    enum Kind { Removed, Added, Marked };
    struct Part {
        Kind kind;
        int first, last; // Lines of the view
    };
    int rows() const; // For the whole height, at least as many as the view has room for
    void scrollTo(int y);

    DiffView *mView;
    QList<Part> mParts;
};

#endif // DIFFPANES_H
