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

#ifndef USAGEPANEL_H
#define USAGEPANEL_H

#include "agentchat.h"
#include "menus.h"

class QGridLayout;

// How much is used, and a line at how much of the time has passed
class UsageBar : public QWidget
{
public:
    UsageBar(double used, double passed); // Both from 0 to 1. Without the line when the time is negative.
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    double mUsed, mPassed;
};

// The limits of the account and the cost without them, above the button with the limit that is closest
class UsagePanel : public PopupFrame
{
    Q_OBJECT

public:
    UsagePanel(AgentChat *chat, QWidget *parent);

private:
    void showLimits();

    AgentChat *mChat;
    QGridLayout *mGrid;
};

QList<AgentChat::Limit> currentLimits(const AgentChat &chat); // Those that started again since they were told are not used yet

#endif // USAGEPANEL_H
