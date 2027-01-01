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

#ifndef DIFF_H
#define DIFF_H

#include "git.h"
#include "highlight.h"
#include <QImage>

struct DiffLine {
    enum Kind : quint8 { Context, Added, Removed, Hunk, File, Info, Note, Blank }; // Blank is beside a line that only the other side has

    QString text; // Without the sign in front
    int oldNumber = 0; // 0 when there is none
    int newNumber = 0;
    struct Mark {
        int start, length;
    };
    QList<Mark> marks; // The parts that are different from the line that it replaces
    Kind kind = Context;
    Language language = Language::None;
    quint8 state = 0; // For the highlighting, see highlightLine
    bool marked = false; // It is in the range that is pointed out
    bool changed = false; // When a whole file is shown: this line is new or changed
    bool removedAbove = false; // The same, and lines before it were removed
    int hidden = 0; // For a hunk: how many lines of the file are left out there, or -1 when there are some and it is not known
};

// Lines around the changes that are shown too. With the numbers before the change, as those stay the same while the file changes.
struct ShownLines {
    QString file;
    int first = 0, last = 0;

    bool operator==(const ShownLines &) const = default;
};

// How the text before a change and the one after it are shown
enum class Sides {
    One, // In the same text
    Joined, // Side by side, each side as it is. What belongs together is not always at the same height.
    Aligned, // Side by side, with blank lines where only the other side has something
    Page // Beside the page that a Markdown file makes. The text itself is then as in One, see DiffRequest::withPage.
};

// Lines before a change and those that they became. One of the counts can be 0.
struct DiffBlock {
    int before, beforeCount; // The first one, from 0
    int now, nowCount;
    bool isNote = false; // Not a change
};

// A file that is a picture, as it was or as it is now
struct Picture {
    bool isThere = false;
    QImage image; // Null when it can not be read. Very large ones are made smaller.
    QSize size; // That it has, or that a drawing should have
    QString format; // Such as "PNG"
    qint64 bytes = 0;
    bool isDrawing = false; // SVG, which has no pixels
    QByteArray pdf = {}; // All of it when it is one, and then there is no image
};

QString inOneLine(const QString &path); // As it is in the line with the name of a file, as a name can have line breaks
bool isPicture(const QString &path); // From its name
bool isDrawing(const QString &path); // A picture that is also text
bool isPdf(const QString &path); // Which is shown as a picture too

struct Diff {
    Picture pictureBefore, pictureNow; // When one of them is there they are shown and not the lines
    bool isPictureChanged = false;
    QList<DiffLine> lines;
    QList<DiffLine> before; // Side by side these are the lines before the change. Empty when there is only one side.
    QList<DiffBlock> blocks; // Only when they are joined
    QString page; // The whole Markdown text as it is now, to show it as a page
    bool wrap = false; // Long lines go on below, as in Markdown a paragraph is often one line
    int added = 0, removed = 0; // Only from diffOf
    QString error;
};

struct DiffRequest {
    QString path; // Of the repository
    QString against; // The commit to compare with
    QList<FileChange> files;
    bool withHeaders = false; // A line with the name before each file. The files are then in the order of their names.

    QList<ShownLines> more = {};
    QString folder = {}; // Only what is in it, for a commit
    QString file = {}; // Only this one, for what is about one file: all of it, its page or the picture
    bool wholeFile = false; // The file as it is and not its changes
    Sides sides = Sides::One; // The others only when there is something on both sides
    bool withPage = false; // Also the text for the page
    bool withPictures = false; // When the file is one
    QString commit = {}; // The changes or the file in this commit, and not those that are there now

    int firstLine = 0; // The range to point out, with the numbers of the new file
    int lastLine = 0;
    QString note = {}; // Shown above the range
};

// Reads what is asked for. Waits for git.
Diff readDiff(const DiffRequest &request, const CancelFlag &cancel = {});

// Two versions of a text, such as a part of the file with this name that starts at a line. All of both is shown.
Diff diffOf(const QString &before, const QString &now, const QString &name, int firstLine);

// Lines from the output of git diff, by the name of the file
QHash<QString, QList<DiffLine>> parseDiff(const QByteArray &data, int maxLines);

#endif // DIFF_H
