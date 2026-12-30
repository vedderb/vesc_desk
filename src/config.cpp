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

#include "config.h"
#include "version.h"
#include <QCryptographicHash>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

static QString shortHash(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex().left(6));
}

QString configFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u'/' + QStringLiteral(APP_NAME);
}

QString settingsFile()
{
    return configFolder() + u'/' + QStringLiteral(APP_NAME) + u".ini"_s;
}

QSettings settings()
{
    return QSettings(settingsFile(), QSettings::IniFormat);
}

QString stateFileFor(const QString &opened)
{
    const QString path = QFileInfo(opened).absoluteFilePath();
    if (path.endsWith(".repowatch"_L1)) {
        return path;
    }
    const QString name = QFileInfo(path).completeBaseName();
    return u"%1/tabs/%2-%3.repowatch"_s.arg(configFolder(), name.isEmpty() ? u"tab"_s : name, shortHash(path));
}

QString tabIdFor(const QString &stateFile)
{
    return shortHash(QFileInfo(stateFile).absoluteFilePath());
}
