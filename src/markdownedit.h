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

#ifndef MARKDOWNEDIT_H
#define MARKDOWNEDIT_H

#include "textchanges.h"
#include <QPlainTextEdit>

class SpellCheck;

// An editor for Markdown, with colors also for the code in it, and the spelling check of VESC Tool
class MarkdownEdit : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit MarkdownEdit(QWidget *parent = nullptr);

    // As it is, and toPlainText makes ordinary spaces of those that do not break
    QString text() const;
    // Only what is different is changed, so that the cursor and what can be undone stay
    void changeText(const QString &text);
    void start(); // The colors and the spelling are only needed once something is edited
    void colorsChanged();
    void setChanges(const QList<TextPart> &parts); // Points them out
    std::pair<int, int> selectedLines() const; // From 1, and 0 without a selection

    double topLine() const;
    void showLine(double line);

    void mark(const QString &marks); // The selection or the word, or not any more when it is already
    void makeLink();
    SpellCheck *spelling() const { return mSpelling; }

protected:
    bool event(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void insertFromMimeData(const QMimeData *source) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    class Highlighter;

    void updateTabWidth();
    bool goOnWithList();
    void updateMarks();
    void indent(bool more);

    Highlighter *mHighlighter = nullptr;
    SpellCheck *mSpelling = nullptr;
    QList<TextPart> mChanges;
};

#endif // MARKDOWNEDIT_H
