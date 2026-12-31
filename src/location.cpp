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
    QStringList more; // Such as "10-20 src/main.cpp"
    for (const ShownLines &lines : location.more) {
        more.append(u"%1-%2 %3"_s.arg(lines.first).arg(lines.last).arg(lines.file));
    }
    if (!more.isEmpty()) {
        settings.setValue("more"_L1, more);
    } else {
        settings.remove("more"_L1);
    }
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
    const QStringList more = settings.value("more"_L1).toStringList();
    for (const QString &lines : more) {
        const QString range = lines.section(u' ', 0, 0);
        location.more.append({lines.section(u' ', 1), range.section(u'-', 0, 0).toInt(), range.section(u'-', 1).toInt()});
    }
    return location;
}
