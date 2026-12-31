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

#include "pageview.h"
#include "highlight.h"
#include "reposet.h"
#include "symbols.h"
#include "theme.h"
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QHelpEvent>
#include <QImageReader>
#include <QMenu>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSvgRenderer>
#include <QTextBlock>
#include <QTextDocumentFragment>
#include <QTextTable>
#include <QToolTip>

using namespace Qt::StringLiterals;

namespace {

constexpr double textSize = 10.5;
constexpr int widest = 840; // Longer lines are hard to read
constexpr int margin = 16;
constexpr int besidePicture = 28; // In a table or a quote, for the lines and the space around it
constexpr int textColumn = 110; // Room that is left for each column without pictures
constexpr double tallest = 10000; // Of pictures, as those that are only a line would take all memory at full width
constexpr int phoneHeight = 640; // Of pictures from phones, which have many pixels
const QString codeFont = u"Roboto Mono"_s;

// The drawings of the VESC documentation have the colors of its dark theme
QByteArray inTheme(QByteArray svg)
{
    if (!colors().dark && svg.contains("#26282c") && svg.contains("#e4e4e4")) {
        for (const auto &[dark, light] : {std::pair("#26282c", "#f3f4f6"), {"#34373d", "#ffffff"}, {"#70757f", "#9aa0a8"},
                                          {"#e4e4e4", "#202124"}, {"#a8adb5", "#5f6368"}, {"#d9b44a", "#b78a10"}}) {
            svg.replace(dark, light);
        }
    }
    return svg.replace("Roboto, Arial, sans-serif", "Roboto"); // Qt only takes one font there
}

} // namespace

MarkdownLook pageLook()
{
    const Colors &c = colors();
    MarkdownLook look;
    look.text = c.text;
    look.title = c.title;
    look.muted = c.muted;
    look.link = c.info;
    look.line = c.lineStrong;
    look.codeBack = c.dark ? c.card : c.raised;
    look.headBack = c.raised;
    look.note = c.dark ? QColor(0x44, 0x93, 0xf8) : QColor(0x09, 0x69, 0xda);
    look.tip = c.dark ? QColor(0x3f, 0xb9, 0x50) : QColor(0x1a, 0x7f, 0x37);
    look.important = c.dark ? QColor(0xab, 0x7d, 0xf8) : QColor(0x82, 0x50, 0xdf);
    look.warning = c.dark ? QColor(0xd2, 0x99, 0x22) : QColor(0x9a, 0x67, 0x00);
    look.caution = c.dark ? QColor(0xf8, 0x51, 0x49) : QColor(0xcf, 0x22, 0x2e);
    look.codeFont = codeFont;
    look.size = textSize * textZoom();
    look.colorCode = [](const QString &code, const QString &language) {
        // LispBM is often there without a name
        const bool isLisp = language.isEmpty() && (code.startsWith(u'(') || code.startsWith(u';'));
        return coloredHtml(code, isLisp ? Language::Lisp : languageOf(language));
    };
    return look;
}

QString withPictures(const MarkdownPage &page, const std::function<QString(int index)> &function)
{
    static const QRegularExpression pictures(u"<img src=\"picture:(\\d+)\">"_s);
    QString html;
    qsizetype pos = 0;
    for (auto it = pictures.globalMatchView(page.html); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        html += QStringView(page.html).sliced(pos, match.capturedStart() - pos);
        pos = match.capturedEnd();
        const int index = match.capturedView(1).toInt();
        if (index < page.pictures.size()) {
            html += function(index);
        }
    }
    return html + QStringView(page.html).sliced(pos);
}

PageView::PageView(QWidget *parent) : QTextBrowser(parent)
{
    mPool.setMaxThreadCount(2);
    setOpenLinks(false);
    setAcceptDrops(false); // They go to the window
    setFrameShape(QFrame::NoFrame);
    document()->setDocumentMargin(margin);
    document()->setIndentWidth(26);
    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        emit linkClicked(url, QApplication::keyboardModifiers() & Qt::ControlModifier);
    });
}

