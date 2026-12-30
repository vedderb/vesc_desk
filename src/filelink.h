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

#ifndef FILELINK_H
#define FILELINK_H

#include <QStringList>

// A file that a program or an agent names, such as src/net.cpp:120, and in Markdown also src/net.cpp#L120 and with a scheme
struct FileLink {
    QString path; // Empty when there is no such file
    int line = 0; // 0 when it is not known

    static FileLink find(const QString &link, const QStringList &folders); // In the first folder that has it
};

#endif // FILELINK_H
