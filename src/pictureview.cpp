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

#include "pictureview.h"
#include "pdfpages.h"
#include "theme.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>

using namespace Qt::StringLiterals;

namespace {

constexpr int margin = 12;
constexpr int smallPicture = 128; // Icons and such are made larger, so that their pixels can be seen
constexpr int square = 8; // Of the pattern behind what can be seen through

// "PNG, 400 × 200, 12 kB, 3 kB smaller"
QString about(const Picture &picture, const Picture &before)
{
    const QLocale locale;
    QStringList parts;
    if (!picture.format.isEmpty()) {
        parts.append(picture.format);
    }
    if (!picture.isDrawing && !picture.size.isEmpty()) {
        parts.append(u"%1 × %2"_s.arg(picture.size.width()).arg(picture.size.height()));
    }
    parts.append(locale.formattedDataSize(picture.bytes));
    if (before.isThere && before.bytes != picture.bytes) {
        const QString difference = locale.formattedDataSize(qAbs(picture.bytes - before.bytes));
        parts.append(picture.bytes < before.bytes ? PictureView::tr("%1 smaller").arg(difference) : PictureView::tr("%1 larger").arg(difference));
    }
    return parts.join(", "_L1);
}

// Of what can be seen in it, from 0 to 255
int lightness(const QImage &image)
{
    if (!image.hasAlphaChannel()) {
        return 128;
    }
    const QImage small = image.scaled(64, 64, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
    qint64 light = 0, all = 0;
    for (int y = 0; y < small.height(); y++) {
        for (int x = 0; x < small.width(); x++) {
            const QRgb pixel = small.pixel(x, y);
            light += qGray(pixel) * qAlpha(pixel);
            all += qAlpha(pixel);
        }
    }
    return all > 0 ? int(light / all) : 128;
}

} // namespace

PictureView::PictureView(QWidget *parent) : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
}

void PictureView::setPictures(const Diff &diff, bool isNew)
{
    const auto red = []() { return colors().removed; };
    const auto green = []() { return colors().added; };
    const auto gray = []() { return colors().muted; };
    const Picture &before = diff.pictureBefore, &now = diff.pictureNow;
    mSides.clear();
    if (before.isThere) {
        mSides.append({before, now.isThere ? tr("Before") : tr("Removed"), about(before, {}), red});
    }
    if (now.isThere && !diff.isPictureChanged) {
        mSides.append({now, tr("Not changed"), about(now, {}), gray});
    } else if (now.isThere) {
        mSides.append({now, before.isThere ? tr("Now") : tr("New"), about(now, before), green});
    }
    for (Side &side : mSides) { // The same behind both
        side.light = lightness(now.image.isNull() ? before.image : now.image);
    }
    for (int i = 0; i < 2; i++) {
        const QByteArray pdf = i < mSides.size() ? mSides[i].picture.pdf : QByteArray();
        if (!mPages[i] && !pdf.isEmpty()) {
            mPages[i] = makePages();
        }
        if (mPages[i]) {
            mPages[i]->setPdf(pdf);
            mPages[i]->setVisible(!pdf.isEmpty());
            if (isNew) {
                mPages[i]->setZoom(0);
                mPages[i]->setTop(0);
            }
        }
        if (!pdf.isEmpty()) {
            mSides[i].pages = mPages[i];
            mSides[i].about += u", "_s + (mPages[i]->count() == 1 ? tr("1 page") : tr("%1 pages").arg(mPages[i]->count()));
        }
    }
    placePages();
    updateBar();
    update();
}

// ---- PDF ----

PdfPages *PictureView::makePages()
{
    if (!mBar) {
        makeBar();
    }
    auto *pages = new PdfPages(this);
    pages->setSelecting(mSelect->isChecked());
    connect(pages, &PdfPages::zoomed, this, [this, pages]() { followPages(pages); });
    connect(pages, &PdfPages::moved, this, [this, pages]() {
        followPages(pages);
        emit moved();
    });
    return pages;
}

