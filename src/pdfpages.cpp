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

#include "pdfpages.h"
#include "theme.h"
#include <QBuffer>
#include <QClipboard>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QPdfDocument>
#include <QPdfDocumentRenderOptions>
#include <QPdfPageRenderer>
#include <QPdfSelection>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

constexpr int space = 8; // Around the pages
constexpr int thousand = 1000;
constexpr double zoomStep = 1.1;
constexpr double mostPixels = 5e6; // Of a page that is drawn in one piece. This is 20 MB.
constexpr int tileSize = 1024;

} // namespace

// All of it is made again for other bytes, so that no page of the old one comes later
struct PdfPages::Pdf {
    QBuffer buffer;
    QPdfDocument document;
    QPdfPageRenderer renderer; // Last, as it waits for its thread, which uses the others
};

PdfPages::PdfPages(QWidget *parent) : QAbstractScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn); // Or the pages would change their width when it comes and goes
    verticalScrollBar()->setSingleStep(40);
    horizontalScrollBar()->setSingleStep(40);
    showCursor();
}

PdfPages::~PdfPages() = default;

void PdfPages::setPdf(const QByteArray &bytes)
{
    if (bytes == mBytes) {
        return;
    }
    mBytes = bytes;
    mPdf.reset();
    mIsDrawing = false;
    mError.clear();
    select({}, {});
    const QList<Page> before = std::exchange(mPages, {});
    if (!bytes.isEmpty()) {
        mPdf = std::make_unique<Pdf>();
        mPdf->buffer.setData(bytes);
        mPdf->buffer.open(QIODevice::ReadOnly);
        mPdf->document.load(&mPdf->buffer);
        mPdf->renderer.setRenderMode(QPdfPageRenderer::RenderMode::MultiThreaded);
        mPdf->renderer.setDocument(&mPdf->document);
        connect(&mPdf->renderer, &QPdfPageRenderer::pageRendered, this,
                [this](int number, const QSize &, const QImage &image, const QPdfDocumentRenderOptions &options) {
            drawn(number, image, options.scaledClipRect(), options.scaledSize());
        });
        for (int i = 0; i < mPdf->document.pageCount(); i++) {
            mPages.append({.size = mPdf->document.pagePointSize(i).expandedTo({1, 1}), .whole = before.value(i).whole});
        }
        if (mPages.isEmpty()) {
            mError = mPdf->document.error() == QPdfDocument::Error::IncorrectPassword ? tr("This PDF needs a password") : tr("This PDF can not be shown");
        }
    }
    placePages();
}

void PdfPages::placePages()
{
    double widest = 1;
    for (const Page &page : std::as_const(mPages)) {
        widest = std::max(widest, page.size.width());
    }
    const double scale = std::max(1, viewport()->width() - 2 * space) / widest * std::pow(zoomStep, mZoom);
    const int width = std::max(viewport()->width(), qRound(widest * scale) + 2 * space);
    int y = space;
    for (Page &page : mPages) {
        const QSize size = (page.size * scale).toSize().expandedTo({1, 1});
        page.place = QRect(QPoint((width - size.width()) / 2, y), size);
        y += size.height() + space;
    }
    const QScopedValueRollback placing(mPlacing, true);
    horizontalScrollBar()->setPageStep(viewport()->width());
    horizontalScrollBar()->setRange(0, width - viewport()->width());
    verticalScrollBar()->setPageStep(viewport()->height());
    verticalScrollBar()->setRange(0, std::max(0, y - viewport()->height()));
    goTop();
    viewport()->update();
}

// ---- Scrolling ----

// The space above a page belongs to it
void PdfPages::goTop()
{
    if (!mPages.isEmpty()) {
        const QScopedValueRollback placing(mPlacing, true);
        const QRect place = mPages[std::min(int(mTop), count() - 1)].place;
        verticalScrollBar()->setValue(place.top() - space + qRound((place.height() + space) * (mTop - int(mTop))));
    }
}

int PdfPages::top() const
{
    return qRound(mTop * thousand);
}

