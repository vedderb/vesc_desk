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

#ifndef THEME_H
#define THEME_H

#include <QColor>
#include <array>

class QAction;
class QActionGroup;
class QMenu;
class QWidget;

// The colors of the desktop UI of VESC Tool, and what this one needs besides them
struct Colors {
    bool dark = true;
    QColor frame, page, card, well, raised, lightest; // Surfaces, from the outside
    QColor title, text, muted, disabled; // Texts
    QColor line, lineStrong, scroll;
    QColor accent, accentFill, accentText, accentDim, selection, info;
    QColor added, removed; // Texts
    QColor addedLine, removedLine, addedMark, removedMark, changedLine; // Behind the text
    QColor hunkLine, fileLine, infoLine, noteRow, markedRow, noteLine;
    std::array<QColor, 16> terminal; // Black, red, green, yellow, blue, magenta, cyan, white, and the bright ones
};
const Colors &colors();

// The size of all text, where 1 is normal. Both can be called again at any time.
void applyTheme(bool light, double zoom = 1);
void applyZoom(double zoom);
double textZoom();
constexpr double smallestZoom = 0.6;
constexpr double largestZoom = 3;
bool isLightWanted();
void setLightWanted(bool light);
double zoomWanted();
void setZoomWanted(double zoom);

// What the choices after it are about. The titles of addSection() are not drawn with a style sheet.
void addMenuTitle(QMenu *menu, const QString &text, const QString &toolTip = QString());
// One of several choices
QAction *addMenuChoice(QActionGroup *group, const QString &text, bool checked);

void setStyleProperty(QWidget *widget, const char *name, bool value); // One that the style sheet uses, such as "primary"

#endif // THEME_H
