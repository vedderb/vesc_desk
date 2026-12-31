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

class QCheckBox;
class QHBoxLayout;
class QLabel;
class QListWidget;
class QPushButton;

// The Home tab: how to start, what was opened before and the sets of repositories around the working folder
class StartPage : public QWidget
{
    Q_OBJECT

public:
    explicit StartPage(QWidget *parent = nullptr);
    ~StartPage() override;

    // Where to look, unless the program was started from a folder that says more than the home folder
    void setFolder(const QString &folder);
    const QList<RepoSetFile> &sets() const { return mSets; } // Those that were found
    void find(); // Again, in the background
    void showOthers(bool allowed, const QStringList &connected); // Other computers. Without this they can not be let in.
    struct Computer {
        QString address, name;
        int state; // See Computers
        bool operator==(const Computer &) const = default;
    };
    void showComputers(const QList<Computer> &known, const QList<Computer> &nearby); // Used before, and others in the same network

signals:
    void addWanted();
    void openWanted();
    void chosen(const QString &file);
    void folderChosen(const QString &folder);
    void computerWanted();
    void computerChosen(const QString &address);
    void computerRemoved(const QString &address); // From those that were used before
    void othersAllowed(bool allowed);
    void announceWanted(bool announce); // In the network
    void toolsWanted(); // What is installed, and how to log in

protected:
    void changeEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void fill(const QList<RepoSetFile> &sets);
    void showLogSize();

    QString mFolder; // The working folder
    QList<RepoSetFile> mSets;
    QWidget *mContent;
    QLabel *mText;
    QListWidget *mList;
    QCheckBox *mOthers;
    QLabel *mOthersHint;
    QPushButton *mAnnounce;
    struct ComputerRow {
        QLabel *title;
        QHBoxLayout *buttons;
        QList<Computer> computers = {}; // Those that are shown
    };
    void fill(ComputerRow *row, const QList<Computer> &computers);

    ComputerRow mKnown, mNearby;
    QCheckBox *mLog;
    QLabel *mLogSize;
    QPushButton *mClearLogs;
    QThreadPool mPool;
    CancelFlag mCancel;
};

#endif // STARTPAGE_H
