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

#ifndef BROWSEDIALOG_H
#define BROWSEDIALOG_H

#include "reposource.h"
#include <QDialog>
#include <QThreadPool>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

// Chooses a folder on another computer, or also a Markdown file. The dialogs of the system only know the files here.
class BrowseDialog : public QDialog
{
    Q_OBJECT

public:
    BrowseDialog(const std::shared_ptr<RepoSource> &source, const QString &title, const QString &folder, bool withFiles, QWidget *parent);
    ~BrowseDialog() override;

    void go(const QString &folder);
    QString path() const; // What is selected, or else the folder that is shown

signals:
    void chosen(const QString &path, const QString &in); // And the folder that was shown

private:
    void show(const FolderNow &now);
    void enter(); // What is selected
    void update();

    std::shared_ptr<RepoSource> mSource;
    bool mWithFiles;
    FolderNow mNow;
    bool mAddsIt = false; // The folder that was written, as soon as it is known to be there
    int mAsked = 0; // How many times. Only the last answer counts.
    QPushButton *mUp;
    QPushButton *mHome;
    QLineEdit *mPath;
    QListWidget *mList;
    QLabel *mHint;
    QPushButton *mAdd;
    QThreadPool mPool;
    CancelFlag mClosed = std::make_shared<std::atomic_bool>(false);
};

#endif // BROWSEDIALOG_H
