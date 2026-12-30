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

#include "filelink.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

FileLink FileLink::find(const QString &link, const QStringList &folders)
{
    static const QRegularExpression parts(u"^(?:file://)?(.*?)(?:(?::|#L)(\\d+))?(?:[:-]L?\\d+)?$"_s);
    const QRegularExpressionMatch match = parts.match(link);
    QString name = match.captured(1);
    if (name.startsWith("~/"_L1)) {
        name.replace(0, 1, QDir::homePath());
    }
    for (const QString &folder : folders) {
        const QString path = QDir::cleanPath(QDir(folder).absoluteFilePath(name));
        if (QFileInfo(path).isFile()) {
            return {path, match.captured(2).toInt()};
        }
    }
    return {};
}
