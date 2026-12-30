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

#include "listbar.h"
#include <QEvent>
#include <QLayout>
#include <QPushButton>

ListBar::ListBar(const QList<QPushButton *> &buttons, QWidget *parent) : QWidget(parent), mButtons(buttons)
{
    for (const QPushButton *button : mButtons) {
        mTexts.append(button->text());
    }
}

QSize ListBar::minimumSizeHint() const
{
    return {fullWidth() - textWidth(), layout()->minimumSize().height()};
}

bool ListBar::event(QEvent *event)
{
    const bool done = QWidget::event(event);
    if (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest) {
        const bool fits = width() >= fullWidth();
        if (fits != mHasTexts) {
            mHasTexts = fits;
            for (int i = 0; i < mButtons.size(); i++) {
                mButtons[i]->setText(fits ? mTexts[i] : QString());
            }
        }
    }
    return done;
}

int ListBar::textWidth() const
{
    int width = 0;
    for (int i = 0; i < mButtons.size(); i++) {
        width += mButtons[i]->isHidden() ? 0 : mButtons[i]->fontMetrics().size(Qt::TextShowMnemonic, mTexts[i]).width();
    }
    return width;
}

int ListBar::fullWidth() const
{
    return layout()->minimumSize().width() + (mHasTexts ? 0 : textWidth());
}
