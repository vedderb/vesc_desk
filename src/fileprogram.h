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

#ifndef FILEPROGRAM_H
#define FILEPROGRAM_H

#include <QIcon>
#include <QString>

// The program that the system opens a file with, for files that are more than text and that are not shown here themselves, such as
// those of KiCad. Without a name for all others: code, text, Markdown, pictures and what the system has no program for.
struct FileProgram {
    QString name;
    QIcon icon;
};
const FileProgram &programFor(const QString &file); // From its name. The file does not have to be there.
QString programEnding(const QString &file); // What decides it, such as ".kicad_pro". Empty when there can be none.

#endif // FILEPROGRAM_H
