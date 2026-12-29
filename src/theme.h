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
};
const Colors &colors();

void useOwnPlatformTheme(); // Before there is a QApplication
void applyTheme(bool light); // Can be called again
bool isLightWanted();
void setLightWanted(bool light);

#endif // THEME_H
