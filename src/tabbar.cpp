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

#include "tabbar.h"
#include "theme.h"
#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QToolButton>

using namespace Qt::StringLiterals;

void TabBar::sizeButton(int index)
{
    constexpr int size = 20; // With the margin around it in style.qss
    for (const ButtonPosition side : {LeftSide, RightSide}) {
        if (QWidget *button = tabButton(index, side)) {
            button->resize(qRound(size * textZoom()), qRound(size * textZoom()));
            if (auto *icon = qobject_cast<QToolButton *>(button)) {
                icon->setIconSize(button->size() * 0.8);
            }
        }
    }
}

QToolButton *TabBar::iconButton(int index)
{
    if (auto *button = qobject_cast<QToolButton *>(tabButton(index, LeftSide))) {
        return button;
    }
    auto *button = new QToolButton;
    button->setObjectName(u"tabIcon"_s);
    button->setFocusPolicy(Qt::NoFocus);
    setTabButton(index, LeftSide, button);
    sizeButton(index);
    return button;
}

void TabBar::removeIconButton(int index)
{
    if (auto *button = qobject_cast<QToolButton *>(tabButton(index, LeftSide))) {
        setTabButton(index, LeftSide, nullptr);
        button->deleteLater();
    }
}

void TabBar::changeEvent(QEvent *event)
{
    for (int i = 0; i < count() && event->type() == QEvent::StyleChange; i++) {
        sizeButton(i);
    }
    QTabBar::changeEvent(event);
}

void TabBar::mousePressEvent(QMouseEvent *event)
{
    endRename(true); // The tab can get another index
    mPressed = tabAt(event->position().toPoint());
    mPressedAt = event->position().toPoint().x() - tabRect(mPressed).left();
    QTabBar::mousePressEvent(event);
}

void TabBar::mouseReleaseEvent(QMouseEvent *event)
{
    QTabBar::mouseReleaseEvent(event);
    emit dropped();
}

void TabBar::mouseMoveEvent(QMouseEvent *event)
{
    if (!mFirstFixed || !(event->buttons() & Qt::LeftButton) || mPressed < 0) {
        QTabBar::mouseMoveEvent(event);
    } else if (mPressed > 0) { // Not farther than to the end of the first one
        const QPointF position(qMax(event->position().x(), double(tabRect(0).right() + 1 + mPressedAt)), event->position().y());
        QMouseEvent moved(event->type(), position, mapToGlobal(position), event->button(), event->buttons(), event->modifiers(), event->pointingDevice());
        QTabBar::mouseMoveEvent(&moved);
    }
}

void TabBar::tabInserted(int index)
{
    QTabBar::tabInserted(index);
    sizeButton(index);
}

void TabBar::tabRemoved(int index)
{
    endRename(false);
    QTabBar::tabRemoved(index);
}

void TabBar::tabLayoutChange()
{
    updateGeometry(); // Or what is next to it stays where it was
    placeEditor();
}

void TabBar::rename(int index, const QString &name, const QString &hint)
{
    constexpr int longest = 60;
    endRename(true);
    mEdited = index;
    mFocusBefore = QApplication::focusWidget();
    mEditor = new QLineEdit(name, window()); // It can be wider than the tab
    mEditor->setObjectName(u"tabName"_s);
    mEditor->setMaxLength(longest);
    mEditor->setPlaceholderText(hint);
    mEditor->setToolTip(tr("Enter keeps the name and Escape the one before. Leave it empty for the usual name."));
    mEditor->installEventFilter(this);
    connect(mEditor, &QLineEdit::editingFinished, this, [this]() { endRename(true); });
    connect(this, &QTabBar::tabMoved, mEditor, [this](int from, int to) { // From the other computer
        mEdited = mEdited == from ? to : mEdited - (from < mEdited && to >= mEdited) + (from > mEdited && to <= mEdited);
        placeEditor();
    });
    placeEditor();
    mEditor->show();
    mEditor->selectAll();
    mEditor->setFocus();
}

void TabBar::placeEditor()
{
    if (mEditor) {
        constexpr int least = 160;
        const QRect tab = tabRect(mEdited);
        mEditor->setGeometry(QRect(mapTo(window(), tab.topLeft()), QSize(qMax(tab.width(), qRound(least * textZoom())), tab.height())));
    }
}

void TabBar::endRename(bool keep)
{
    if (!mEditor) {
        return;
    }
    QLineEdit *editor = mEditor;
    mEditor = nullptr; // Hiding it ends it too
    if (editor->hasFocus() && mFocusBefore) {
        mFocusBefore->setFocus();
    }
    editor->hide();
    editor->deleteLater();
    if (keep) {
        emit renamed(mEdited, editor->text().trimmed());
    }
}

bool TabBar::eventFilter(QObject *object, QEvent *event)
{
    const bool isKey = event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress;
    if (object == mEditor && isKey && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        event->accept(); // Not for a shortcut
        if (event->type() == QEvent::KeyPress) {
            endRename(false);
        }
        return true;
    }
    return QTabBar::eventFilter(object, event);
}
