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

#include "placelabel.h"
#include "actionlog.h"
#include "dialogs.h"
#include "menus.h"
#include "theme.h"
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDir>
#include <QMenu>
#include <QPainter>
#include <QUrl>

using namespace Qt::StringLiterals;

QString shortPath(const QString &path)
{
    const QString home = QDir::homePath();
    return QDir::toNativeSeparators(path == home || path.startsWith(home + u'/') ? u'~' + path.sliced(home.size()) : path);
}

PlaceLabel::PlaceLabel(QWidget *parent) : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
}

QSize PlaceLabel::sizeHint() const
{
    return QSize(60, fontMetrics().height());
}

void PlaceLabel::setPlace(const Place &place)
{
    mPlace = place;
    setCursor(place.path.isEmpty() || !place.isLocal ? Qt::ArrowCursor : Qt::PointingHandCursor);
    setToolTip(place.path.isEmpty() ? QString()
               : plainTip(QDir::toNativeSeparators(place.path) + (place.rest.isEmpty() ? QString() : u'\n' + place.rest)
                 + u'\n' + (place.isLocal ? tr("Click to open the folder. Right-click to copy the path.") : tr("Right-click to copy the path."))));
    update();
}

// Where the file is. It can be gone, and the folder with it.
QString PlaceLabel::folderToOpen() const
{
    QFileInfo info(mPlace.path);
    while (!info.isDir() && !info.isRoot()) {
        info.setFile(info.path());
    }
    return info.filePath();
}

void PlaceLabel::openFolder()
{
    ActionLog::add(u"command"_s, {{u"name"_s, u"Open the folder"_s}});
    QDesktopServices::openUrl(QUrl::fromLocalFile(folderToOpen()));
}

void PlaceLabel::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && mPlace.isLocal && !mPlace.path.isEmpty() && rect().contains(event->position().toPoint())) {
        openFolder();
    }
}

void PlaceLabel::contextMenuEvent(QContextMenuEvent *event)
{
    if (mPlace.path.isEmpty()) {
        return;
    }
    auto *menu = makeMenu(this);
    if (mPlace.isLocal) {
        menu->addAction(tr("Open Folder"), this, &PlaceLabel::openFolder);
    }
    menu->addAction(tr("Copy Path"), this, [path = mPlace.path]() { QApplication::clipboard()->setText(QDir::toNativeSeparators(path)); });
    menu->popup(event->globalPos());
}

void PlaceLabel::enterEvent(QEnterEvent *event)
{
    mHovered = mPlace.isLocal;
    update();
    QWidget::enterEvent(event);
}

void PlaceLabel::leaveEvent(QEvent *event)
{
    mHovered = false;
    update();
    QWidget::leaveEvent(event);
}

void PlaceLabel::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QFont strong = font();
    strong.setWeight(QFont::Medium);
    const QFontMetrics metrics(strong);
    const int space = metrics.horizontalAdvance(u' ');
    QRect rect = this->rect();
    if (mPlace.color.isValid()) {
        const int chip = metrics.height() * 2 / 3;
        painter.setPen(Qt::NoPen);
        painter.setBrush(mPlace.color);
        painter.drawRoundedRect(QRectF(rect.left(), rect.center().y() - chip / 2.0 + 0.5, chip, chip), 3, 3);
        rect.setLeft(rect.left() + chip + 2 * space);
    }
    auto draw = [&](const QString &text, const QColor &color, const QFont &with, Qt::TextElideMode mode) {
        const QFontMetrics fm(with);
        if (text.isEmpty()) {
            return;
        }
        const QString shown = fm.elidedText(text, mode, rect.width());
        painter.setFont(with);
        painter.setPen(color);
        painter.drawText(rect, Qt::AlignLeft | Qt::AlignVCenter, shown);
        rect.setLeft(rect.left() + fm.horizontalAdvance(shown) + 2 * space);
    };
    draw(mPlace.repo, colors().title, strong, Qt::ElideMiddle);
    draw(mPlace.file, mPlace.repo.isEmpty() ? colors().title : colors().accentText, strong, Qt::ElideLeft);
    if (rect.width() > 8 * space) {
        QFont link = font();
        link.setUnderline(mHovered);
        draw(shortPath(mPlace.folder), mHovered ? colors().title : colors().muted, link, Qt::ElideMiddle);
    }
    if (rect.width() > 8 * space) {
        draw(mPlace.rest, colors().muted, font(), Qt::ElideRight);
    }
}
