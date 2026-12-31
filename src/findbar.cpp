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

#include "findbar.h"
#include "actionlog.h"
#include "theme.h"
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QShortcut>
#include <QToolButton>

using namespace Qt::StringLiterals;

FindBar::FindBar(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);
    mText = new QLineEdit;
    mText->setPlaceholderText(tr("Find"));
    mText->setClearButtonEnabled(true);
    layout->addWidget(mText);
    const auto find = [this](bool backward) {
        if (!text().isEmpty()) {
            emit wanted(text(), backward);
        }
    };
    for (const bool backward : {true, false}) {
        const QString tip = backward ? tr("Previous (Shift+Enter)") : tr("Next (Enter)");
        auto *button = new QToolButton;
        button->setArrowType(backward ? Qt::UpArrow : Qt::DownArrow);
        button->setAutoRaise(true);
        button->setToolTip(tip);
        layout->addWidget(button);
        connect(button, &QToolButton::clicked, this, [find, tip, backward]() {
            ActionLog::add(u"command"_s, {{u"name"_s, tip}});
            find(backward);
        });
    }
    hide();
    connect(mText, &QLineEdit::textChanged, this, &FindBar::textChanged);
    connect(mText, &QLineEdit::returnPressed, this, [find]() { find(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier); });
    auto *escape = new QShortcut(Qt::Key_Escape, this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, [this]() {
        hide();
        emit closed();
    });
}

void FindBar::open(const QString &selected)
{
    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) {
        setText(selected);
    }
    show();
    mText->setFocus();
    mText->selectAll();
}

QString FindBar::text() const
{
    return mText->text();
}

void FindBar::setText(const QString &text)
{
    mText->setText(text);
}

void FindBar::setFound(bool found)
{
    setStyleProperty(mText, "missing", !found);
}
