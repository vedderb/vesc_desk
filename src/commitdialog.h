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

#ifndef COMMITDIALOG_H
#define COMMITDIALOG_H

#include "git.h"
#include <QDialog>

class PageView;
class QLabel;

// The whole message of a commit, to read and to copy. It stays open beside the window, and can show another one then.
class CommitDialog : public QDialog
{
    Q_OBJECT

public:
    explicit CommitDialog(QWidget *parent);
    void setCommit(const Commit &commit, const QString &names, const QString &repo); // The names are those of branches and tags

private:
    Commit mCommit;
    QLabel *mAbout;
    PageView *mView;
};

// As Markdown, where lines are only joined when they were broken to keep them short. Nothing in it is HTML or a picture.
QString messageMarkdown(const QString &subject, const QString &body);

#endif // COMMITDIALOG_H
