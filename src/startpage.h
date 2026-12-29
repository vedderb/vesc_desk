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

#ifndef STARTPAGE_H
#define STARTPAGE_H

#include "reposet.h"
#include <QThreadPool>
#include <QWidget>

class QLabel;
class QListWidget;
class QMenu;

// Shown while nothing is open: the sets of repositories that were opened before or are close to where this was started
class StartPage : public QWidget
{
    Q_OBJECT

public:
    explicit StartPage(QWidget *parent = nullptr);
    ~StartPage() override;

    // Where to look, unless the program was started from a folder that says more than the home folder
    void setFolder(const QString &folder);
    void find(); // Again, in the background
    void fillMenu(QMenu *menu); // With the same sets

signals:
    void addWanted();
    void openWanted();
    void chosen(const QString &file);
    void folderChosen(const QString &folder);

private:
    void show(const QList<RepoSetFile> &sets);

    QString mFolder; // The working folder
    QList<RepoSetFile> mSets;
    QLabel *mText;
    QListWidget *mList;
    QThreadPool mPool;
    CancelFlag mCancel;
};

#endif // STARTPAGE_H
