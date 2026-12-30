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

#ifndef PLACESPANEL_H
#define PLACESPANEL_H

#include "location.h"
#include <QDateTime>
#include <QTimer>
#include <QWidget>

class QLabel;
class QListWidget;

// Places from an agent or a search, in a list that the user can step through. It hides itself when there are none, and they also
// go when they were not used for some time.
class PlacesPanel : public QWidget
{
    Q_OBJECT

public:
    explicit PlacesPanel(QWidget *parent = nullptr);

    struct Before { // Where the user was
        Location location;
        bool follow = false;
    };
    void setPlaces(const QString &title, const QList<Location> &places, const Before &before);
    void clear();
    const QList<Location> &places() const { return mPlaces; }
    void changePlace(int step);
    void leave(); // Back to where the user was

    void save(QSettings &settings) const;
    void load(QSettings &settings, const QList<Repo *> &repos);

signals:
    void opened(const Location &location);
    void left(const PlacesPanel::Before &before);
    void changed(); // What is saved

private:
    void fill(const QString &title, const QList<Location> &places);
    void open(int row);
    void used(const QDateTime &when = QDateTime::currentDateTime());

    QLabel *mTitle;
    QListWidget *mList;
    QList<Location> mPlaces;
    Before mBefore;
    QTimer mTimer;
    QDateTime mUsed;
};

#endif // PLACESPANEL_H
