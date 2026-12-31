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

#ifndef SYMBOLS_H
#define SYMBOLS_H

#include <QIcon>
#include <QString>

class QPainter;
class QRectF;

// Simple drawings with thin lines, in any color and size
void drawSymbol(QPainter *painter, const QRectF &rect, const QString &name, const QColor &color);
bool isAlone(const QByteArray &svg); // It asks for nothing from the network. On Windows a file name can do that too.
QIcon symbolIcon(const QString &name, const QColor &color = QColor()); // Without one in the color of text now

#endif // SYMBOLS_H