void PictureView::makeBar()
{
    mBar = new QWidget(this);
    auto *layout = new QHBoxLayout(mBar);
    layout->setContentsMargins(0, 0, 0, 0);

    auto *pan = new QPushButton(tr("Pan"));
    pan->setToolTip(tr("Drag with the left button to move the pages.\nThe middle one always does that."));
    mSelect = new QPushButton(tr("Select"));
    mSelect->setToolTip(tr("Drag with the left button to select text,\nand copy it with Ctrl+C"));
    for (QPushButton *button : {pan, mSelect}) {
        button->setCheckable(true);
        button->setAutoExclusive(true);
        button->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(button);
    }
    pan->setChecked(true);
    connect(mSelect, &QPushButton::toggled, this, [this](bool selecting) {
        for (PdfPages *pages : mPages) {
            if (pages) {
                pages->setSelecting(selecting);
            }
        }
    });

    layout->addSpacing(12);
    mZoom = new QSlider(Qt::Horizontal);
    mZoom->setRange(PdfPages::leastZoom, PdfPages::mostZoom);
    mZoom->setFixedWidth(160);
    mZoom->setFocusPolicy(Qt::NoFocus);
    mZoom->setToolTip(tr("Zoom (Ctrl+Scroll)"));
    layout->addWidget(mZoom);
    connect(mZoom, &QSlider::valueChanged, this, [this](int zoom) { mSides.last().pages->setZoom(zoom); });
    auto *fit = new QPushButton(tr("Fit Width"));
    fit->setToolTip(tr("Show the pages as wide as there is room"));
    fit->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(fit);
    connect(fit, &QPushButton::clicked, this, [this]() { mZoom->setValue(0); });

    layout->addStretch();
    mPage = new QLineEdit;
    mPage->setFixedWidth(fontMetrics().horizontalAdvance(u"00000"_s) + 16);
    mPage->setAlignment(Qt::AlignRight);
    mPage->setFocusPolicy(Qt::ClickFocus);
    mPage->setToolTip(tr("Write a number and press Enter to go to that page"));
    mPageCount = new QLabel;
    layout->addWidget(new QLabel(tr("Page")));
    layout->addWidget(mPage);
    layout->addWidget(mPageCount);
    connect(mPage, &QLineEdit::returnPressed, this, [this]() {
        if (const int page = mPage->text().toInt(); page > 0) {
            setTop((std::min(page, mSides.last().pages->count()) - 1) * 1000);
            emit moved();
        }
        updateBar();
    });
}

void PictureView::updateBar()
{
    if (!mBar) {
        return;
    }
    mBar->setVisible(isPdf());
    if (isPdf()) {
        const PdfPages *pages = mSides.last().pages;
        const QSignalBlocker zoom(mZoom);
        mZoom->setValue(pages->zoom());
        mPage->setText(QString::number(pages->top() / 1000 + 1));
        mPageCount->setText(tr("of %1").arg(pages->count()));
    }
}

void PictureView::followPages(const PdfPages *pages)
{
    for (const Side &side : std::as_const(mSides)) {
        if (side.pages && side.pages != pages) {
            side.pages->follow(pages);
        }
    }
    updateBar();
}

bool PictureView::isPdf() const
{
    return !mSides.isEmpty() && mSides.last().pages;
}

int PictureView::top() const
{
    return mSides.last().pages->top();
}

void PictureView::setTop(int top)
{
    mSides.last().pages->setTop(top);
    followPages(mSides.last().pages);
}

bool PictureView::find(const QString &text, bool backward)
{
    for (qsizetype i = mSides.size() - 1; i >= 0; i--) { // First in what is there now
        if (mSides[i].pages && mSides[i].pages->find(text, backward)) {
            return true;
        }
    }
    return false;
}

QString PictureView::selectedText() const
{
    for (const Side &side : mSides) {
        if (side.pages && !side.pages->selectedText().isEmpty()) {
            return side.pages->selectedText();
        }
    }
    return QString();
}

// ---- Drawing ----

QRect PictureView::sideRect(int index) const
{
    const int count = int(mSides.size()), width = (this->width() - margin * (count + 1)) / count;
    const int top = isPdf() ? margin + mBar->sizeHint().height() + margin : margin;
    return {margin + index * (width + margin), top, width, height() - top - margin};
}

