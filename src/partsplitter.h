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

#ifndef PARTSPLITTER_H
#define PARTSPLITTER_H

#include <QSplitter>

// Two widgets beside each other, where the right one keeps its part of the width when the window gets another size. One that is
// dragged to nothing is not hidden here, but by the one who owns it, so that its button knows.
class PartSplitter : public QSplitter
{
    Q_OBJECT

public:
    explicit PartSplitter(double part, QWidget *parent = nullptr);

    double part() const { return mPart; } // Of the right one, from 0 to 1
    void setPart(double part);
    void place(); // After one of them was shown

signals:
    void partChanged(); // By the user
    void draggedAway(QWidget *widget);

protected:
    QSplitterHandle *createHandle() override;
    bool eventFilter(QObject *object, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void released();

    double mPart;
};

#endif // PARTSPLITTER_H
