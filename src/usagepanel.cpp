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

#include "usagepanel.h"
#include "theme.h"
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <array>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 hour = 3600, day = 24 * hour;

int zoomed(double size)
{
    return qRound(size * textZoom());
}

QString timeText(const QDateTime &time)
{
    const QString date = time.date() == QDate::currentDate() ? QString() : QLocale().toString(time.date(), u"ddd d MMM "_s);
    return date + QLocale().toString(time.time(), QLocale::ShortFormat);
}

QString passedText(qint64 passed, qint64 seconds)
{
    if (seconds >= day) {
        return UsagePanel::tr("Day %1 of %2").arg(passed / day + 1).arg(seconds / day);
    }
    return UsagePanel::tr("%1 h %2 min of %3 h").arg(passed / hour).arg(passed % hour / 60).arg(seconds / hour);
}

QLabel *makeLabel(const QString &text, const char *name = "")
{
    auto *label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setObjectName(QLatin1StringView(name));
    return label;
}

} // namespace

QList<AgentChat::Limit> currentLimits(const AgentChat &chat)
{
    QList<AgentChat::Limit> limits = chat.limits();
    for (AgentChat::Limit &limit : limits) {
        if (limit.resets <= QDateTime::currentDateTime()) {
            limit.percent = limit.resets.isValid() ? 0 : limit.percent;
            limit.resets = {};
        }
    }
    return limits;
}

UsageBar::UsageBar(double used, double passed) : mUsed(used), mPassed(passed)
{
}

QSize UsageBar::sizeHint() const
{
    return {zoomed(320), zoomed(16)};
}

void UsageBar::paintEvent(QPaintEvent *)
{
    constexpr double much = 0.9;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const double high = zoomed(8), round = high / 2;
    const QRectF bar(0.5, (height() - high) / 2, width() - 1, high);
    painter.setPen(colors().lineStrong);
    painter.setBrush(colors().well);
    painter.drawRoundedRect(bar, round, round);
    painter.setPen(Qt::NoPen);
    if (mUsed > 0) {
        painter.setBrush(mUsed >= much ? colors().noteLine : colors().accent);
        painter.drawRoundedRect(QRectF(bar.left(), bar.top(), qBound(high, mUsed * bar.width(), bar.width()), high), round, round);
    }
    if (mPassed >= 0) {
        const double wide = zoomed(3);
        painter.setBrush(colors().title);
        painter.drawRoundedRect(QRectF(mPassed * (width() - wide), 0, wide, height()), 1, 1);
    }
}

UsagePanel::UsagePanel(AgentChat *chat, QWidget *parent) : PopupFrame(parent), mChat(chat), mGrid(new QGridLayout(this))
{
    setObjectName(u"usagePanel"_s);
    setAttribute(Qt::WA_NoMouseReplay); // A click on the button closes it, and does not open it again
    mGrid->setContentsMargins(zoomed(12), zoomed(10), zoomed(12), zoomed(12));
    mGrid->setVerticalSpacing(zoomed(2));
    mGrid->setSizeConstraint(QLayout::SetFixedSize);
    connect(chat, &AgentChat::limitsChanged, this, &UsagePanel::showLimits);
    showLimits();
}

void UsagePanel::showLimits()
{
    while (const QLayoutItem *item = mGrid->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    int row = 0;
    for (const AgentChat::Limit &limit : currentLimits(*mChat)) {
        const bool hasTime = limit.resets.isValid() && limit.seconds > 0;
        const qint64 passed = hasTime ? qBound(qint64(0), limit.seconds - QDateTime::currentDateTime().secsTo(limit.resets), limit.seconds - 1) : 0;
        auto *bar = new UsageBar(limit.percent / 100, hasTime ? double(passed) / double(limit.seconds) : -1);
        bar->setToolTip(tr("The bar is what you used, and the line is where the time is.\nYou use it faster than it lasts when the bar is ahead of the line."));
        mGrid->addWidget(makeLabel(limit.name), row, 0);
        mGrid->addWidget(makeLabel(tr("%1 %").arg(qRound(limit.percent))), row, 1, Qt::AlignRight);
        mGrid->addWidget(bar, row + 1, 0, 1, 2);
        mGrid->addWidget(makeLabel(limit.resets.isValid() ? tr("Starts again %1").arg(timeText(limit.resets))
                                    : limit.seconds > 0 ? tr("Not started") : QString(), "hint"), row + 2, 0);
        mGrid->addWidget(makeLabel(hasTime ? passedText(passed, limit.seconds) : QString(), "hint"), row + 2, 1, Qt::AlignRight);
        mGrid->setRowMinimumHeight(row + 3, zoomed(8));
        row += 4;
    }

    const AgentChat::Billing &billing = mChat->billing();
    const bool isPlan = billing.paidLogin.isEmpty();
    auto *extra = makeLabel(isPlan ? tr("Extra usage") : tr("Paid for each use"));
    auto *value = makeLabel(!isPlan ? billing.paidLogin : billing.extra == AgentChat::Billing::On ? tr("On, costs more than the plan")
                            : billing.extra == AgentChat::Billing::Off ? tr("Off") : tr("Not known"));
    for (QLabel *label : {extra, value}) {
        label->setToolTip(isPlan ? tr("When it is off Claude stops at a limit, and nothing is paid apart from the plan.\nWhen it is on it goes on at the prices of the API.")
                                 : tr("This login is not a plan that is known, so each message can cost money."));
    }
    mGrid->addWidget(extra, row, 0);
    mGrid->addWidget(value, row, 1, Qt::AlignRight);
    mGrid->setRowMinimumHeight(row + 1, zoomed(8));
    row += 2;

    const TokenCost &cost = mChat->cost();
    const auto amount = [&cost](double dollars) {
        if (!cost.isRead) {
            return tr("Adds up…");
        }
        return cost.since.isValid() ? tr("$%1").arg(QLocale().toString(dollars, 'f', dollars < 10 ? 2 : 0)) : tr("Not known");
    };
    const bool isShorter = cost.since.isValid() && cost.since.daysTo(QDateTime::currentDateTime()) < 29;
    const QString toolTip = tr("What the tokens would cost with the prices for those who pay for each use.\n"
                               "It is for all conversations with Claude Code that are saved on the computer of this chat,\n"
                               "but not for deleted ones, other computers, claude.ai and searches in the web.");
    const QList<std::array<QLabel *, 2>> lines{
        {makeLabel(tr("Cost without a plan")), makeLabel(cost.checked.isValid() ? tr("Prices of %1").arg(QLocale().toString(cost.checked, u"d MMM yyyy"_s)) : QString(), "hint")},
        {makeLabel(tr("Last 24 hours"), "hint"), makeLabel(amount(cost.day))},
        {makeLabel(isShorter ? tr("Last 30 days, saved since %1").arg(QLocale().toString(cost.since.toLocalTime().date(), u"d MMM"_s)) : tr("Last 30 days"), "hint"),
         makeLabel(amount(cost.month))}};
    for (const auto &[name, value] : lines) {
        name->setToolTip(toolTip);
        value->setToolTip(toolTip);
        mGrid->addWidget(name, row, 0);
        mGrid->addWidget(value, row++, 1, Qt::AlignRight);
    }
    if (!cost.withoutPrice.isEmpty()) {
        mGrid->addWidget(makeLabel(tr("Without %1, as the price is not known").arg(cost.withoutPrice.join(u", "_s)), "hint"), row, 0, 1, 2);
    }
}
