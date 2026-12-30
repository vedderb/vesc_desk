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

#include "mainmenu.h"
#include "symbols.h"
#include "theme.h"
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QToolButton>

using namespace Qt::StringLiterals;

namespace {

constexpr int symbolSize = 15;
constexpr int symbolRoom = 32; // At the left of the text
constexpr int side = 9;

int zoomed(int size)
{
    return qRound(size * textZoom());
}

} // namespace

MenuRow::MenuRow(const Commands::Entry &entry, QWidget *parent) : QAbstractButton(parent), mEntry(entry)
{
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover);
    setToolTip(entry.action->toolTip() == entry.action->text() || entry.next ? QString() : entry.action->toolTip());
    setAccessibleName(entry.text);
    const QAction *action = entry.action;
    if (!entry.next) {
        setEnabled(action->isEnabled());
        setCheckable(action->isCheckable());
        setChecked(action->isChecked());
        connect(action, &QAction::changed, this, [this, action]() { // Also by another setting
            setEnabled(action->isEnabled());
            setChecked(action->isChecked());
        });
        return;
    }
    // The buttons are for the mouse, and the row itself does nothing
    setFocusPolicy(Qt::NoFocus);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, side - 4, 0);
    layout->setSpacing(1);
    layout->addStretch();
    const bool isUpDown = entry.action->shortcut().toString().contains("Up"_L1) && !entry.action->shortcut().toString().contains("Pg"_L1);
    for (QAction *one : {entry.action, entry.middle, entry.next}) {
        if (!one) {
            continue;
        }
        auto *button = new QToolButton;
        button->setAutoRaise(true);
        button->setEnabled(one->isEnabled());
        const QString keys = one->shortcut().toString(QKeySequence::NativeText);
        button->setToolTip(keys.isEmpty() ? one->text() : u"%1 (%2)"_s.arg(one->text(), keys));
        if (one == entry.middle) {
            button->setText(one->iconText());
        } else {
            const bool isFirst = one == entry.action;
            mSymbols.append({button, entry.middle ? (isFirst ? u"minus"_s : u"plus"_s) : isUpDown ? (isFirst ? u"up"_s : u"down"_s)
                                                                                      : (isFirst ? u"left"_s : u"right"_s)});
            button->setIconSize(QSize(zoomed(14), zoomed(14)));
        }
        connect(button, &QToolButton::clicked, one, &QAction::trigger);
        // More than one step is wanted often, so the menu stays open
        if (entry.middle) {
            connect(one, &QAction::changed, button, [button, middle = entry.middle, one]() {
                if (one == middle) {
                    button->setText(middle->iconText());
                }
            });
        }
        layout->addWidget(button);
    }
    updateSymbols();
}

void MenuRow::updateSymbols()
{
    for (const auto &[button, symbol] : std::as_const(mSymbols)) {
        button->setIcon(symbolIcon(symbol));
    }
}

void MenuRow::changeEvent(QEvent *event)
{
    QAbstractButton::changeEvent(event);
    if (event->type() == QEvent::StyleChange) { // The colors can be changed in the menu
        updateSymbols();
    }
}

QSize MenuRow::sizeHint() const
{
    const QFontMetrics metrics(font());
    const int buttons = mEntry.next && layout() ? layout()->sizeHint().width() + zoomed(8) : side;
    const int check = isCheckable() ? zoomed(34) : 0;
    return {zoomed(symbolRoom) + metrics.horizontalAdvance(mEntry.text) + zoomed(24) + metrics.horizontalAdvance(mEntry.keys) + buttons + check,
            metrics.height() + zoomed(8)};
}

void MenuRow::enterEvent(QEnterEvent *event)
{
    QAbstractButton::enterEvent(event);
    if (focusPolicy() != Qt::NoFocus && isEnabled()) {
        setFocus(); // The keys go on from where the mouse is
    }
}