PageView::~PageView()
{
    *mClosed = true;
    mPool.waitForDone();
}

void PageView::setPage(const QString &text, const QString &folder)
{
    mFolder = folder;
    mLineCount = int(text.count(u'\n')) + 1;
    mPage = renderMarkdown(text, pageLook());
    placeText();

    const QString html = withPictures(mPage, [this](int index) {
        const QSize size = sizeOf(index);
        const MarkdownPage::Picture &picture = mPage.pictures[index];
        return size.isEmpty() ? u"<i>[%1]</i>"_s.arg((picture.alt.isEmpty() ? picture.address : picture.alt).toHtmlEscaped())
                              : u"<img src=\"picture:%1\" width=\"%2\" height=\"%3\">"_s.arg(index).arg(size.width()).arg(size.height());
    });
    mPage.html.clear();

    mPicturePositions.clear();
    mPictureRoom.clear();
    const bool blocked = blockSignals(true); // Not every step of it is a place that somebody scrolled to
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn); // Tables do not get narrower when it comes later
    setHtml(html);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    blockSignals(blocked);

    mPlaces.clear();
    mAnchors.clear();
    mPicturePositions = QList<int>(mPage.pictures.size(), -1);
    qsizetype next = 0; // Of the lines
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextCharFormat format = it.fragment().charFormat();
            if (format.isImageFormat()) {
                const int index = pictureIndex(QUrl(format.toImageFormat().name()));
                if (index >= 0) {
                    mPicturePositions[index] = it.fragment().position();
                }
            }
            const QStringList names = format.anchorNames();
            for (const QString &name : names) {
                if (name.startsWith("line:"_L1)) {
                    // A block without text has no anchor, so this can be a later one
                    const qsizetype behind = QStringView(name).sliced(5).toInt() - next % MarkdownPage::differentAnchors;
                    next += behind < 0 ? behind + MarkdownPage::differentAnchors : behind;
                    if (next >= mPage.blockLines.size()) {
                        continue;
                    }
                    const int line = mPage.blockLines[next++];
                    if (mPlaces.isEmpty() || line > mPlaces.last().line) {
                        mPlaces.append({line, block.position()});
                    }
                } else if (!mAnchors.contains(name)) {
                    mAnchors.insert(name, block.position());
                }
            }
        }
    }
    placePictures(); // The scroll bar can take some of the width now
}

double PageView::yOf(int position) const
{
    return document()->documentLayout()->blockBoundingRect(document()->findBlock(position)).top();
}

int PageView::placeOf(double line) const
{
    return int(std::partition_point(mPlaces.cbegin(), mPlaces.cend(), [&](const Place &place) { return place.line <= line; }) - mPlaces.cbegin()) - 1;
}

// Between the starts of two paragraphs, a part of the lines is the same part of the height
double PageView::yAt(double line) const
{
    const int index = placeOf(line);
    if (index < 0) {
        return margin;
    }
    const bool isLast = index + 1 == mPlaces.size();
    const int start = mPlaces[index].line, end = isLast ? mLineCount + 1 : mPlaces[index + 1].line;
    const double top = yOf(mPlaces[index].position), bottom = isLast ? document()->size().height() : yOf(mPlaces[index + 1].position);
    return top + (bottom - top) * std::min(1.0, (line - start) / std::max(1, end - start));
}

double PageView::lineAt(double y) const
{
    const auto next = std::partition_point(mPlaces.cbegin(), mPlaces.cend(), [&](const Place &place) { return yOf(place.position) <= y; });
    if (next == mPlaces.cbegin()) {
        return 1;
    }
    const Place &place = *(next - 1);
    const bool isLast = next == mPlaces.cend();
    const double top = yOf(place.position), bottom = isLast ? document()->size().height() : yOf(next->position);
    return place.line + ((isLast ? mLineCount + 1 : next->line) - place.line) * std::min(1.0, (y - top) / std::max(1.0, bottom - top));
}