void PdfPages::setTop(int top)
{
    mTop = std::max(0, top) / double(thousand);
    goTop();
}

void PdfPages::follow(const PdfPages *other)
{
    const QScopedValueRollback placing(mPlacing, true);
    setZoom(other->mZoom);
    mTop = other->mTop;
    goTop();
    horizontalScrollBar()->setValue(other->horizontalScrollBar()->value());
}

void PdfPages::setZoom(int steps)
{
    steps = std::clamp(steps, leastZoom, mostZoom);
    if (steps != mZoom) {
        mZoom = steps;
        placePages();
        if (!mPlacing) {
            emit zoomed();
        }
    }
}

void PdfPages::scrollContentsBy(int, int)
{
    viewport()->update();
    if (mPlacing) {
        return;
    }
    const int y = verticalScrollBar()->value();
    for (int i = 0; i < count(); i++) {
        const QRect &place = mPages[i].place;
        if (y <= place.bottom() || i == count() - 1) {
            mTop = i + std::clamp((y - place.top() + space) / double(place.height() + space), 0.0, 1.0);
            break;
        }
    }
    emit moved();
}

void PdfPages::resizeEvent(QResizeEvent *)
{
    placePages();
}

// What is below the mouse stays there
void PdfPages::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() != Qt::ControlModifier) {
        QAbstractScrollArea::wheelEvent(event);
        return;
    }
    const QPointF mouse = event->position();
    const QPointF before = mouse + QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value());
    int number = 0;
    while (number < count() - 1 && mPages[number].place.bottom() < before.y()) {
        number++;
    }
    const QRect from = mPages.value(number).place;
    setZoom(mZoom + (event->angleDelta().y() > 0 ? 1 : event->angleDelta().y() < 0 ? -1 : 0));
    const QRect to = mPages.value(number).place;
    if (to != from && !from.isEmpty()) {
        const double scale = double(to.width()) / from.width();
        const QPointF now = to.topLeft() + (before - from.topLeft()) * scale;
        horizontalScrollBar()->setValue(qRound(now.x() - mouse.x()));
        verticalScrollBar()->setValue(qRound(now.y() - mouse.y()));
    }
    event->accept();
}

// ---- The mouse ----

void PdfPages::setSelecting(bool selecting)
{
    mSelecting = selecting;
    showCursor();
}

void PdfPages::showCursor()
{
    viewport()->setCursor(mSelecting ? Qt::IBeamCursor : Qt::OpenHandCursor);
}

void PdfPages::mousePressEvent(QMouseEvent *event)
{
    mMouse = event->position().toPoint();
    if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && !mSelecting)) {
        viewport()->setCursor(Qt::ClosedHandCursor);
    } else if (event->button() == Qt::LeftButton) {
        select({}, {});
        mFrom = letterAt(mMouse); // Nothing is selected before the mouse moves
    }
}

void PdfPages::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint mouse = event->position().toPoint();
    if (event->buttons() & Qt::MiddleButton || (event->buttons() & Qt::LeftButton && !mSelecting)) {
        const QPoint moved = mouse - mMouse;
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - moved.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - moved.y());
        mMouse = mouse;
    } else if (event->buttons() & Qt::LeftButton && mFrom.page >= 0) {
        const int outside = mouse.y() < 0 ? mouse.y() : std::max(0, mouse.y() - viewport()->height());
        verticalScrollBar()->setValue(verticalScrollBar()->value() + outside);
        select(mFrom, letterAt(mouse));
    }
}

void PdfPages::mouseReleaseEvent(QMouseEvent *)
{
    showCursor();
    if (mSelecting && !mMarked.isEmpty() && QGuiApplication::clipboard()->supportsSelection()) {
        QGuiApplication::clipboard()->setText(selectedText(), QClipboard::Selection);
    }
}

