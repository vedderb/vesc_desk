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

#include "textchanges.h"
#include <algorithm>
#include <vector>

namespace {

constexpr qsizetype mostCells = 6000000; // Of the table below. More is only compared line by line.

// Words, spaces next to each other and all other characters on their own
QList<QStringView> wordsOf(QStringView text)
{
    const auto kind = [](QChar c) { return c.isLetterOrNumber() ? 1 : c.isSpace() && c != u'\n' ? 2 : 0; };
    QList<QStringView> words;
    for (qsizetype start = 0; start < text.size();) {
        qsizetype end = start + 1;
        while (end < text.size() && kind(text[start]) != 0 && kind(text[end]) == kind(text[start])) {
            end++;
        }
        words.append(text.sliced(start, end - start));
        start = end;
    }
    return words;
}

QList<QStringView> linesOf(QStringView text)
{
    QList<QStringView> lines;
    for (qsizetype start = 0; start <= text.size();) {
        const qsizetype end = text.indexOf(u'\n', start);
        const qsizetype next = end < 0 ? text.size() + 1 : end + 1;
        lines.append(text.sliced(start, qMin(next, text.size()) - start));
        start = next;
    }
    return lines;
}

// For each one in b the same one in a, or -1. The longest common sequence, or no more than both ends when that takes too much.
QList<int> partners(const QList<QStringView> &a, const QList<QStringView> &b)
{
    QList<int> result(b.size(), -1);
    const qsizetype shorter = qMin(a.size(), b.size());
    qsizetype start = 0, end = 0;
    while (start < shorter && a[start] == b[start]) {
        result[start] = int(start);
        start++;
    }
    while (end < shorter - start && a[a.size() - 1 - end] == b[b.size() - 1 - end]) {
        result[b.size() - 1 - end] = int(a.size() - 1 - end);
        end++;
    }
    const qsizetype rows = a.size() - start - end, columns = b.size() - start - end;
    if (rows == 0 || columns == 0 || rows * columns > mostCells) {
        return result;
    }
    // How many are the same from each pair to the end
    std::vector<quint16> same(size_t((rows + 1) * (columns + 1)), 0);
    const auto at = [&](qsizetype row, qsizetype column) -> quint16 & { return same[size_t(row * (columns + 1) + column)]; };
    for (qsizetype row = rows - 1; row >= 0; row--) {
        for (qsizetype column = columns - 1; column >= 0; column--) {
            at(row, column) = a[start + row] == b[start + column] ? quint16(qMin(at(row + 1, column + 1) + 1, 0xffff))
                                                                  : qMax(at(row + 1, column), at(row, column + 1));
        }
    }
    for (qsizetype row = 0, column = 0; row < rows && column < columns;) {
        if (a[start + row] == b[start + column]) {
            result[start + column++] = int(start + row++);
        } else {
            if (at(row + 1, column) >= at(row, column + 1)) {
                row++;
            } else {
                column++;
            }
        }
    }
    return result;
}

} // namespace

QList<TextPart> newParts(const QString &before, const QString &text)
{
    QList<TextPart> parts;
    const auto add = [&](qsizetype start, qsizetype length) {
        // Words with only a space between them are one part
        if (!parts.isEmpty() && QStringView(text).sliced(parts.last().start + parts.last().length,
                                                         start - parts.last().start - parts.last().length).trimmed().isEmpty()
            && !QStringView(text).sliced(parts.last().start, start - parts.last().start).contains(u'\n')) {
            parts.last().length = start + length - parts.last().start;
        } else {
            parts.append({start, length});
        }
    };
    // Whole lines first, and then the words in those that are different
    const QList<QStringView> oldLines = linesOf(before), lines = linesOf(text);
    const QList<int> same = partners(oldLines, lines);
    qsizetype pos = 0;
    int oldNext = 0;
    for (qsizetype line = 0; line < lines.size();) {
        if (same[line] >= 0) {
            oldNext = same[line] + 1;
            pos += lines[line++].size();
            continue;
        }
        qsizetype size = 0;
        while (line < lines.size() && same[line] < 0) {
            size += lines[line++].size();
        }
        const int oldEnd = line < lines.size() ? same[line] : int(oldLines.size());
        qsizetype oldPos = 0, oldSize = 0;
        for (int i = 0; i < oldEnd; i++) {
            (i < oldNext ? oldPos : oldSize) += oldLines[i].size();
        }
        const QList<QStringView> words = wordsOf(QStringView(text).sliced(pos, size));
        const QList<int> sameWords = partners(wordsOf(QStringView(before).sliced(oldPos, oldSize)), words);
        for (qsizetype i = 0; i < words.size(); i++) {
            if (sameWords[i] < 0 && !words[i].trimmed().isEmpty()) {
                add(pos, words[i].size());
            }
            pos += words[i].size();
        }
    }
    return parts;
}

QList<ChangedPlace> changedPlaces(const QString &before, const QString &text)
{
    QList<ChangedPlace> places;
    const QList<QStringView> oldLines = linesOf(before), lines = linesOf(text);
    const QList<int> same = partners(oldLines, lines);
    qsizetype oldLine = 0;
    for (qsizetype line = 0; line <= lines.size(); line++) {
        const qsizetype first = line;
        QString old, now;
        while (line < lines.size() && same[line] < 0) {
            now += lines[line++];
        }
        const qsizetype oldEnd = line < lines.size() ? same[line] : oldLines.size();
        while (oldLine < oldEnd) {
            old += oldLines[oldLine++];
        }
        oldLine++; // The one that is the same
        QStringList removed;
        const bool hasNew = !newParts(old, now).isEmpty();
        const QList<TextPart> gone = hasNew ? QList<TextPart>() : newParts(now, old);
        for (const TextPart &part : gone) {
            removed.append(old.sliced(part.start, part.length).simplified());
        }
        if (hasNew || !removed.isEmpty()) { // Otherwise only spaces or empty lines are different
            places.append({int(first), removed.join(u" … ")});
        }
    }
    return places;
}

QList<int> sameLines(const QString &before, const QString &text)
{
    return partners(linesOf(before), linesOf(text));
}

int lineNow(const QString &before, const QString &text, int line)
{
    const QList<int> same = sameLines(before, text);
    int now = 0;
    for (int i = 0; i < same.size(); i++) {
        if (same[i] >= 0 && same[i] <= line) {
            now = i + (same[i] == line ? 0 : 1);
        }
    }
    return now;
}
