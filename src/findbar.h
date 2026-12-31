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

#ifndef FINDBAR_H
#define FINDBAR_H

#include <QTextCursor>
#include <QTextDocument>
#include <QWidget>

class QLineEdit;

// The row below a text to find something in it. It is hidden until it is opened, and with Escape.
class FindBar : public QWidget
{
    Q_OBJECT

public:
    explicit FindBar(QWidget *parent = nullptr);

    void open(const QString &selected); // Starts with that, unless it is empty or has several lines
    QString text() const;
    void setText(const QString &text);
    void setFound(bool found); // It is red when it was not

signals:
    void wanted(const QString &text, bool backward);
    void textChanged();
    void closed();

private:
    QLineEdit *mText;
};

// In a QTextEdit or a QPlainTextEdit. Goes on from the other end, and stays where it is when there is none.
template <typename View> bool findAround(View *view, const QString &text, bool backward)
{
    const QTextDocument::FindFlags flags = backward ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    const QTextCursor before = view->textCursor();
    if (view->find(text, flags)) {
        return true;
    }
    view->moveCursor(backward ? QTextCursor::End : QTextCursor::Start);
    if (view->find(text, flags)) {
        return true;
    }
    view->setTextCursor(before);
    return false;
}

#endif // FINDBAR_H
