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

#ifndef DIFFPANES_H
#define DIFFPANES_H

#include "diffview.h"

class ChangeMap;
class ChangeBands;

// The text of a diff in one view, or side by side as it was before and as it is now. Bands between the two can show what belongs
// together. At the right is a strip that shows where the changes are in all of it.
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

protected:
    void wheelEvent(QWheelEvent *event) override;

signals:
    void commentWanted();
    void userMoved();
    void backPressed();
    void forwardPressed();
    void viewMoved();

private:
    int show(const Diff &diff, bool isNew);
    void connectView(DiffView *view, DiffView *other);
    void updateScrollBars();
    void alignRows(); // Wrapped lines beside each other are as high
    void follow(DiffView *view); // The other one shows the same place
    double otherLine(double line, bool isNow) const; // The line on the other side that belongs to one on this side

    DiffView *mBefore;
    DiffView *mNow;
    ChangeBands *mBands;
    QList<DiffBlock> mBlocks; // Empty when the lines on both sides are beside each other
    ChangeMap *mMap;
    bool mUpdating = false; // One of them does not follow the other
    bool mForwarding = false;
};

// Between the two sides, from the lines before a change to those that they became
class ChangeBands : public QWidget
{
public:
    ChangeBands(DiffView *before, DiffView *now, QWidget *parent = nullptr);
    void setBlocks(const QList<DiffBlock> &blocks);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    DiffView *mBefore;
    DiffView *mNow;
    QList<DiffBlock> mBlocks;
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
