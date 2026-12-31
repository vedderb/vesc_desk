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

#ifndef BOXDRAWING_H
#define BOXDRAWING_H

#include <QPainter>

// Lines and blocks have to meet those in the cells beside them, which they do not when they come from a font. False for all other
// characters, and for the few that the font does well.
bool drawBox(QPainter *painter, const QRect &cell, char32_t character, const QColor &color);

#endif // BOXDRAWING_H
