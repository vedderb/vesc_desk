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

#ifndef LOWERPANEL_H
#define LOWERPANEL_H

#include <QVariantAnimation>
#include <QWidget>

class PartSplitter;
class QBoxLayout;
class QSettings;
class QSplitter;
class QStackedWidget;
class QToolButton;

// The part at the bottom of a tab, for the terminals. Only a bar with buttons is there until it is open. Then they slide up below
// the bar. Something else, which is the chats, can be beside them or there alone.
class LowerPanel : public QWidget
{
    Q_OBJECT

public:
    explicit LowerPanel(QWidget *parent = nullptr);

    QSplitter *placeBelow(QWidget *upper); // Returns both of them
    void setSplitter(QSplitter *splitter) { mSplitter = splitter; } // That has this as the last one, instead of placeBelow
    bool isOpen() const { return mOpen; } // The terminals
    QToolButton *button() const { return mButton; }
    QBoxLayout *bar() const { return mBar; }
    QStackedWidget *stack() const { return mStack; } // The terminals
    void showTerminals(bool shown); // The tabs in the bar are up to the one who calls it, and then update
    void updateParts(); // Slides to where it should be now
    void loadSizes(const QSettings &settings);
    void saveSizes(QSettings &settings) const;

    // Something else beside the terminals, which is at their right. Its button is at the right end of the bar, and theirs at the left.
    void addButton(QWidget *button);
    void setGuest(QWidget *guest, QBoxLayout *bar); // nullptr takes it out, and then it needs another place
    void showGuest(bool shown);

    static QWidget *keepWidth(QWidget *button);

signals:
    void resized(); // By the user
    void draggedAway(); // The terminals, beside the guest
    void guestDraggedAway();

private:
    int barHeight() const;
    void setHeight(int height);
    bool isUp() const { return mOpen || mGuestShown; }
    void showParts();

    QSplitter *mSplitter = nullptr;
    PartSplitter *mParts; // The terminals and the guest
    QWidget *mOwn;
    QBoxLayout *mBar;
    QWidget *mLeft; // In the bar, with the button
    QWidget *mRight = nullptr;
    QToolButton *mButton;
    QStackedWidget *mStack;
    QWidget *mGuest = nullptr;
    QBoxLayout *mGuestBar = nullptr;
    bool mGuestShown = false;
    bool mOpen = false;
    bool mWasUp = false; // When it was placed the last time
    int mHeight = 0; // While it is up
    QVariantAnimation mSlide;
};

#endif // LOWERPANEL_H
