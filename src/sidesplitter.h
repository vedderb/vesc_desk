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

#ifndef SIDESPLITTER_H
#define SIDESPLITTER_H

#include <QSplitter>

// A list at the left, which gets wider with the size of the text so that the names in it can still be read. Smaller text gives
// the space back.
class SideSplitter : public QSplitter
{
    Q_OBJECT

public:
    explicit SideSplitter(int side, QWidget *parent = nullptr);
    void restore(const QByteArray &state);

protected:
    bool event(QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void remember();
    void adapt();

    double mSide; // How wide the list is with text of the normal size
    double mZoom; // That it has now
    bool mAdapting = false;
};

#endif // SIDESPLITTER_H
