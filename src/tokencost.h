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

#ifndef TOKENCOST_H
#define TOKENCOST_H

#include <QDateTime>
#include <QStringList>

// What the tokens of Claude would cost without a plan, in USD
struct TokenCost {
    bool isRead = false; // Or it is not added up yet
    double day = 0, month = 0; // The last 24 hours and 30 days
    QDateTime since = {}; // The oldest answer in them. Not valid when there is none or the files are not understood.
    QStringList withoutPrice = {}; // Models that are not in the list and do not count
    QDate checked = {}; // The day of the prices

    bool operator==(const TokenCost &) const = default;
};

// From the conversations in the folder of Claude Code, which takes a second or more. The prices are as in res/prices.txt.
TokenCost readTokenCost(const QString &claudeFolder, const QByteArray &prices, const QDateTime &now);

#endif // TOKENCOST_H