void PictureView::placePages()
{
    if (isPdf()) {
        mBar->setGeometry(margin, margin, width() - 2 * margin, mBar->sizeHint().height());
    }
    for (int i = 0; i < mSides.size(); i++) {
        if (mSides[i].pages) {
            mSides[i].pages->setGeometry(sideRect(i).adjusted(0, fontMetrics().height() + 12, 0, 0));
        }
    }
}

void PictureView::resizeEvent(QResizeEvent *)
{
    placePages();
}

double PictureView::scaleFor(const QSize &room) const
{
    double fits = 100;
    int largest = 0;
    bool isDrawing = false;
    for (const Side &side : mSides) {
        const QSize size = side.picture.size;
        if (!side.picture.image.isNull()) {
            fits = std::min({fits, double(room.width()) / size.width(), double(room.height()) / size.height()});
            largest = std::max({largest, size.width(), size.height()});
            isDrawing = isDrawing || side.picture.isDrawing;
        }
    }
    if (isDrawing || fits < 1) {
        return std::max(fits, 0.001);
    }
    return largest <= smallPicture ? std::min(std::floor(fits), 8.0) : 1;
}

void PictureView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.fillRect(rect(), colors().well);
    const int count = int(mSides.size());
    if (count == 0) {
        return;
    }
    const int titleHeight = fontMetrics().height() + 12;
    const QSize room = sideRect(0).size() - QSize(0, titleHeight);
    if (room.width() > 0 && room.height() > 0) {
        const double scale = scaleFor(room);
        for (int i = 0; i < count; i++) {
            drawSide(painter, mSides[i], sideRect(i), scale);
        }
    }
}

void PictureView::drawSide(QPainter &painter, Side &side, const QRect &rect, double scale)
{
    const Colors &c = colors();
    QFont strong = font();
    strong.setWeight(QFont::Medium);
    const QFontMetrics metrics(strong);
    painter.setFont(strong);
    painter.setPen(side.color());
    painter.drawText(rect, Qt::AlignLeft | Qt::AlignTop, side.title);
    painter.setFont(font());
    painter.setPen(c.muted);
    const QRect beside = rect.adjusted(metrics.horizontalAdvance(side.title) + 10, 0, 0, 0);
    painter.drawText(beside, Qt::AlignLeft | Qt::AlignTop, fontMetrics().elidedText(side.about, Qt::ElideRight, beside.width()));
    painter.fillRect(rect.left(), rect.top() + metrics.height() + 3, rect.width(), 2, side.color());

    if (side.pages) {
        return;
    }
    const QRect below = rect.adjusted(0, metrics.height() + 12, 0, 0);
    if (side.picture.image.isNull()) {
        painter.drawText(below, Qt::AlignCenter, tr("This picture can not be shown"));
        return;
    }
    const QSize shown = (QSizeF(side.picture.size) * scale).toSize().expandedTo({1, 1});
    const QSize pixels = (QSizeF(shown) * devicePixelRatio()).toSize(); // The screen can have more of them than the size says
    if (side.shown.size() != pixels) {
        const bool isLarger = pixels.width() > side.picture.image.width();
        side.shown = QPixmap::fromImage(side.picture.image.scaled(pixels, Qt::IgnoreAspectRatio, isLarger ? Qt::FastTransformation : Qt::SmoothTransformation));
    }
    const QRect where(below.left() + (below.width() - shown.width()) / 2, below.top(), shown.width(), shown.height());
    if (side.picture.image.hasAlphaChannel()) {
        painter.save();
        painter.setClipRect(where);
        const bool onLight = side.light < (c.dark ? 90 : 190);
        painter.fillRect(where, onLight ? QColor(0xffffff) : QColor(0x303030));
        const QColor other(onLight ? 0xe9e9e9 : 0x3a3a3a);
        for (int y = 0; y * square < where.height(); y++) {
            for (int x = y % 2; x * square < where.width(); x += 2) {
                painter.fillRect(where.left() + x * square, where.top() + y * square, square, square, other);
            }
        }
        painter.restore();
    }
    painter.drawPixmap(where, side.shown);
}