std::pair<double, double> PageView::rangeOf(int first, int last) const
{
    const int from = std::max(0, placeOf(first)), next = placeOf(last) + 1;
    return {mPlaces.isEmpty() ? margin : yOf(mPlaces[from].position),
            next < mPlaces.size() ? yOf(mPlaces[next].position) : document()->size().height() - margin};
}

double PageView::topLine() const
{
    return lineAt(verticalScrollBar()->value() + margin);
}

void PageView::showLine(double line)
{
    document()->size(); // All of it has its place then, and the scroll bar its range
    verticalScrollBar()->setValue(qRound(yAt(line)) - margin);
}

int PageView::lineOf(const QString &anchor) const
{
    const auto position = mAnchors.constFind(anchor);
    const auto next = std::partition_point(mPlaces.cbegin(), mPlaces.cend(), [&](const Place &place) { return position != mAnchors.cend() && place.position <= *position; });
    return position == mAnchors.cend() ? 0 : next == mPlaces.cbegin() ? 1 : (next - 1)->line;
}

bool PageView::showAnchor(const QString &name)
{
    const auto position = mAnchors.constFind(name);
    if (position == mAnchors.cend()) {
        return false;
    }
    document()->size();
    verticalScrollBar()->setValue(qRound(yOf(*position)) - margin);
    return true;
}

void PageView::setChanges(const QList<int> &lines)
{
    QList<QTextEdit::ExtraSelection> marks;
    int last = -1;
    for (const int line : lines) {
        const int index = placeOf(line);
        if (index < 0 || index == last) {
            continue;
        }
        last = index;
        QTextEdit::ExtraSelection mark;
        mark.cursor = QTextCursor(document());
        mark.cursor.setPosition(mPlaces[index].position);
        mark.cursor.setPosition(index + 1 == mPlaces.size() ? document()->characterCount() - 1 : mPlaces[index + 1].position - 1, QTextCursor::KeepAnchor);
        mark.format.setBackground(colors().addedLine);
        marks.append(mark);
    }
    setExtraSelections(marks);
}

