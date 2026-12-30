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

#ifndef TAB_H
#define TAB_H

#include "actionlog.h"
#include <QAction>
#include <QWidget>

// Something that has a tab in the window: repositories, see Workspace, or a Markdown file, see PageTab
class Tab : public QWidget
{
    Q_OBJECT

public:
    using QWidget::QWidget;

    virtual QString file() const = 0; // That opens it again as it was
    virtual QString title() const = 0;
    virtual QString place() const = 0; // For the tooltip
    virtual void saveAll() = 0; // What is needed for that, all the time and also before it is closed
    virtual void setPaused(bool) {} // While the window is minimized
    virtual void refresh() {}
    virtual void colorsChanged() = 0;
    virtual void zoomChanged() {} // The size of all text, see textZoom()
    virtual bool mayClose() { return true; } // The user can be asked
    virtual bool mayEnd() { return true; } // The same when the program ends, where nothing that is written gets lost
    const QList<QAction *> &menuActions() const { return mMenuActions; }

signals:
    void titleChanged();
    void attention(bool places); // An agent shows places, or asks for something
    void openWanted(const QString &file); // In another tab
    void pageWanted(const QString &file); // Also when it is a set of repositories

protected:
    template<typename Function>
    QAction *addMenuAction(const QString &text, const QKeySequence &keys, Function function)
    {
        auto *action = new QAction(text, this);
        action->setShortcut(keys);
        connect(action, &QAction::triggered, this, [text]() {
            ActionLog::add(QStringLiteral("command"), {{QStringLiteral("name"), text}});
        });
        connect(action, &QAction::triggered, this, function);
        addAction(action); // The shortcut also works when the menu is closed, but only while this is the tab in front
        mMenuActions.append(action);
        return action;
    }
    void addMenuSeparator()
    {
        auto *separator = new QAction(this);
        separator->setSeparator(true);
        mMenuActions.append(separator);
    }

private:
    QList<QAction *> mMenuActions;
};

#endif // TAB_H
