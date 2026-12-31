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

#include "config.h"
#include "version.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

static QString shortHash(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex().left(6));
}

// Qt only knows these variables on Linux, and the tests need them on all systems
static QString place(const char *variable, QStandardPaths::StandardLocation usual)
{
    const QString folder = qEnvironmentVariable(variable);
    return (QDir::isAbsolutePath(folder) ? folder : QStandardPaths::writableLocation(usual)) + u'/' + QStringLiteral(PROGRAM_NAME);
}

QString configFolder()
{
    return place("XDG_CONFIG_HOME", QStandardPaths::GenericConfigLocation);
}

QString dataFolder()
{
    return place("XDG_DATA_HOME", QStandardPaths::GenericDataLocation);
}

QString settingsFile()
{
    return configFolder() + u'/' + QStringLiteral(PROGRAM_NAME) + u".ini"_s;
}

QSettings settings()
{
    return QSettings(settingsFile(), QSettings::IniFormat);
}

QString stateFileFor(const QString &opened)
{
    const QString path = QFileInfo(opened).absoluteFilePath();
    if (path.endsWith(".vesc_desk"_L1)) {
        return path;
    }
    const QString name = QFileInfo(path).completeBaseName();
    return u"%1/tabs/%2-%3.vesc_desk"_s.arg(configFolder(), name.isEmpty() ? u"tab"_s : name, shortHash(path));
}

QString tabIdFor(const QString &stateFile)
{
    return shortHash(QFileInfo(stateFile).absoluteFilePath());
}
