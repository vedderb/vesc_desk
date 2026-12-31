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

#include "commands.h"
#include "theme.h"
#include <QVariantMap>
#include <QIcon>
#include <QWidget>

// Something that has a tab in the window: repositories, see Workspace, or a Markdown file, see PageTab
class Tab : public QWidget
{
    Q_OBJECT

public:
    explicit Tab(QWidget *parent = nullptr) : QWidget(parent)
    {
        if (!parent) {
            styleWindow(this);
        }
    }

    virtual QString file() const = 0; // That opens it again as it was
    virtual QString title() const = 0;
    virtual QString place() const = 0; // For the tooltip
    virtual QIcon icon() const { return QIcon(); }
    virtual QString iconHelp() const { return {}; } // The tooltip when the icon is a button
    virtual void iconClicked(const QWidget *) {} // The button
    virtual void saveAll() = 0; // What is needed for that, all the time and also before it is closed
    virtual void setPaused(bool) {} // While the window is minimized
    virtual void refresh() {}
    virtual void colorsChanged() = 0;
    virtual void zoomChanged() {} // The size of all text, see textZoom()
    virtual bool mayClose() { return true; } // The user can be asked
    virtual bool mayEnd() { return true; } // The same when the program ends, where nothing that is written gets lost
    virtual const Commands &commands() const { return mCommands; }
    virtual QList<Commands::Entry> menu() const { return commands().entries(); }

    // For the same tab in a window on another computer, see SharedTab
    virtual QVariantMap shared() { return {}; }
    virtual void setShared(const QVariantMap &) {}
    // The part of it that the other one is told in any case, and not only when it was the user who changed it here
    virtual QVariantMap alwaysTold(const QVariantMap &state) const { return state; }

signals:
    void stateChanged(); // Something in shared()
    void titleChanged();
    void attention(bool places); // An agent shows places, or asks for something
    void openWanted(const QString &file); // In another tab
    void pageWanted(const QString &file); // Also when it is a set of repositories

protected:
    Commands mCommands{this};
};

#endif // TAB_H
