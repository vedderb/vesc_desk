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

#ifndef PLACELABEL_H
#define PLACELABEL_H

#include <QColor>
#include <QWidget>

// What is shown above a text, and always where it is in the file system. A click opens that folder.
class PlaceLabel : public QWidget
{
    Q_OBJECT

public:
    struct Place {
        QColor color; // Of the repository
        QString repo;
        QString file; // As it is shown
        QString folder; // Of the repository, or of the file when it is in none
        QString rest;
        QString path; // The whole one, of the file or the folder
        bool isLocal = true; // Or else its folder is on another computer and can not be opened
    };

    explicit PlaceLabel(QWidget *parent = nullptr);
    void setPlace(const Place &place);
    const Place &place() const { return mPlace; }
    QString folderToOpen() const;
    QSize sizeHint() const override;

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void openFolder();

    Place mPlace;
    bool mHovered = false;
};

QString shortPath(const QString &path); // With ~ for the folder of the user

#endif // PLACELABEL_H
