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

#ifndef TESTPDF_H
#define TESTPDF_H

#include <QBuffer>
#include <QPainter>
#include <QPdfWriter>

// Each page is filled with the color and has "<word> on page <number>" in the middle
inline QByteArray makePdf(int pages, const QColor &color, const QString &word)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    {
        QPdfWriter writer(&buffer);
        writer.setPageMargins({});
        QPainter painter(&writer);
        painter.setFont(QFont(QStringLiteral("Roboto"), 20));
        for (int i = 1; i <= pages; i++) {
            if (i > 1) {
                writer.newPage();
            }
            const QRect page(0, 0, writer.width(), writer.height());
            painter.fillRect(page, color);
            painter.drawText(page, Qt::AlignCenter, word + QStringLiteral(" on page %1").arg(i));
        }
    }
    return buffer.data();
}

#endif // TESTPDF_H
