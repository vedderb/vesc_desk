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

#ifndef TABBAR_H
#define TABBAR_H

#include <QPointer>
#include <QTabBar>

class QLineEdit;
class QToolButton;

// The buttons that close the tabs get larger with the text, which those of Qt do not. Names can be edited where they are.
class TabBar : public QTabBar
{
    Q_OBJECT

public:
    using QTabBar::QTabBar;

    // The one of Qt has room for its arrows, also when there is only one tab
    QSize minimumSizeHint() const override { return QTabBar::minimumSizeHint().boundedTo(sizeHint()); }
    void setFirstFixed() { mFirstFixed = true; } // When they can be moved, the first one stays where it is
    void rename(int index, const QString &name, const QString &hint); // The hint is shown when it is empty

    QToolButton *iconButton(int index); // In place of the icon of the tab. It is made when there is none.
    void removeIconButton(int index);

signals:
    void renamed(int index, const QString &name);
    void dropped(); // The user let go of the mouse, also when nothing was moved

protected:
    void changeEvent(QEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override; // Escape while a name is edited
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void tabInserted(int index) override;
    void tabLayoutChange() override;
    void tabRemoved(int index) override;

private:
    void sizeButton(int index);
    void placeEditor();
    void endRename(bool keep);

    QPointer<QLineEdit> mEditor; // Only while a name is edited
    QPointer<QWidget> mFocusBefore;
    int mEdited = 0;
    bool mFirstFixed = false;
    int mPressed = -1; // The tab
    int mPressedAt = 0; // In it
};

#endif // TABBAR_H
