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

#ifndef COMMENTS_H
#define COMMENTS_H

#include "location.h"
#include <QFrame>

class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// Opens over the text, below the lines that the comment is about
class CommentBox : public QFrame
{
    Q_OBJECT

public:
    explicit CommentBox(QWidget *parent);

    void start(const Comment &comment, const QRect &lines); // Beside the lines, so that they can be read
    void place(const QRect &lines); // When they moved
    const Comment &comment() const { return mComment; }

signals:
    void done();
    void closed(); // Without a comment

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void add();
    void cancel();

    Comment mComment;
    QLabel *mPlace;
    QPlainTextEdit *mText;
};

// The list of all comments, with what can be done with them
class CommentPanel : public QWidget
{
    Q_OBJECT

public:
    explicit CommentPanel(QWidget *parent = nullptr);

    void setComments(const QList<Comment> &comments); // Hides itself when there are none

signals:
    void opened(int index);
    void editWanted(int index);
    void removed(int index);
    void cleared();
    void sendWanted();

private:
    QLabel *mTitle;
    QListWidget *mList;
    QPushButton *mSend;
};

#endif // COMMENTS_H