void MenuRow::paintEvent(QPaintEvent *)
{
    const Colors &c = colors();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool isMarked = hasFocus() || (mEntry.next && underMouse());
    if (isMarked && isEnabled()) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(mEntry.next ? c.raised : c.accentDim);
        painter.drawRoundedRect(rect(), 5, 5);
    }
    const double size = symbolSize * textZoom();
    const QColor symbolColor = !isEnabled() ? c.disabled : hasFocus() ? c.accentText : c.muted;
    drawSymbol(&painter, QRectF(side, (height() - size) / 2, size, size), mEntry.symbol, symbolColor);
    painter.setPen(!isEnabled() ? c.disabled : isMarked ? c.title : c.text);
    painter.drawText(rect().adjusted(zoomed(symbolRoom), 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, mEntry.text);

    QRect right = rect().adjusted(0, 0, -side, 0);
    if (mEntry.next) {
        right.setRight(width() - layout()->sizeHint().width() - zoomed(4));
    } else if (isCheckable()) {
        const double wide = 26 * textZoom(), high = 14 * textZoom();
        const QRectF track(right.right() - wide, (height() - high) / 2, wide, high);
        painter.setPen(isChecked() ? Qt::NoPen : QPen(c.lineStrong));
        painter.setBrush(isChecked() ? c.accentFill : c.well);
        painter.drawRoundedRect(track, high / 2, high / 2);
        const double knob = high - 5;
        painter.setPen(Qt::NoPen);
        painter.setBrush(isChecked() ? QColor(Qt::white) : c.muted);
        painter.drawEllipse(QRectF(isChecked() ? track.right() - knob - 2.5 : track.left() + 2.5, track.top() + 2.5, knob, knob));
        right.setRight(int(track.left()) - zoomed(8));
    }
    painter.setPen(isEnabled() ? c.muted : c.disabled);
    painter.drawText(right, Qt::AlignRight | Qt::AlignVCenter, mEntry.keys);
}

MainMenu::MainMenu(const QList<Commands::Entry> &entries, const QString &note, QWidget *parent) : QFrame(parent, Qt::Popup)
{
    setObjectName(u"mainMenu"_s);
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_TranslucentBackground); // As the other menus, see menus.h
    QStringList groups;
    for (const Commands::Entry &entry : entries) {
        if (!groups.contains(entry.group)) {
            groups.append(entry.group);
        }
    }
    const qsizetype rows = entries.size() + groups.size();
    auto *columns = new QHBoxLayout(this);
    columns->setContentsMargins(8, 6, 8, 8);
    columns->setSpacing(16);
    columns->setSizeConstraint(QLayout::SetFixedSize); // It follows the size of the text
    QVBoxLayout *column = nullptr;
    qsizetype used = 0;
    for (const QString &group : std::as_const(groups)) {
        const qsizetype size = 1 + std::count_if(entries.cbegin(), entries.cend(), [&](const Commands::Entry &entry) { return entry.group == group; });
        if (!column || (columns->count() == 1 && rows > 14 && used + size / 2 >= (rows + 1) / 2)) {
            if (column) {
                column->addStretch();
            }
            column = new QVBoxLayout;
            column->setSpacing(0);
            columns->addLayout(column);
        }
        used += size;
        auto *title = new QLabel(group);
        title->setObjectName(u"menuGroup"_s);
        title->setContentsMargins(side, column->count() > 0 ? 9 : 2, 0, 2);
        column->addWidget(title);
        for (const Commands::Entry &entry : entries) {
            if (entry.group == group) {
                auto *row = new MenuRow(entry);
                column->addWidget(row);
                if (!entry.next && entry.action->isCheckable()) {
                    connect(row, &MenuRow::clicked, entry.action, &QAction::trigger);
                } else if (!entry.next) {
                    connect(row, &MenuRow::clicked, this, [this, action = QPointer<QAction>(entry.action)]() {
                        close(); // First, as it can open something else
                        if (action) {
                            action->trigger();
                        }
                    });
                } else if (!entry.middle) {
                    for (QAction *action : {entry.action, entry.next}) {
                        connect(action, &QAction::triggered, this, &MainMenu::close);
                    }
                }
            }
        }
    }
    column->addStretch();
    if (note.isEmpty()) {
        return;
    }
    auto *version = new QLabel(note);
    version->setObjectName(u"hint"_s);
    version->setContentsMargins(side, 8, side, 0);
    version->setAlignment(Qt::AlignRight);
    column->addWidget(version);
}

void MainMenu::popup(const QPoint &corner)
{
    adjustSize();
    const QScreen *screen = parentWidget()->screen();
    const QRect room = screen->availableGeometry();
    move(qBound(room.left(), corner.x(), qMax(room.left(), room.right() - width())),
         qBound(room.top(), corner.y(), qMax(room.top(), room.bottom() - height())));
    show();
    setFocus();
}

void MainMenu::paintEvent(QPaintEvent *)
{
    QPainter painter(this); // A style sheet does not draw this for a widget that can be seen through
    painter.setPen(colors().lineStrong);
    painter.setBrush(colors().menu);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

void MainMenu::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Down: focusNextChild(); break;
    case Qt::Key_Up: focusPreviousChild(); break;
    case Qt::Key_Return: case Qt::Key_Enter:
        if (auto *row = qobject_cast<MenuRow *>(focusWidget())) {
            row->click();
        }
        break;
    default: QFrame::keyPressEvent(event); // Escape closes it
    }
}