std::pair<int, int> PageView::selectedLines() const
{
    const QTextCursor cursor = textCursor();
    const auto lineAt = [this](int position) {
        const auto next = std::partition_point(mPlaces.cbegin(), mPlaces.cend(), [&](const Place &place) { return place.position <= position; });
        return next == mPlaces.cbegin() ? 1 : (next - 1)->line;
    };
    return cursor.hasSelection() ? std::pair(lineAt(cursor.selectionStart()), lineAt(cursor.selectionEnd() - 1)) : std::pair(0, 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Pictures
// ---------------------------------------------------------------------------------------------------------------------

// HTML in the page can have such an address too, with any number
int PageView::pictureIndex(const QUrl &url) const
{
    bool isNumber;
    const int index = url.path().toInt(&isNumber);
    return isNumber && url.scheme() == "picture"_L1 && index >= 0 && index < mPage.pictures.size() ? index : -1;
}

PageView::Picture PageView::read(const QString &name, const FileNow &file)
{
    Picture picture{file.time, {}, {}, {}};
    if (QFileInfo(name).suffix().toLower().startsWith("svg"_L1)) {
        picture.svg = file.bytes;
        if (!isAlone(picture.svg)) {
            picture.svg.clear();
            return picture;
        }
        picture.size = QSvgRenderer(picture.svg).defaultSize();
    } else {
        QBuffer buffer;
        buffer.setData(file.bytes);
        QImageReader reader(&buffer);
        reader.setAutoTransform(true);
        picture.image = reader.read();
        picture.size = picture.image.size();
    }
    return picture;
}

const PageView::Picture &PageView::picture(const QString &address)
{
    const QString name = QUrl::fromPercentEncoding(address.section(u'#', 0, 0).section(u'?', 0, 0).toUtf8());
    const QString path = !mSource->isLocal() && name.startsWith(u'/') ? name : QDir(mFolder).filePath(name);
    Picture &picture = mPictures[path];
    if (isNetworkPath(name) || mFolder.isEmpty()) { // Without a folder the page is from another computer
        return picture;
    }
    if (!mSource->isLocal()) {
        askFor(path); // It is shown when it is there
        return picture;
    }
    const FileNow file = mSource->picture(path, picture.time, {});
    if (file.time.isValid() && file.time != picture.time) {
        picture = read(path, file);
    }
    return picture;
}

void PageView::askFor(const QString &path)
{
    if (mAsked.contains(path)) {
        return;
    }
    mAsked.insert(path);
    mPool.start([this, path, source = mSource, closed = mClosed, known = mPictures[path].time]() {
        const FileNow file = source->picture(path, known, closed);
        if (*closed || !file.time.isValid() || file.time == known) {
            return;
        }
        QMetaObject::invokeMethod(this, [this, path, picture = read(path, file)]() {
            mPictures[path] = picture;
            emit pictureCame();
        });
    });
}

int PageView::pageRoom() const
{
    return qMax(50, viewport()->width() - 2 * margin);
}

// A table gets as wide as the pictures in it, also when that is wider than the page
void PageView::shareRoom()
{
    struct InTable {
        int picture;
        const QTextTable *table;
        int column;
    };
    QList<InTable> pictures;
    QHash<const QTextTable *, QMap<int, int>> largest; // Width of the pictures in each column
    mPictureRoom.clear(); // So that they have their full size now
    QTextCursor cursor(document());
    for (int i = 0; i < mPicturePositions.size(); i++) {
        if (mPicturePositions[i] < 0) {
            continue;
        }
        cursor.setPosition(mPicturePositions[i]);
        const QTextTable *table = cursor.currentTable();
        if (table) {
            const int column = table->cellAt(cursor).column();
            pictures.append({i, table, column});
            largest[table][column] = qMax(largest[table][column], sizeOf(i).width());
        }
    }
    for (const InTable &one : std::as_const(pictures)) {
        const QMap<int, int> &columns = largest[one.table];
        int wanted = 0;
        for (const int width : columns) {
            wanted += width;
        }
        const int texts = one.table->columns() - int(columns.size());
        const int room = pageRoom() - one.table->columns() * besidePicture - texts * qRound(textColumn * textZoom());
        if (wanted > room) {
            constexpr int least = 20;
            mPictureRoom[one.picture] = qMax(least, int(double(columns[one.column]) * room / wanted));
        }
    }
}

QSize PageView::sizeOf(int index)
{
    const MarkdownPage::Picture &wanted = mPage.pictures[index];
    const Picture &file = picture(wanted.address);
    if (file.size.isEmpty()) {
        return QSize();
    }
    // Drawings are sharp when they are larger too, but the text in them should not look out of place
    int width = wanted.width > 0 ? wanted.width : file.svg.isEmpty() ? file.size.width() : file.size.width() * 5 / 4;
    const double shape = double(file.size.height()) / file.size.width();
    if (wanted.width == 0 && file.svg.isEmpty() && shape > 1.5 && shape < 2.5) {
        width = qMin(width, qRound(phoneHeight / shape));
    }
    width = qBound(1, qRound(qMin(double(width), tallest / shape)), mPictureRoom.value(index, pageRoom()));
    return QSize(width, qMax(1, qRound(qMin(width * shape, tallest))));
}

QImage PageView::drawn(int index)
{
    const Picture &file = picture(mPage.pictures[index].address);
    const QSize size = sizeOf(index);
    if (size.isEmpty()) {
        return QImage();
    }
    const QSize pixels = size * devicePixelRatioF();
    if (file.svg.isEmpty() && !file.image.hasAlphaChannel()) {
        return file.image.width() <= pixels.width() ? file.image : file.image.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    QImage image(pixels, QImage::Format_ARGB32_Premultiplied);
    // What is dark on nothing would not be seen, and most pictures are made for white paper
    image.fill(file.svg.isEmpty() && colors().dark ? Qt::white : Qt::transparent);
    QPainter painter(&image);
    if (file.svg.isEmpty()) {
        painter.drawImage(0, 0, file.image.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    } else {
        QSvgRenderer(inTheme(file.svg)).render(&painter);
    }
    return image;
}

QVariant PageView::loadResource(int type, const QUrl &url)
{
    // Nothing else is loaded, also not what HTML in the page asks for. Without any answer the document opens the file itself.
    const int index = type == QTextDocument::ImageResource ? pictureIndex(url) : -1;
    return index >= 0 ? QVariant(drawn(index)) : QVariant(QByteArray());
}

void PageView::placeText()
{
    const int side = qMax(0, (width() - verticalScrollBar()->sizeHint().width() - qRound(widest * textZoom())) / 2);
    if (viewportMargins().left() != side) {
        setViewportMargins(side, 0, side, 0);
    }
}

void PageView::placePictures()
{
    shareRoom();
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (int i = 0; i < mPicturePositions.size(); i++) {
        if (mPicturePositions[i] < 0) {
            continue;
        }
        cursor.setPosition(mPicturePositions[i]);
        cursor.setPosition(mPicturePositions[i] + 1, QTextCursor::KeepAnchor);
        QTextImageFormat format = cursor.charFormat().toImageFormat();
        const QSize size = sizeOf(i);
        if (format.isValid() && !size.isEmpty() && size.width() != qRound(format.width())) {
            document()->addResource(QTextDocument::ImageResource, QUrl(format.name()), drawn(i));
            format.setWidth(size.width());
            format.setHeight(size.height());
            cursor.setCharFormat(format);
        }
    }
    cursor.endEditBlock();
}

// ---------------------------------------------------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------------------------------------------------

void PageView::changeEvent(QEvent *event)
{
    // The text has sizes of its own, and the new layout that comes with another font takes long
    if (event->type() != QEvent::FontChange && event->type() != QEvent::ApplicationFontChange) {
        QTextBrowser::changeEvent(event);
    }
}

void PageView::resizeEvent(QResizeEvent *event)
{
    const double line = topLine();
    const bool blocked = blockSignals(true);
    placeText();
    placePictures();
    QTextBrowser::resizeEvent(event);
    if (line > 1 && event->size().width() != event->oldSize().width()) {
        showLine(line);
    }
    blockSignals(blocked);
}

void PageView::mouseReleaseEvent(QMouseEvent *event)
{
    const QString link = anchorAt(event->position().toPoint());
    if (event->button() == Qt::MiddleButton && !link.isEmpty()) {
        emit linkClicked(QUrl(link), true);
        return;
    }
    QTextBrowser::mouseReleaseEvent(event);
}

bool PageView::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        const QString link = anchorAt(viewport()->mapFrom(this, help->pos()));
        if (link.isEmpty()) {
            QToolTip::hideText();
        } else {
            QToolTip::showText(help->globalPos(), link.toHtmlEscaped(), this);
        }
        return true;
    } else if (event->type() == QEvent::Wheel) {
        return viewportEvent(event); // Beside the text, where Qt does nothing with it
    }
    return QTextBrowser::event(event);
}

void PageView::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu *menu = createStandardContextMenu(event->pos());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QTextCursor cursor = cursorForPosition(event->pos());
    const QTextTable *table = cursor.currentTable();
    if (table && table->rows() == 1 && table->columns() == 1 && cursor.charFormat().fontFamilies().toStringList().contains(codeFont)) {
        const QTextTableCell cell = table->cellAt(0, 0);
        cursor.setPosition(cell.firstPosition());
        cursor.setPosition(cell.lastPosition(), QTextCursor::KeepAnchor);
        const QString code = cursor.selection().toPlainText();
        auto *copy = new QAction(tr("Copy Code"), menu);
        connect(copy, &QAction::triggered, this, [code]() { QApplication::clipboard()->setText(code); });
        menu->insertAction(menu->actions().value(0), copy);
    }
    menu->popup(event->globalPos());
}
