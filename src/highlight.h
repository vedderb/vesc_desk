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

#ifndef HIGHLIGHT_H
#define HIGHLIGHT_H

#include <QColor>
#include <QList>
#include <QString>

// Syntax highlighting of one line at a time. Only a small state is needed from the line before, so that just the lines
// that can be seen have to be highlighted.

enum class Language : quint8 { None, Cpp, JavaScript, Python, Shell, Config, Json, Lisp, Markdown, Xml };

enum class Style : quint8 { Comment, String, Number, Keyword, Type, Function, Preprocessor, Key, Heading };

struct StyledPart {
    int start;
    int length;
    Style style;
};

Language languageOf(const QString &path); // Or of a name such as cpp

// Returns the state for the next line. The first line has state 0.
quint8 highlightLine(Language language, QStringView line, quint8 state, QList<StyledPart> *parts = nullptr);

QString coloredHtml(const QString &code, Language language);

// The state of the first line of some lines from the middle of a file, as far as that can be seen from them
quint8 guessState(Language language, const QList<QStringView> &lines);

QColor styleColor(Style style, bool dark);

#endif // HIGHLIGHT_H
