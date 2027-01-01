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

#ifndef TEXTCHANGES_H
#define TEXTCHANGES_H

#include <QList>
#include <QString>

struct TextPart {
    qsizetype start;
    qsizetype length;

    bool operator==(const TextPart &) const = default;
};

// The words in the text that are new or different
QList<TextPart> newParts(const QString &before, const QString &text);

// Lines next to each other that are different
struct ChangedPlace {
    int line; // From 0. Where it was when it is gone.
    QString removed; // Only when nothing is new there

    bool operator==(const ChangedPlace &) const = default;
};

QList<ChangedPlace> changedPlaces(const QString &before, const QString &text);

// For each line of the text the same one before, or -1
QList<int> sameLines(const QString &before, const QString &text);

// Where a line is now, from 0. For one that is gone it is where it was.
int lineNow(const QString &before, const QString &text, int line);

#endif // TEXTCHANGES_H
