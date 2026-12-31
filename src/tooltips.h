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

#ifndef TOOLTIPS_H
#define TOOLTIPS_H

#include <QString>

// Qt shows a tooltip as one line, however long it is. With this they get several shorter ones. Needed once.
void setUpTooltips();
QString inLines(const QString &tip); // About as long as each other. It keeps the lines that it has.

#endif // TOOLTIPS_H
