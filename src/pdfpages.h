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

#ifndef PDFPAGES_H
#define PDFPAGES_H

#include <QAbstractScrollArea>
#include <QImage>
#include <QMap>
#include <memory>

// The pages of a PDF below each other. They are drawn on another thread, and only what can be seen and a bit around it is kept,
// as a page can take many MB. Large pages are drawn in tiles, and until those are there a smaller image of the page is shown.
class PdfPages : public QAbstractScrollArea
{
    Q_OBJECT

public:
    explicit PdfPages(QWidget *parent = nullptr);
    ~PdfPages() override;
    void setPdf(const QByteArray &bytes); // Stays where it is, as it can be the same one after a change
    int count() const { return int(mPages.size()); }

    int top() const; // Where it is scrolled to, in thousandths of a page, so that it is the same place in another size
    void setTop(int top);
    int zoom() const { return mZoom; }
    void setZoom(int steps); // 0 when the pages are as wide as this
    void follow(const PdfPages *other); // To the same place
    void setSelecting(bool selecting); // Or else the left button moves the pages
    bool find(const QString &text, bool backward); // From what is marked. Goes on from the other end.
    QString selectedText() const;
    void copy() const;

    static constexpr int leastZoom = -15, mostZoom = 25; // A quarter and ten times

signals:
    void moved(); // By the user
    void zoomed(); // By the user too

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    struct Page {
        QSizeF size; // On paper
        QRect place = {}; // When nothing is scrolled
        QImage whole = {}; // It can be the one from before a change, until the new one is there
        QSize wholeSize = {}; // What was asked for. Empty when it has to be drawn.
        QMap<std::pair<int, int>, QImage> tiles = {}; // By row and column
        QSize tilesSize = {}; // Of the page that they are from, in pixels

        bool isRead = false;
        QString text = {};
        QList<QRectF> lines = {}; // Where the text is on paper
    };
    struct Letter {
        int page = -1;
        int index = 0;
        auto operator<=>(const Letter &other) const = default;
    };
    struct Pdf;

    void placePages();
    void goTop();
    void drawNext();
    void drawn(int number, const QImage &image, const QRect &tile, const QSize &size);
    Page &readText(int number);
    Letter letterAt(const QPoint &mouse);
    void select(const Letter &from, const Letter &to);
    void showCursor();

    std::unique_ptr<Pdf> mPdf;
    QByteArray mBytes;
    QString mError;
    QList<Page> mPages;
    double mTop = 0; // In pages
    int mZoom = 0;
    bool mIsDrawing = false; // One at a time, as the user can be somewhere else before it is done
    bool mPlacing = false; // The user did not scroll

    bool mSelecting = false;
    QPoint mMouse; // Where it was when it moved the pages
    Letter mFrom, mTo; // What is selected, with both of them. The second one is where the mouse is.
    QMap<int, QList<QRectF>> mMarked; // Where that is on the pages
};

#endif // PDFPAGES_H