void PdfPages::mouseDoubleClickEvent(QMouseEvent *event)
{
    const Letter letter = mSelecting && event->button() == Qt::LeftButton ? letterAt(event->position().toPoint()) : Letter();
    if (letter.page < 0) {
        return;
    }
    const QString &text = mPages[letter.page].text;
    int first = letter.index, last = letter.index;
    while (first > 0 && !text[first - 1].isSpace()) {
        first--;
    }
    while (last < text.size() - 1 && !text[last + 1].isSpace()) {
        last++;
    }
    select({letter.page, first}, {letter.page, last});
}

void PdfPages::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    QAction *copyText = menu.addAction(tr("Copy"), this, &PdfPages::copy);
    copyText->setShortcut(QKeySequence::Copy);
    copyText->setEnabled(!mMarked.isEmpty());
    menu.exec(event->globalPos());
}

void PdfPages::keyPressEvent(QKeyEvent *event)
{
    if (event->matches(QKeySequence::Copy)) {
        copy();
    } else if (event->key() == Qt::Key_Home || event->key() == Qt::Key_End) {
        verticalScrollBar()->setValue(event->key() == Qt::Key_Home ? 0 : verticalScrollBar()->maximum());
    } else {
        QAbstractScrollArea::keyPressEvent(event);
    }
}

// ---- Text ----

PdfPages::Page &PdfPages::readText(int number)
{
    Page &page = mPages[number];
    if (!page.isRead) {
        const QPdfSelection all = mPdf->document.getAllText(number);
        page.text = all.text();
        for (const QPolygonF &line : all.bounds()) {
            page.lines.append(line.boundingRect());
        }
        page.isRead = true;
    }
    return page;
}

// The nearest one, as Qt finds none beside the text
PdfPages::Letter PdfPages::letterAt(const QPoint &mouse)
{
    const QPoint at = mouse + QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value());
    int number = 0;
    while (number < count() - 1 && mPages[number].place.bottom() < at.y()) {
        number++;
    }
    if (number >= count() || readText(number).lines.isEmpty()) {
        return {};
    }
    const Page &page = mPages[number];
    const QPointF paper = QPointF(at - page.place.topLeft()) * page.size.width() / page.place.width();
    QPointF nearest;
    double least = std::numeric_limits<double>::max();
    for (const QRectF &line : page.lines) {
        const QPointF inLine(std::clamp(paper.x(), line.left(), line.right()), std::clamp(paper.y(), line.top(), line.bottom()));
        const QPointF away = paper - inLine;
        if (const double distance = QPointF::dotProduct(away, away); distance < least) {
            least = distance;
            nearest = inLine;
        }
    }
    // It only tells the number of a letter for a selection, so select from there to the last one
    const QPdfSelection rest = mPdf->document.getSelection(number, nearest, page.lines.last().bottomRight());
    return {number, std::clamp(rest.isValid() ? rest.startIndex() : int(page.text.size()) - 1, 0, std::max(0, int(page.text.size()) - 1))};
}

void PdfPages::select(const Letter &from, const Letter &to)
{
    mFrom = from;
    mTo = to;
    mMarked.clear();
    const auto [first, last] = std::minmax(from, to);
    for (int i = first.page; first.page >= 0 && i <= last.page; i++) {
        const Page &page = readText(i);
        const int begin = i == first.page ? first.index : 0, end = i == last.page ? last.index : int(page.text.size()) - 1;
        if (end < begin) {
            continue;
        }
        for (const QPolygonF &line : mPdf->document.getSelectionAtIndex(i, begin, end - begin + 1).bounds()) {
            const QRectF part = line.boundingRect();
            QList<QRectF> &marked = mMarked[i];
            QRectF *before = marked.isEmpty() ? nullptr : &marked.last();
            const bool isSameLine = before && std::min(before->bottom(), part.bottom()) - std::max(before->top(), part.top()) > std::min(before->height(), part.height()) / 2;
            if (isSameLine && qAbs(part.left() - before->right()) < before->height()) { // It comes in small parts
                *before = before->united(part);
            } else {
                marked.append(part);
            }
        }
    }
    viewport()->update();
}

