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

#ifndef PICTUREVIEW_H
#define PICTUREVIEW_H

#include "diff.h"
#include <QPixmap>
#include <QWidget>

// A picture as it was before at the left, in red, and as it is now at the right, in green. Both have the same scale, so that one
// that got larger is larger. When there is only one it has all of the room.
class PictureView : public QWidget
{
    Q_OBJECT

public:
    explicit PictureView(QWidget *parent = nullptr);
    void setPictures(const Diff &diff);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    struct Side {
        Picture picture;
        QString title, about;
        QColor (*color)(); // Of the title, as the colors can change
        int light = 128; // How light it is, from 0 to 255, to have something behind it on which it can be seen
        QPixmap shown = {}; // In the size that it has now
    };
    double scaleFor(const QSize &room) const;
    void drawSide(QPainter &painter, Side &side, const QRect &rect, double scale);

    QList<Side> mSides;
};

#endif // PICTUREVIEW_H
