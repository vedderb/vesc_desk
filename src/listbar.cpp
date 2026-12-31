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

#include "listbar.h"
#include "symbols.h"
#include <QEvent>
#include <QLayout>
#include <QPushButton>

ListBar::ListBar(const QList<QPushButton *> &first, const QList<Button> &last, QWidget *parent) : QWidget(parent), mLast(last)
{
    for (QPushButton *button : first) {
        mFirst.append({button, QString(), button->text()});
    }
    for (Button &button : mLast) {
        button.text = button.button->text();
        button.button->setAccessibleName(button.text);
    }
}

QSize ListBar::minimumSizeHint() const
{
    return {widthWith(None), layout()->minimumSize().height()};
}

int ListBar::widthWith(Texts texts) const
{
    int width = layout()->minimumSize().width();
    const auto add = [&](const QList<Button> &buttons, Texts from) {
        for (const Button &button : buttons) {
            const int more = button.button->fontMetrics().size(Qt::TextShowMnemonic, button.text).width()
                             - (button.symbol.isEmpty() ? 0 : button.button->iconSize().width() + 4); // As QPushButton does
            width += (int(texts >= from) - int(mTexts >= from)) * more;
        }
    };
    add(mFirst, All);
    add(mLast, Last);
    return width;
}

bool ListBar::event(QEvent *event)
{
    const bool done = QWidget::event(event);
    if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest) {
        const Texts texts = width() >= widthWith(All) ? All : width() >= widthWith(Last) ? Last : None;
        if (texts != mTexts) {
            mTexts = texts;
            for (const Button &button : std::as_const(mFirst)) {
                button.button->setText(texts == All ? button.text : QString());
            }
            for (const Button &button : std::as_const(mLast)) {
                button.button->setText(texts == None ? QString() : button.text);
            }
            updateSymbols();
        }
    }
    return done;
}

void ListBar::updateSymbols()
{
    for (const Button &button : std::as_const(mLast)) {
        button.button->setIcon(mTexts == None ? symbolIcon(button.symbol) : QIcon());
    }
}