QString PdfPages::selectedText() const
{
    QStringList texts;
    const auto [first, last] = std::minmax(mFrom, mTo);
    for (int i = first.page; first.page >= 0 && i <= last.page; i++) {
        const QString &text = mPages[i].text;
        const int begin = i == first.page ? first.index : 0, end = i == last.page ? last.index : int(text.size()) - 1;
        texts.append(text.mid(begin, end - begin + 1));
    }
    return texts.join(u'\n').remove(u'\r');
}

void PdfPages::copy() const
{
    if (!mMarked.isEmpty()) {
        QGuiApplication::clipboard()->setText(selectedText());
    }
}

bool PdfPages::find(const QString &text, bool backward)
{
    if (mPages.isEmpty() || text.isEmpty()) {
        return false;
    }
    const bool isMarked = mTo.page >= 0;
    const Letter start = isMarked ? std::min(mFrom, mTo) : Letter{std::min(int(mTop), count() - 1), 0};
    for (int i = 0; i <= count(); i++) { // The first page again at last, for what is on the other side of the start
        const int number = (start.page + (backward ? count() - i : i)) % count();
        const QString &all = readText(number).text;
        int index = -1;
        if (i > 0) {
            index = int(backward ? all.lastIndexOf(text, -1, Qt::CaseInsensitive) : all.indexOf(text, 0, Qt::CaseInsensitive));
        } else if (!backward) {
            index = int(all.indexOf(text, start.index + (isMarked ? 1 : 0), Qt::CaseInsensitive));
        } else if (start.index > 0) {
            index = int(all.lastIndexOf(text, start.index - 1, Qt::CaseInsensitive));
        }
        if (index < 0) {
            continue;
        }
        select({number, index}, {number, index + int(text.size()) - 1});
        const Page &page = mPages[number];
        const QRectF mark = mMarked.value(number).value(0);
        const double scale = page.place.width() / page.size.width();
        const QPoint at = page.place.topLeft() + (mark.center() * scale).toPoint();
        const QRect seen(horizontalScrollBar()->value(), verticalScrollBar()->value(), viewport()->width(), viewport()->height());
        if (!seen.contains(at)) {
            horizontalScrollBar()->setValue(at.x() - seen.width() / 2);
            verticalScrollBar()->setValue(at.y() - seen.height() / 2);
        }
        return true;
    }
    return false;
}

// ---- Drawing ----

void PdfPages::paintEvent(QPaintEvent *)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), colors().well);
    if (!mError.isEmpty()) {
        painter.setPen(colors().muted);
        painter.drawText(viewport()->rect(), Qt::AlignCenter, mError);
        return;
    }
    // In the pixels of the screen, as an image that has to be scaled takes much longer
    const double ratio = devicePixelRatio();
    painter.scale(1 / ratio, 1 / ratio);
    const QPoint scrolled(horizontalScrollBar()->value(), verticalScrollBar()->value());
    const QRect screen(QPoint(), (QSizeF(viewport()->size()) * ratio).toSize());
    for (int i = 0; i < count(); i++) {
        const Page &page = mPages[i];
        const QRect place((QPointF(page.place.topLeft() - scrolled) * ratio).toPoint(), (QSizeF(page.place.size()) * ratio).toSize());
        if (!place.intersects(screen)) {
            continue;
        }
        QRegion open(place & screen);
        if (page.tilesSize == place.size()) {
            for (auto tile = page.tiles.cbegin(); tile != page.tiles.cend(); ++tile) {
                const QPoint corner = place.topLeft() + QPoint(tile.key().second, tile.key().first) * tileSize;
                painter.drawImage(corner, *tile);
                open -= QRect(corner, tile->size());
            }
        }
        if (!open.isEmpty()) {
            painter.setClipRegion(open);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, page.whole.size() != place.size());
            painter.fillRect(place & screen, Qt::white);
            if (!page.whole.isNull()) {
                painter.drawImage(place, page.whole);
            }
            painter.setClipping(false);
        }
        if (mMarked.contains(i)) {
            QColor mark = colors().accent;
            mark.setAlpha(90);
            const double scale = place.width() / page.size.width();
            for (const QRectF &line : mMarked.value(i)) {
                painter.fillRect(QRectF(place.topLeft() + line.topLeft() * scale, line.size() * scale), mark);
            }
        }
    }
    drawNext();
}

