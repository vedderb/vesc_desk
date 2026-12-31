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

#include "tooltips.h"
#include <QApplication>
#include <QHelpEvent>
#include <QMenu>
#include <QTabBar>
#include <QTextDocument>
#include <QToolTip>

using namespace Qt::StringLiterals;

namespace {

constexpr int longest = 60; // Characters in a line

QStringList broken(const QString &text, int width)
{
    QStringList lines;
    for (QString line : text.split(u'\n')) {
        while (line.size() > width) {
            qsizetype space = line.lastIndexOf(u' ', width);
            space = space > 0 ? space : line.indexOf(u' ', width);
            if (space <= 0) {
                break; // Such as a long path
            }
            lines.append(line.first(space));
            line = line.sliced(space + 1);
        }
        lines.append(line);
    }
    return lines;
}

class TooltipRules : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        auto *widget = event->type() == QEvent::ToolTip ? qobject_cast<QWidget *>(object) : nullptr;
        if (!widget || qobject_cast<QTabBar *>(widget)) { // Each tab has its own, and they are short
            return false;
        }
        const auto *help = static_cast<QHelpEvent *>(event);
        QString tip = widget->toolTip();
        if (const auto *menu = qobject_cast<QMenu *>(widget)) {
            const QAction *action = menu->toolTipsVisible() ? menu->actionAt(help->pos()) : nullptr;
            tip = action ? action->toolTip() : QString();
        }
        const QString lines = inLines(tip);
        if (lines == tip) {
            return false; // Qt shows it
        }
        QToolTip::showText(help->globalPos(), lines, widget);
        return true;
    }
};

} // namespace

void setUpTooltips()
{
    qApp->installEventFilter(new TooltipRules(qApp));
}

QString inLines(const QString &tip)
{
    if (Qt::mightBeRichText(tip)) {
        return tip; // Qt breaks the lines of these
    }
    QStringList best = broken(tip, longest);
    // Narrower as long as it does not take more lines, or the last one could be a single word
    for (int width = longest - 1; width > longest / 3; width--) {
        const QStringList lines = broken(tip, width);
        if (lines.size() > best.size()) {
            break;
        }
        best = lines;
    }
    return best.join(u'\n');
}
