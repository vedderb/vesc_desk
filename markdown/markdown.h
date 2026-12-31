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

#ifndef MARKDOWN_H
#define MARKDOWN_H

#include <QColor>
#include <QList>
#include <QString>
#include <functional>

// Turns Markdown into the HTML that Qt can show, as in the help of VESC Tool. md4c finds out what is what, as on GitHub:
// tables, task lists, notes such as > [!TIP], and also HTML. It uses nothing else of this program.

struct MarkdownLook {
    QColor text, title, muted, link, line, codeBack, headBack, note, tip, important, warning, caution;
    QString codeFont;
    double size = 10; // Of the text, in points
    bool hasHtml = true; // Or it is shown as text, with everything that is hidden in it, for text that nobody should trust
    // The lines of a code block as HTML, with colors. The language is what is written after ```.
    std::function<QString(const QString &code, const QString &language)> colorCode;
};

struct MarkdownPage {
    struct Heading {
        int level;
        QString text;
        QString anchor; // As on GitHub: capacitors-and-fuses
        int line;
    };
    // In the HTML it is <img src="picture:N">, so that whoever shows it can choose its size
    struct Picture {
        QString address;
        QString alt;
        int width = 0; // When the page says it
    };
    // Each block starts with an anchor for its line in the text. Qt needs very long for a page where many names are different, so
    // they are used again: the name is line:N, where N is the index in blockLines modulo differentAnchors.
    QString html;
    QList<int> blockLines;
    static constexpr int differentAnchors = 64;
    QList<Heading> headings;
    QList<Picture> pictures;
};

MarkdownPage renderMarkdown(const QString &text, const MarkdownLook &look);

#endif // MARKDOWN_H
