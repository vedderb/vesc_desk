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

#ifndef UPDATEBAR_H
#define UPDATEBAR_H

#include "updater.h"
#include <QWidget>

class QLabel;
class QPushButton;

// Beside the tabs when there is a newer program: to get it, and then to change to it
class UpdateBar : public QWidget
{
    Q_OBJECT

public:
    explicit UpdateBar(QWidget *parent = nullptr);
    Updater *updater() { return &mUpdater; }
    void offerRestart(); // The newer one is here
    void look(); // Now, and tell what came of it

signals:
    void restartWanted();

private:
    void update(); // What it says
    void showProgress(int percent);

    Updater mUpdater;
    QLabel *mText;
    QPushButton *mButton;
    bool mIsHere = false;
    bool mIsAsked = false; // By the user
};

#endif // UPDATEBAR_H