// The most important thing that is missing. What is far away is not kept.
void PdfPages::drawNext()
{
    const double ratio = devicePixelRatio();
    const QRect seen(horizontalScrollBar()->value(), verticalScrollBar()->value(), viewport()->width(), viewport()->height());
    const QRect around = seen.adjusted(-seen.width() / 4, -seen.height() / 2, seen.width() / 4, seen.height() / 2);
    int best = std::numeric_limits<int>::max(), number = -1;
    QRect tile;
    QSize size;
    const auto want = [&](int rank, int page, const QRect &wantedTile, const QSize &wantedSize) { // The lowest rank comes first
        if (rank < best) {
            best = rank;
            number = page;
            tile = wantedTile;
            size = wantedSize;
        }
    };
    for (int i = 0; i < count(); i++) {
        Page &page = mPages[i];
        if (!page.place.intersects(around)) {
            page.whole = QImage();
            page.wholeSize = QSize();
            page.tiles.clear();
            continue;
        }
        const bool isSeen = page.place.intersects(seen);
        const QSize full = (QSizeF(page.place.size()) * ratio).toSize().expandedTo({1, 1});
        const double pixels = double(full.width()) * full.height();
        const QSize whole = pixels <= mostPixels ? full : (QSizeF(full) * std::sqrt(mostPixels / pixels)).toSize().expandedTo({1, 1});
        if (page.wholeSize != whole) {
            want(!isSeen ? 4 : page.whole.isNull() ? 0 : 2, i, QRect(), whole);
        }
        if (page.tilesSize != full || whole == full) {
            page.tiles.clear();
            page.tilesSize = full;
        }
        if (whole == full) {
            continue;
        }
        const auto toTiles = [&](const QRect &part) { // In the pixels of the page
            const QRect inPage = (part & page.place).translated(-page.place.topLeft());
            return QRectF(QPointF(inPage.topLeft()) * ratio, QSizeF(inPage.size()) * ratio).toAlignedRect() & QRect(QPoint(), full);
        };
        const QRect kept = toTiles(around), shown = toTiles(seen);
        page.tiles.removeIf([&](auto it) { return !kept.intersects(QRect(QPoint(it.key().second, it.key().first) * tileSize, it->size())); });
        for (int row = kept.top() / tileSize; row <= kept.bottom() / tileSize; row++) {
            for (int column = kept.left() / tileSize; column <= kept.right() / tileSize; column++) {
                const QRect one = QRect(column * tileSize, row * tileSize, tileSize, tileSize) & QRect(QPoint(), full);
                if (!page.tiles.contains({row, column})) {
                    want(one.intersects(shown) ? 1 : 3, i, one, full);
                }
            }
        }
    }
    if (number < 0 || mIsDrawing) {
        return;
    }
    mIsDrawing = true;
    QPdfDocumentRenderOptions options;
    if (tile.isEmpty()) {
        mPages[number].wholeSize = size;
    } else {
        options.setScaledSize(size);
        options.setScaledClipRect(tile);
    }
    mPdf->renderer.requestPage(number, tile.isEmpty() ? size : tile.size(), options);
}

void PdfPages::drawn(int number, const QImage &image, const QRect &tile, const QSize &size)
{
    mIsDrawing = false;
    QImage opaque(image.size(), QImage::Format_RGB32); // Much faster to show than what comes
    opaque.fill(Qt::white);
    QPainter(&opaque).drawImage(0, 0, image);
    Page &page = mPages[number];
    if (tile.isEmpty()) {
        page.whole = opaque;
    } else if (size == page.tilesSize) { // Or it was zoomed in the meantime
        page.tiles.insert({tile.top() / tileSize, tile.left() / tileSize}, opaque);
    }
    viewport()->update();
}
