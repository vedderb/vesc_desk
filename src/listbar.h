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

#ifndef LISTBAR_H
#define LISTBAR_H

#include <QStringList>
#include <QWidget>

class QPushButton;

// The buttons above the list. Those that also have a symbol show only that when the list is narrow.
class ListBar : public QWidget
{
public:
    explicit ListBar(const QList<QPushButton *> &buttons, QWidget *parent = nullptr);
    QSize minimumSizeHint() const override;

protected:
    bool event(QEvent *event) override;

private:
    int textWidth() const;
    int fullWidth() const;

    QList<QPushButton *> mButtons;
    QStringList mTexts;
    bool mHasTexts = true;
};

#endif // LISTBAR_H
