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

#ifndef LISTBAR_H
#define LISTBAR_H

#include <QWidget>

class QPushButton;

// The buttons above the list. When it is narrow some of them only have their symbol, and when it is very narrow the others too.
class ListBar : public QWidget
{
public:
    struct Button {
        QPushButton *button;
        QString symbol = {}; // Only for those that have it instead of their text
        QString text = {};
    };
    ListBar(const QList<QPushButton *> &first, const QList<Button> &last, QWidget *parent = nullptr);
    QSize minimumSizeHint() const override;
    void updateSymbols(); // After the colors changed

protected:
    bool event(QEvent *event) override;

private:
    enum Texts { None, Last, All };
    int widthWith(Texts texts) const;

    QList<Button> mFirst, mLast;
    Texts mTexts = All;
};

#endif // LISTBAR_H
