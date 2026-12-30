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

#ifndef LOCATION_H
#define LOCATION_H

#include "diff.h"
#include "repo.h"
#include <QIcon>
#include <QPointer>

class QSettings;

// Something that can be shown: the changes of a repository or a file, or a whole file
struct Location {
    QPointer<Repo> repo;
    QString path = {}; // Empty for all changes of the repository
    bool wholeFile = false;
    QString commit = {}; // Empty for what is there now
    int firstLine = 0; // A range to point out
    int lastLine = 0;
    QString note = {}; // Shown above the range
    QString label = {}; // Only for a list of places
    int top = -1; // Where it was scrolled to
    QList<ShownLines> more = {}; // Around the changes

    bool isSameFile(const Location &other) const
    {
        return repo == other.repo && path == other.path && commit == other.commit;
    }
    bool isSamePlace(const Location &other) const
    {
        return isSameFile(other) && wholeFile == other.wholeFile && firstLine == other.firstLine
               && lastLine == other.lastLine && note == other.note;
    }
};

// What the user wrote about some lines, to send it to an agent
struct Comment {
    Location location;
    QString code; // The lines as they were then, with + and - as in a patch
    QString text;
    bool sent = false;
};

QIcon colorIcon(const QColor &color); // For the repository
QString rangeText(const Location &location); // Such as ":12-20"

// In the group or array that the settings are in
void writeLocation(QSettings &settings, const Location &location);
Location readLocation(const QSettings &settings, const QList<Repo *> &repos); // Without a repository when it is not one of these

#endif // LOCATION_H
