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

#ifndef COMMANDS_H
#define COMMANDS_H

#include "actionlog.h"
#include <QAction>
#include <QWidget>

// What can be done in a tab or in the window, with its shortcuts. The menu shows it, see MainMenu.
class Commands
{
public:
    explicit Commands(QWidget *owner) : mOwner(owner) {}

    struct Entry {
        QString group;
        QString symbol; // See drawSymbol()
        QString text;
        QString keys;
        QAction *action; // Or the one to the left, when there are several in the row
        QAction *middle = nullptr;
        QAction *next = nullptr;
        QString help = {}; // Of a row with several. One has it as the tooltip of its action, as it can change.
    };
    QList<Entry> entries() const
    {
        QList<Entry> list = mEntries;
        for (Entry &entry : list) {
            entry.text = entry.next ? entry.text : entry.action->text(); // Some change
        }
        return list;
    }
    const QList<QAction *> &actions() const { return mActions; }

    void startGroup(const QString &title) { mGroup = title; } // For those that are added after it

    // The help is the tooltip: what it does, for those who do not know it. Empty only when the text says everything.
    template<typename Function>
    QAction *add(const QString &symbol, const QString &text, const QString &help, const QKeySequence &keys, Function function)
    {
        QAction *action = make(text, keys, function);
        action->setToolTip(help);
        mEntries.append({mGroup, symbol, text, keys.toString(QKeySequence::NativeText), action});
        return action;
    }

    // Two that belong together, such as next and previous, and what can be between them. The keys are for both.
    void addRow(const QString &symbol, const QString &text, const QString &help, const QString &keys, QAction *previous, QAction *middle,
                QAction *next)
    {
        mEntries.append({mGroup, symbol, text, keys, previous, middle, next, help});
    }

    template<typename Function>
    QAction *make(const QString &text, const QKeySequence &keys, Function function)
    {
        auto *action = new QAction(text, mOwner);
        action->setShortcut(keys);
        QObject::connect(action, &QAction::triggered, mOwner, [action]() {
            ActionLog::add(QStringLiteral("command"), {{QStringLiteral("name"), action->text()}});
        });
        QObject::connect(action, &QAction::triggered, mOwner, function);
        mOwner->addAction(action); // The shortcut also works when the menu is closed, but in a tab only while it is in front
        mActions.append(action);
        return action;
    }

private:
    QWidget *mOwner;
    QString mGroup;
    QList<Entry> mEntries;
    QList<QAction *> mActions;
};

#endif // COMMANDS_H
