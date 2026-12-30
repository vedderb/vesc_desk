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

#include "boxdrawing.h"
#include <QPainterPath>
#include <array>

namespace {

// From U+2500 on: how thick the lines to the left, up, right and down are. Without any it is handled below or not at all.
constexpr char arms[] =
    "1010 2020 0101 0202 0000 0000 0000 0000 0000 0000 0000 0000 0011 0021 0012 0022 "
    "1001 2001 1002 2002 0110 0120 0210 0220 1100 2100 1200 2200 0111 0121 0211 0112 "
    "0212 0221 0122 0222 1101 2101 1201 1102 1202 2201 2102 2202 1011 2011 1021 2021 "
    "1012 2012 1022 2022 1110 2110 1120 2120 1210 2210 1220 2220 1111 2111 1121 2121 "
    "1211 1112 1212 2211 1221 2112 1122 2221 2122 2212 1222 2222 0000 0000 0000 0000 "
    "0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 "
    "0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 0000 "
    "0000 0000 0000 0000 1000 0100 0010 0001 2000 0200 0020 0002 1020 0102 2010 0201 ";

// From U+2596 on: which quarters are filled. 1 is upper left, 2 upper right, 4 lower left and 8 lower right.
constexpr std::array quarters = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14};

void drawLines(QPainter *painter, const QRect &cell, const char *arm, const QColor &color)
{
    const int thin = qMax(1, qRound(cell.width() / 8.0));
    auto thickness = [&](char arm) { return (arm - '0') * thin; };
    const int left = thickness(arm[0]), up = thickness(arm[1]), right = thickness(arm[2]), down = thickness(arm[3]);
    auto middle = [](int from, int size, int thick) { return from + (size - thick) / 2; };
    // Each one goes over the middle to the other side of the lines that cross it
    const int across = qMax(up, down), along = qMax(left, right);
    const int x = middle(cell.left(), cell.width(), across), y = middle(cell.top(), cell.height(), along);
    auto fill = [&](int x, int y, int width, int height) { painter->fillRect(QRect(x, y, width, height), color); };
    if (left > 0) {
        fill(cell.left(), middle(cell.top(), cell.height(), left), x + qMax(across, right > 0 ? 0 : 1) - cell.left(), left);
    }
    if (right > 0) {
        fill(x, middle(cell.top(), cell.height(), right), cell.left() + cell.width() - x, right);
    }
    if (up > 0) {
        fill(middle(cell.left(), cell.width(), up), cell.top(), up, y + qMax(along, down > 0 ? 0 : 1) - cell.top());
    }
    if (down > 0) {
        fill(middle(cell.left(), cell.width(), down), y, down, cell.top() + cell.height() - y);
    }
}

// ╭ ╮ ╯ ╰
void drawCorner(QPainter *painter, const QRect &cell, bool toRight, bool toBottom, const QColor &color)
{
    const int thin = qMax(1, qRound(cell.width() / 8.0));
    const double x = cell.left() + (cell.width() - thin) / 2 + thin / 2.0;
    const double y = cell.top() + (cell.height() - thin) / 2 + thin / 2.0;
    const double endX = toRight ? cell.left() + cell.width() : cell.left();
    const double endY = toBottom ? cell.top() + cell.height() : cell.top();
    const double radius = cell.width() / 2.0;
    QPainterPath path(QPointF(endX, y));
    path.quadTo(QPointF(x, y), QPointF(x, y + (toBottom ? radius : -radius)));
    path.lineTo(x, endY);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(color, thin, Qt::SolidLine, Qt::FlatCap));
    painter->drawPath(path);
    painter->restore();
}

} // namespace

bool drawBox(QPainter *painter, const QRect &cell, char32_t c, const QColor &color)
{
    if (c < 0x2500 || c > 0x259f) {
        return false;
    }
    const int width = cell.width(), height = cell.height();
    auto fill = [&](int x, int y, int w, int h) { painter->fillRect(QRect(cell.left() + x, cell.top() + y, w, h), color); };
    if (c < 0x2580) {
        const char *arm = arms + 5 * (c - 0x2500);
        if (c >= 0x256d && c <= 0x2570) {
            drawCorner(painter, cell, c == 0x256d || c == 0x2570, c == 0x256d || c == 0x256e, color);
            return true;
        } else if (QByteArrayView(arm, 4) == "0000") {
            return false; // Dashes, double lines and diagonals
        }
        drawLines(painter, cell, arm, color);
    } else if (c == 0x2580) {
        fill(0, 0, width, height / 2);
    } else if (c <= 0x2588) { // From the bottom in eighths
        const int part = qRound(height * int(c - 0x2580) / 8.0);
        fill(0, c == 0x2584 ? height / 2 : height - part, width, c == 0x2584 ? height - height / 2 : part);
    } else if (c <= 0x258f) { // From the left
        fill(0, 0, c == 0x258c ? width / 2 : qMax(1, qRound(width * int(0x2590 - c) / 8.0)), height);
    } else if (c == 0x2590) {
        fill(width / 2, 0, width - width / 2, height);
    } else if (c <= 0x2593) { // Shades
        QColor shade = color;
        shade.setAlphaF(color.alphaF() * float(c - 0x2590) / 4);
        painter->fillRect(cell, shade);
    } else if (c == 0x2594) {
        fill(0, 0, width, qMax(1, height / 8));
    } else if (c == 0x2595) {
        fill(width - qMax(1, width / 8), 0, qMax(1, width / 8), height);
    } else {
        const int filled = quarters[c - 0x2596];
        for (int i = 0; i < 4; i++) {
            if (filled & (1 << i)) {
                const int x = i % 2 ? width / 2 : 0, y = i / 2 ? height / 2 : 0;
                fill(x, y, i % 2 ? width - width / 2 : width / 2, i / 2 ? height - height / 2 : height / 2);
            }
        }
    }
    return true;
}
