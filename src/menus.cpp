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

#include "menus.h"
#include <QActionGroup>
#include <QApplication>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QWidgetAction>

using namespace Qt::StringLiterals;

namespace {

class MenuRules : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        const QEvent::Type type = event->type();
        if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease && type != QEvent::KeyPress && type != QEvent::Polish) {
            return false; // This gets the events of everything
        }
        auto *menu = qobject_cast<QMenu *>(object);
        if (!menu) {
            return false;
        }
        if (type == QEvent::Polish) {
            menu->setAttribute(Qt::WA_TranslucentBackground); // The style sheet has how much
            return false;
        }
        if (type == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            const bool isEnter = key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space;
            return isEnter && change(menu->activeAction());
        }
        const auto *mouse = static_cast<QMouseEvent *>(event);
        QAction *action = mouse->button() == Qt::LeftButton ? menu->actionAt(mouse->position().toPoint()) : nullptr;
        if (type == QEvent::MouseButtonPress) {
            mPressed = action;
            return false;
        }
        return action && action == std::exchange(mPressed, nullptr) && change(action);
    }

private:
    static bool change(QAction *action)
    {
        if (!action || !action->isCheckable() || !action->isEnabled()) {
            return false;
        }
        action->trigger();
        return true;
    }

    QPointer<QAction> mPressed;
};

} // namespace

void setUpMenus()
{
    qApp->installEventFilter(new MenuRules(qApp));
}

QMenu *makeMenu(QWidget *parent, const QString &name)
{
    auto *menu = new QMenu(parent);
    menu->setObjectName(name);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    return menu;
}

void popupBelow(QMenu *menu, const QWidget *button)
{
    menu->popup(button->mapToGlobal(QPoint(0, button->height())));
}

void addMenuTitle(QMenu *menu, const QString &text, const QString &toolTip)
{
    if (!menu->isEmpty()) {
        menu->addSeparator();
    }
    auto *label = new QLabel(text);
    label->setObjectName(u"menuTitle"_s);
    label->setTextFormat(Qt::PlainText);
    label->setToolTip(toolTip);
    auto *action = new QWidgetAction(menu);
    action->setDefaultWidget(label);
    menu->addAction(action);
}

QAction *addMenuChoice(QActionGroup *group, const QString &text, bool checked)
{
    auto *action = new QAction(text, group);
    action->setCheckable(true);
    action->setChecked(checked);
    return action;
}
