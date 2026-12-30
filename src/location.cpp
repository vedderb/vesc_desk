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

#include "location.h"
#include <QPainter>
#include <QPixmap>
#include <QSettings>

using namespace Qt::StringLiterals;

QIcon colorIcon(const QColor &color)
{
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(4, 4, 24, 24, 6, 6);
    return pixmap;
}

QString rangeText(const Location &location)
{
    if (location.firstLine <= 0) {
        return QString();
    }
    return u":%1"_s.arg(location.firstLine)
           + (location.lastLine > location.firstLine ? u"-%1"_s.arg(location.lastLine) : QString());
}

void writeLocation(QSettings &settings, const Location &location)
{
    settings.setValue("repository"_L1, location.repo ? location.repo->path() : QString());
    settings.setValue("file"_L1, location.path);
    settings.setValue("wholeFile"_L1, location.wholeFile);
    settings.setValue("commit"_L1, location.commit);
    settings.setValue("firstLine"_L1, location.firstLine);
    settings.setValue("lastLine"_L1, location.lastLine);
    settings.setValue("note"_L1, location.note);
    settings.setValue("label"_L1, location.label);
    settings.setValue("top"_L1, location.top);
}

Location readLocation(const QSettings &settings, const QList<Repo *> &repos)
{
    Location location;
    const QString path = settings.value("repository"_L1).toString();
    for (Repo *repo : repos) {
        if (repo->path() == path) {
            location.repo = repo;
        }
    }
    location.path = settings.value("file"_L1).toString();
    location.wholeFile = settings.value("wholeFile"_L1).toBool();
    location.commit = settings.value("commit"_L1).toString();
    location.firstLine = settings.value("firstLine"_L1).toInt();
    location.lastLine = settings.value("lastLine"_L1).toInt();
    location.note = settings.value("note"_L1).toString();
    location.label = settings.value("label"_L1).toString();
    location.top = settings.value("top"_L1, -1).toInt();
    return location;
}
