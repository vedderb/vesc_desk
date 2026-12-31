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

#include "symbols.h"
#include "theme.h"
#include <QHash>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>

using namespace Qt::StringLiterals;

namespace {

// The paths of an SVG that is 24 wide and high
const QHash<QString, QByteArray> &paths()
{
    static const QHash<QString, QByteArray> list{
        {u"search"_s, "M4 10.5a6.5 6.5 0 1 0 13 0a6.5 6.5 0 1 0-13 0M15.5 15.5L21 21"},
        {u"find"_s, "M4 5h16M4 11h6M4 17h5M12.5 15a3.5 3.5 0 1 0 7 0a3.5 3.5 0 1 0-7 0M18.6 17.6L21.5 20.5"},
        {u"history"_s, "M8 4L3.5 8.5L8 13M3.5 8.5H15a5 5 0 0 1 0 10H8"},
        {u"file"_s, "M6 3h8l5 5v13H6zM14 3v5h5M9 15h7M12.5 11.5v7"},
        {u"page"_s, "M5 3h14v18H5zM8.5 8h7M8.5 12h7M8.5 16h4"},
        {u"at-right"_s, "M3 5h18v14H3zM14.500 5v14M17 9h1.500M17 12h1.500"},
        {u"below"_s, "M3 5h18v14H3zM3 13h18M6 16h8"},
        {u"sides-one"_s, "M4 5h16v14H4zM7.5 9h9M7.5 12h9M7.5 15h5"},
        {u"sides-joined"_s, "M3 5h6v14H3zM15 5h6v14h-6zM9 9C12 9 12 12 15 12M9 12C12 12 12 16 15 16"},
        {u"sides-aligned"_s, "M3 5h18v14H3zM12 5v14M5.5 10h4M14.5 10h4M14.5 14h4"},
        {u"sides-page"_s, "M3 5h7v14H3zM5.5 9h2M5.5 12h2M5.5 15h2M13 5h8v14h-8zM15.500 9h3M15.500 12.500h3v3h-3z"},
        {u"tabs"_s, "M3 19V6h7l2 4h9v9z"},
        {u"place"_s, "M12 21.5c-4-5-6.5-8-6.5-11.5a6.5 6.5 0 0 1 13 0c0 3.500-2.500 6.500-6.500 11.500zM10 10a2 2 0 1 0 4 0a2 2 0 1 0-4 0"},
        {u"leave"_s, "M14 4h6v16h-6M15 12H4M8 8l-4 4l4 4"},
        {u"eye"_s, "M2 12c3-5 6.500-7 10-7s7 2 10 7c-3 5-6.500 7-10 7s-7-2-10-7zM9 12a3 3 0 1 0 6 0a3 3 0 1 0-6 0"},
        {u"pin"_s, "M8.500 3h7M10 3v6l-3 4.500h10L14 9V3M12 13.500V21"},
        {u"camera"_s, "M3 7.500h4.500L9 5h6l1.500 2.500H21V19H3zM8.500 13a3.500 3.500 0 1 0 7 0a3.500 3.500 0 1 0-7 0"},
        {u"close"_s, "M6 6l12 12M18 6L6 18"},
        {u"commits"_s, "M8.500 12a3.500 3.500 0 1 0 7 0a3.500 3.500 0 1 0-7 0M12 2.500v6M12 15.500v6"},
        {u"log"_s, "M4.500 5a2 2 0 1 0 4 0a2 2 0 1 0-4 0M4.500 19a2 2 0 1 0 4 0a2 2 0 1 0-4 0M6.500 7v10M6.500 13h4l3-3M15 9a2 2 0 1 0 4 0a2 2 0 1 0-4 0"},
        {u"window"_s, "M3 4.500h18v15H3zM3 8.500h18M6 6.500h.01M8.500 6.500h.01"},
        {u"terminal"_s, "M3 4.500h18v15H3zM7 9.500l3 2.500l-3 2.500M12.500 15H17"},
        {u"comment"_s, "M4 4.500h16V16h-9l-4 4v-4H4z"},
        {u"agent"_s, "M12 3l2.200 6.800L21 12l-6.800 2.200L12 21l-2.200-6.800L3 12l6.800-2.200z"},
        {u"save"_s, "M5 4h11l3 3v13H5zM8.500 4v4.500h6V4M8 20v-6.500h8V20"},
        {u"list"_s, "M9 6h11M9 12h11M9 18h11M4.500 6h.01M4.500 12h.01M4.500 18h.01"},
        {u"copy"_s, "M8.500 8.500H20V20H8.500zM4 15.500V4h11.500"},
        {u"edit"_s, "M4 20l1-4.500L16.500 4l3.500 3.500L8.500 19z"},
        {u"home"_s, "M3.500 11.500L12 4l8.500 7.500M6 9.500V20h12V9.500"},
        {u"text"_s, "M3 19L9 5l6 14M5 14.500h8M17 12h5M19.500 9.500v5"},
        {u"light"_s, "M8 12a4 4 0 1 0 8 0a4 4 0 1 0-8 0M12 2.500V5M12 19v2.500M2.500 12H5M19 12h2.500M5.300 5.300L7 7M17 17l1.700 1.700M5.300 18.700L7 17M17 7l1.700-1.700"},
        {u"apps"_s, "M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z"},
        {u"plug"_s, "M9 3v5M15 3v5M6 8h12v3a6 6 0 0 1-12 0zM12 17v4"},
        {u"update"_s, "M12 4v11M7 10.500l5 5 5-5M5 20h14"},
        {u"restart"_s, "M20 12a8 8 0 1 1-2.500-5.800M20 3v5h-5"},
        {u"sliders"_s, "M4 8h8M16 8h4M4 16h4M12 16h8M12 8a2 2 0 1 0 4 0a2 2 0 1 0-4 0M8 16a2 2 0 1 0 4 0a2 2 0 1 0-4 0"},
        {u"bold"_s, "M7 5h6a3.500 3.500 0 0 1 0 7H7zM7 12h7a3.500 3.500 0 0 1 0 7H7z"},
        {u"italic"_s, "M10 5h7M7 19h7M14 5l-4 14"},
        {u"code"_s, "M8 7l-5 5l5 5M16 7l5 5l-5 5"},
        {u"link"_s, "M10 14a4 4 0 0 0 6 .5l3-3a4 4 0 0 0-6-6l-1 1M14 10a4 4 0 0 0-6-.5l-3 3a4 4 0 0 0 6 6l1-1"},
        {u"spelling"_s, "M3 14L7 4l4 10M4.500 10.500h5M12 17l3 3l6-7"},
        {u"left"_s, "M14.500 6l-6 6l6 6"},
        {u"right"_s, "M9.500 6l6 6l-6 6"},
        {u"up"_s, "M6 14.500l6-6l6 6"},
        {u"down"_s, "M6 9.500l6 6l6-6"},
        {u"minus"_s, "M6 12h12"},
        {u"plus"_s, "M6 12h12M12 6v12"},
    };
    return list;
}

} // namespace

void drawSymbol(QPainter *painter, const QRectF &rect, const QString &name, const QColor &color)
{
    const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path fill='none' stroke='" + color.name().toLatin1()
                           + "' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round' d='" + paths().value(name) + "'/></svg>";
    QSvgRenderer(svg).render(painter, rect);
}

bool isAlone(const QByteArray &svg)
{
    static const QRegularExpression network(u"href\\s*=\\s*[\"']\\s*[/\\\\]{2}"_s);
    return !network.match(QString::fromUtf8(svg)).hasMatch();
}

QIcon symbolIcon(const QString &name, const QColor &color)
{
    constexpr int size = 64; // It is made smaller
    QIcon icon;
    for (const QIcon::State state : {QIcon::Off, QIcon::On}) { // On for buttons that are checked
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        drawSymbol(&painter, QRectF(0, 0, size, size), name, color.isValid() ? color : state == QIcon::On ? colors().accentText : colors().title);
        painter.end();
        icon.addPixmap(pixmap, QIcon::Normal, state);
    }
    return icon;
}
